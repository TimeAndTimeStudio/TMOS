// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import { createRouter } from './router.js';
import { ValidationError } from '../core/errors.js';
import { publicConfig } from '../core/config.js';
import fs from 'node:fs/promises';
import path from 'node:path';

const BASE64_PATTERN = /^[A-Za-z0-9+/]+={0,2}$/;
const MAX_INPUT_CHARS = 1_400_000;
const PING_INTERVAL_MS = 15 * 1000;
const launchRequests = [];

function pruneLaunchRequests() {
  const now = Date.now();
  while (launchRequests.length && launchRequests[0].expires < now) launchRequests.shift();
}

function decodeBase64(value, name) {
  if (typeof value !== 'string' || value.length === 0) {
    throw new ValidationError(`${name} must be a non-empty base64 string`);
  }
  if (value.length > MAX_INPUT_CHARS || value.length % 4 !== 0 || !BASE64_PATTERN.test(value)) {
    throw new ValidationError(`${name} is not valid base64`, { details: { length: value.length } });
  }
  return Buffer.from(value, 'base64');
}

function parseSeq(value) {
  const num = Number(value);
  if (!Number.isFinite(num) || num < 0) return 0;
  return Math.floor(num);
}

// The stream is plain SSE over HTTP: `id:` carries the session's output
// sequence so EventSource can resume after a reconnect via Last-Event-ID,
// and `data:` carries base64 so multi-byte characters split across socket
// reads stay intact on the client.
function openStream(session, res, since, logger, manager) {
  res.writeHead(200, {
    'Content-Type': 'text/event-stream; charset=utf-8',
    'Cache-Control': 'no-cache, no-transform',
    Connection: 'keep-alive',
    'X-Accel-Buffering': 'no',
  });
  res.write('retry: 500\n');

  const writeChunk = ({ seq, buf }) => {
    if (res.writableEnded) return;
    res.write(`id: ${seq}\ndata: ${buf.toString('base64')}\n\n`);
  };

  const onExit = ({ code, signal }) => {
    if (res.writableEnded) return;
    res.write(`event: exit\ndata: ${JSON.stringify({ code, signal })}\n\n`);
    res.end();
  };

  const ping = setInterval(() => {
    if (!res.writableEnded) res.write(': ping\n\n');
  }, PING_INTERVAL_MS);
  ping.unref();

  const cleanup = () => {
    clearInterval(ping);
    session.off('output', writeChunk);
    session.off('exit', onExit);
    if (!res.writableEnded) {
      logger.warn('terminal output stream disconnected; awaiting client reconnect', {
        sessionId: session.id,
      });
    }
    session.detach();
    session.touch();
    if (session.attachedStreams === 0 && session.state === 'running') {
      manager.scheduleDisconnectCleanup(session.id);
    }
    if (!res.writableEnded) res.end();
  };

  res.on('close', cleanup);

  // Listeners first, replay second — everything below is synchronous, so no
  // output chunk can slip between the two.
  session.on('output', writeChunk);
  session.on('exit', onExit);
  manager.cancelDisconnectCleanup(session.id);
  session.attach();

  for (const chunk of session.replay(since)) writeChunk(chunk);

  if (session.state === 'exited') onExit({ code: session.exitCode, signal: session.exitSignal });
}

export function createApiRouter({ config, logger, manager, startedAt, probe }) {
  const router = createRouter();

  router.get('/api/health', () => ({
    status: 'ok',
    name: config.name,
    fullName: config.fullName,
    version: config.version,
    node: process.version,
    platform: process.platform,
    uptimeSeconds: Math.round((Date.now() - startedAt) / 1000),
    pty: { available: probe.available, reason: probe.reason },
    sessions: manager.list().length,
  }));

  router.get('/api/config', () => publicConfig(config));

  router.post('/api/launch/terminal', async ({ body }) => {
    if (typeof body?.cwd !== 'string' || !path.isAbsolute(body.cwd)) {
      throw new ValidationError('cwd must be an absolute directory path');
    }
    if (body.command !== undefined && (typeof body.command !== 'string' || body.command.length > 16384 || body.command.includes('\0'))) {
      throw new ValidationError('Invalid terminal command');
    }
    const cwd = path.resolve(body.cwd);
    const stat = await fs.stat(cwd).catch(() => null);
    if (!stat?.isDirectory()) throw new ValidationError('cwd must be an existing directory');
    pruneLaunchRequests();
    if (launchRequests.length >= 50) throw new ValidationError('Too many pending TMT launches');
    launchRequests.push({ cwd, command: body.command ?? null, expires: Date.now() + 30_000 });
    return { status: 202, body: { queued: true } };
  });

  router.get('/api/launch/claim', () => {
    pruneLaunchRequests();
    const request = launchRequests.shift();
    return { status: 200, body: { cwd: request?.cwd ?? null, command: request?.command ?? null } };
  });

  router.post('/api/terminal', ({ body }) => {
    const session = manager.create({ cols: body.cols, rows: body.rows, cwd: body.cwd });
    return { status: 201, body: session.summary() };
  });

  router.get('/api/terminal', () => ({ sessions: manager.list() }));

  router.get('/api/terminal/:id', ({ params }) => manager.get(params.id).summary());

  router.delete('/api/terminal/:id', async ({ params }) => {
    await manager.remove(params.id);
    return null;
  });

  router.post('/api/terminal/:id/input', ({ params, body }) => {
    const data = decodeBase64(body.data, 'data');
    manager.get(params.id).write(data);
    return null;
  });

  router.post('/api/terminal/:id/resize', ({ params, body }) => {
    const session = manager.get(params.id);
    const cols = body.cols;
    const rows = body.rows;
    if (!Number.isInteger(cols) || cols < 10 || cols > 1000 || !Number.isInteger(rows) || rows < 5 || rows > 1000) {
      throw new ValidationError('cols/rows must be integers within 10–1000 × 5–1000');
    }
    session.resize(cols, rows);
    return null;
  });

  router.get('/api/terminal/:id/stream', ({ params, query, headers, res }) => {
    const session = manager.get(params.id);
    // EventSource reconnects send Last-Event-ID (the server sees it as
    // last-event-id); the query param only covers the first connect.
    const raw = headers['last-event-id'] ?? query.get('since');
    const since = parseSeq(raw ?? 0);
    openStream(session, res, since, logger, manager);
    return undefined;
  });

  logger.debug('routes ready', { count: router.list().length });
  return router;
}
