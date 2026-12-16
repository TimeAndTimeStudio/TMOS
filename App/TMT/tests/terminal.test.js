// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadConfig } from '../src/core/config.js';
import { createLogger } from '../src/core/logger.js';
import { createApiRouter } from '../src/server/routes.js';
import { createTmtServer } from '../src/server/server.js';
import { createTerminalManager } from '../src/terminal/manager.js';
import { probePty } from '../src/terminal/pty.js';

const TMT_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

// Only the PTY backend exists now: every session runs through the C helper.
let server = null;
let port = 0;
let manager = null;
const tmpDirs = [];
const allServers = [];

function makeTmpDir(t) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmt-term-'));
  tmpDirs.push(dir);
  if (t) t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  return dir;
}

async function boot(backend) {
  const dataDir = makeTmpDir();
  const config = loadConfig({
    env: {
      TMT_DATA_DIR: dataDir,
      TMT_PORT: '0',
      TMT_LOG_LEVEL: 'silent',
      TMT_SHELL: '/bin/bash',
      TMT_BACKEND: backend,
    },
  });
  const logger = createLogger({ level: 'silent' });
  const probe = probePty({ source: config.paths.ptyHelperSource, bin: config.paths.ptyHelperBin });
  const manager = createTerminalManager({ config, logger, probe });
  const router = createApiRouter({ config, logger, manager, startedAt: Date.now(), probe });
  const server = createTmtServer({ config, logger, router });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  return { server, port: server.address().port, manager, probe };
}

function request(port, pathname, { method = 'GET', body } = {}) {
  return new Promise((resolve, reject) => {
    const payload = body === undefined ? null : JSON.stringify(body);
    const req = http.request(
      {
        host: '127.0.0.1',
        port,
        path: pathname,
        method,
        headers: payload ? { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(payload) } : {},
      },
      (res) => {
        const chunks = [];
        res.on('data', (chunk) => chunks.push(chunk));
        res.on('end', () => {
          const text = Buffer.concat(chunks).toString('utf8');
          resolve({
            status: res.statusCode,
            headers: res.headers,
            text,
            json: () => JSON.parse(text),
          });
        });
      }
    );
    req.on('error', reject);
    if (payload) req.write(payload);
    req.end();
  });
}

const b64 = (text) => Buffer.from(text, 'utf8').toString('base64');

// Minimal SSE reader: decodes `data:` payloads (base64 chunks and exit events)
// and lets a test wait until the accumulated state satisfies a predicate.
function openStream(port, sessionId, since = 0) {
  const state = { text: '', exit: null, ended: false, error: null };
  const req = http.request(
    {
      host: '127.0.0.1',
      port,
      path: `/api/terminal/${sessionId}/stream?since=${since}`,
      headers: { Accept: 'text/event-stream' },
    },
    (res) => {
      if (res.statusCode !== 200) {
        state.error = new Error(`stream HTTP ${res.status}`);
        state.ended = true;
        res.resume();
        return;
      }
      let buffer = '';
      res.on('data', (chunk) => {
        buffer += chunk.toString('utf8');
        let index;
        while ((index = buffer.indexOf('\n\n')) !== -1) {
          const block = buffer.slice(0, index);
          buffer = buffer.slice(index + 2);
          const isExit = /(^|\n)event: exit\n/.test(block);
          const dataLine = block.split('\n').find((line) => line.startsWith('data: '));
          if (!dataLine) continue;
          const payload = dataLine.slice(6);
          if (isExit) state.exit = JSON.parse(payload);
          else state.text += Buffer.from(payload, 'base64').toString('utf8');
        }
      });
      res.on('end', () => {
        state.ended = true;
      });
      res.on('close', () => {
        state.ended = true;
      });
    }
  );
  req.on('error', (err) => {
    state.error = err;
    state.ended = true;
  });
  req.end();

  state.until = (predicate, { timeoutMs = 8000 } = {}) =>
    new Promise((resolve, reject) => {
      const startedAt = Date.now();
      const check = () => {
        if (state.error) return reject(state.error);
        if (predicate(state)) return resolve(state);
        if (Date.now() - startedAt > timeoutMs) {
          return reject(new Error(`condition not met in ${timeoutMs}ms; text=${JSON.stringify(state.text)}`));
        }
        setTimeout(check, 20);
      };
      check();
    });

  state.close = () => req.destroy();
  return state;
}

const ptyAvailable = probePty({
  source: path.join(TMT_ROOT, 'src/terminal/pty_helper.c'),
  bin: path.join(os.tmpdir(), 'tmt-probe', 'pty_helper'),
}).available;

const ptyOrSkip = (t) => ({ skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' });

before(async () => {
  const booted = await boot('auto');
  server = booted.server;
  port = booted.port;
  manager = booted.manager;
  allServers.push(server);
});

after(async () => {
  if (manager) await manager.shutdown();
  for (const srv of allServers) {
    await new Promise((resolve) => srv.close(resolve));
  }
  for (const dir of tmpDirs) fs.rmSync(dir, { recursive: true, force: true });
});

test('sessions run through the PTY and stream their output', { skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' }, async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: { cols: 80, rows: 24 } });
  assert.equal(created.status, 201);
  const session = created.json();
  assert.equal(session.backend, 'pty');
  assert.equal(session.state, 'running');
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const stream = openStream(port, session.id);
  t.after(() => stream.close());

  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64('echo pty-mode-$((2*21))\r') },
  });

  await stream.until((s) => s.text.includes('pty-mode-42'));
  assert.match(stream.text, /pty-mode-42/);
});

test('a shell exit code reaches the stream', { skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' }, async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: {} });
  assert.equal(created.status, 201);
  const session = created.json();
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const stream = openStream(port, session.id);
  t.after(() => stream.close());

  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64('exit 7\r') },
  });

  await stream.until((s) => s.exit !== null);
  assert.equal(stream.exit.code, 7);
  assert.equal(stream.exit.signal, null);
});

test('session input and resize validate their payloads', ptyOrSkip(), async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: {} });
  const session = created.json();
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const badInput = await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: 'not base64!!!' },
  });
  assert.equal(badInput.status, 400);

  const badResize = await request(port, `/api/terminal/${session.id}/resize`, {
    method: 'POST',
    body: { cols: 2, rows: 1 },
  });
  assert.equal(badResize.status, 400);
});

test('unknown session ids are 404 everywhere', async () => {
  const summary = await request(port, '/api/terminal/no-such-id');
  assert.equal(summary.status, 404);

  const stream = await request(port, '/api/terminal/no-such-id/stream');
  assert.equal(stream.status, 404);

  const removed = await request(port, '/api/terminal/no-such-id', { method: 'DELETE' });
  assert.equal(removed.status, 404);
});

test('session list reflects create and delete', ptyOrSkip(), async (t) => {
  const before = await request(port, '/api/terminal');
  const countBefore = before.json().sessions.length;

  const created = await request(port, '/api/terminal', { method: 'POST', body: {} });
  const session = created.json();
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const during = await request(port, '/api/terminal');
  assert.equal(during.json().sessions.length, countBefore + 1);
  assert.ok(during.json().sessions.some((entry) => entry.id === session.id));
});

test('pty backend: echo, stty size and live resize', { skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' }, async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: { cols: 80, rows: 24 } });
  assert.equal(created.status, 201);
  const session = created.json();
  assert.equal(session.backend, 'pty', 'auto backend should pick pty when the helper builds');
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const stream = openStream(port, session.id);
  t.after(() => stream.close());

  // Wait for the interactive prompt, then run a command through the PTY.
  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64('stty size && echo pty-$((20+22))\r') },
  });
  await stream.until((s) => s.text.includes('pty-42'));
  assert.match(stream.text, /24 80/);

  // Resize is a real TIOCSWINSZ — the shell sees the new size immediately.
  const resized = await request(port, `/api/terminal/${session.id}/resize`, {
    method: 'POST',
    body: { cols: 100, rows: 40 },
  });
  assert.equal(resized.status, 204);

  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64('stty size\r') },
  });
  await stream.until((s) => /40 100/.test(s.text));
  assert.match(stream.text, /24 80[\s\S]*40 100/);
});

test('pty backend: Home and End edit a readline command at the correct positions', { skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' }, async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: { cols: 80, rows: 24 } });
  assert.equal(created.status, 201);
  const session = created.json();
  assert.equal(session.backend, 'pty');
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }));

  const stream = openStream(port, session.id);
  t.after(() => stream.close());
  await stream.until((state) => state.text.includes('Run Command'));

  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64('printf HOME_END_OK\x1bOHecho HEAD; \x1bOF; echo TAIL\r') },
  });
  await stream.until((state) => state.text.includes('HEAD') && state.text.includes('HOME_END_OK') && state.text.includes('TAIL'));
  assert.match(stream.text, /HEAD[\s\S]*HOME_END_OK[\s\S]*TAIL/);
});

test('closing a terminal session terminates its owned background command', { skip: !ptyAvailable && 'PTY helper not buildable (no C compiler)' }, async () => {
  const directory = makeTmpDir();
  const pidFile = path.join(directory, 'child.pid');
  const created = await request(port, '/api/terminal', { method: 'POST', body: {} });
  const session = created.json();
  assert.equal(session.backend, 'pty');
  await request(port, `/api/terminal/${session.id}/input`, {
    method: 'POST',
    body: { data: b64(`sh -c 'trap "" HUP TERM; exec sleep 60' >/dev/null 2>&1 & echo $! > ${pidFile}\r`) },
  });
  const deadline = Date.now() + 5000;
  while (!fs.existsSync(pidFile) && Date.now() < deadline) await new Promise((resolve) => setTimeout(resolve, 25));
  assert.ok(fs.existsSync(pidFile), 'background command did not start');
  const pid = Number(fs.readFileSync(pidFile, 'utf8').trim());
  assert.ok(Number.isInteger(pid) && pid > 0);

  const removed = await request(port, `/api/terminal/${session.id}`, { method: 'DELETE' });
  assert.equal(removed.status, 204);
  const goneBy = Date.now() + 2000;
  let stillAlive = true;
  while (Date.now() < goneBy) {
    try {
      const stat = fs.readFileSync(`/proc/${pid}/stat`, 'utf8');
      const state = stat.slice(stat.lastIndexOf(')') + 2).split(/\s+/, 1)[0];
      stillAlive = state !== 'Z' && state !== 'X';
    } catch { stillAlive = false; }
    if (!stillAlive) break;
    await new Promise((resolve) => setTimeout(resolve, 25));
  }
  assert.equal(stillAlive, false, `PTY left background PID ${pid} running`);
});

test('SSE reconnect during the close grace keeps that terminal session alive', ptyOrSkip(), async (t) => {
  const created = await request(port, '/api/terminal', { method: 'POST', body: {} });
  const session = created.json();
  t.after(() => request(port, `/api/terminal/${session.id}`, { method: 'DELETE' }).catch(() => {}));
  const first = openStream(port, session.id);
  await request(port, `/api/terminal/${session.id}/input`, { method: 'POST', body: { data: b64('echo reconnect-ready\r') } });
  await first.until((state) => state.text.includes('reconnect-ready'));
  first.close();
  await new Promise((resolve) => setTimeout(resolve, 250));

  const second = openStream(port, session.id);
  t.after(() => second.close());
  const retained = await request(port, `/api/terminal/${session.id}`);
  assert.equal(retained.status, 200);
  await request(port, `/api/terminal/${session.id}/input`, { method: 'POST', body: { data: b64('echo reconnect-alive\r') } });
  await second.until((state) => state.text.includes('reconnect-alive'));
});

test('closing one terminal session leaves another session running', ptyOrSkip(), async (t) => {
  const first = (await request(port, '/api/terminal', { method: 'POST', body: {} })).json();
  const second = (await request(port, '/api/terminal', { method: 'POST', body: {} })).json();
  t.after(() => request(port, `/api/terminal/${second.id}`, { method: 'DELETE' }).catch(() => {}));
  const closed = await request(port, `/api/terminal/${first.id}`, { method: 'DELETE' });
  assert.equal(closed.status, 204);
  const remaining = await request(port, `/api/terminal/${second.id}`);
  assert.equal(remaining.status, 200);
  assert.equal(remaining.json().state, 'running');
});
