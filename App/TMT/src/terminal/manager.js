// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import { randomUUID } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { NotFoundError, ValidationError, ConfigError } from '../core/errors.js';
import { TerminalSession } from './session.js';

const COLS_MIN = 10;
const COLS_MAX = 1000;
const ROWS_MIN = 5;
const ROWS_MAX = 1000;
const REAP_INTERVAL_MS = 60 * 1000;
const DISCONNECT_GRACE_MS = 5000;

function normalizeDimension(value, fallback, min, max, name) {
  const resolved = value === undefined || value === null || value === '' ? fallback : value;
  const num = typeof resolved === 'string' ? Number(resolved) : resolved;
  if (!Number.isInteger(num) || num < min || num > max) {
    throw new ValidationError(`${name} must be an integer between ${min} and ${max}`, {
      details: { name, min, max, got: resolved },
    });
  }
  return num;
}

export function createTerminalManager({ config, logger, probe }) {
  const sessions = new Map();
  const disconnectTimers = new Map();
  const reapedLogger = logger.child({ component: 'reaper' });

  function pickBackend() {
    // Only a real PTY is supported now; there is no fallback to run without
    // one. If the probe cannot provide a PTY, refuse to start rather than
    // silently degrading the terminal.
    if (!probe.available) {
      throw new ConfigError(`a PTY is not available: ${probe.reason}`, {
        code: 'PTY_UNAVAILABLE',
      });
    }
    return 'pty';
  }

  function resolveShell() {
    const configured = config.terminal.shell;
    if (configured) return configured;
    const fromEnv = process.env.SHELL;
    if (fromEnv && fromEnv.trim() !== '') return fromEnv.trim();
    if (fs.existsSync('/bin/bash')) return '/bin/bash';
    return '/bin/sh';
  }

  function create({ cols, rows, cwd } = {}) {
    if (sessions.size >= config.terminal.maxSessions) {
      throw new ValidationError(`Too many terminal sessions (limit ${config.terminal.maxSessions})`, {
        code: 'SESSION_LIMIT',
        status: 409,
      });
    }

    const backend = pickBackend();
    let workingDirectory;
    if (cwd !== undefined) {
      if (typeof cwd !== 'string' || !path.isAbsolute(cwd) || !fs.existsSync(cwd) || !fs.statSync(cwd).isDirectory()) {
        throw new ValidationError('cwd must be an existing absolute directory path');
      }
      workingDirectory = path.resolve(cwd);
    }
    const session = new TerminalSession({
      id: randomUUID(),
      logger,
      backend,
      shell: resolveShell(),
      term: config.terminal.term,
      cols: normalizeDimension(cols, 80, COLS_MIN, COLS_MAX, 'cols'),
      rows: normalizeDimension(rows, 24, ROWS_MIN, ROWS_MAX, 'rows'),
      helper: config.paths.ptyHelperBin,
      cwd: workingDirectory,
    });

    sessions.set(session.id, session);
    session.once('exit', () => session.touch());
    session.start();
    logger.info('session created', { id: session.id, backend, cols: session.cols, rows: session.rows });
    return session;
  }

  function get(id) {
    const session = sessions.get(String(id));
    if (!session) throw new NotFoundError(`No terminal session: ${id}`);
    return session;
  }

  function cancelDisconnectCleanup(id) {
    const timer = disconnectTimers.get(String(id));
    if (timer) clearTimeout(timer);
    disconnectTimers.delete(String(id));
  }

  function scheduleDisconnectCleanup(id) {
    const key = String(id);
    cancelDisconnectCleanup(key);
    const session = sessions.get(key);
    if (!session || session.state !== 'running' || session.attachedStreams > 0) return;
    const timer = setTimeout(() => {
      disconnectTimers.delete(key);
      const current = sessions.get(key);
      if (current && current.attachedStreams === 0 && current.state === 'running') {
        reapedLogger.info('closing session after disconnected client grace period', { id: key });
        void remove(key).catch((err) => reapedLogger.error('disconnected session cleanup failed', { id: key, err }));
      }
    }, DISCONNECT_GRACE_MS);
    timer.unref();
    disconnectTimers.set(key, timer);
  }

  async function remove(id) {
    const session = get(id);
    cancelDisconnectCleanup(session.id);
    await session.dispose();
    sessions.delete(session.id);
    logger.info('session removed', { id: session.id });
    return session;
  }

  function list() {
    return [...sessions.values()].map((session) => session.summary());
  }

  async function shutdown() {
    for (const timer of disconnectTimers.values()) clearTimeout(timer);
    disconnectTimers.clear();
    await Promise.all([...sessions.values()].map((session) => session.dispose()));
    sessions.clear();
  }

  // A page that crashed without saying goodbye leaves its shell behind —
  // reap running sessions nothing has read from or written to for 30 minutes,
  // and exited sessions nothing is listening on for five minutes.
  const reaper = setInterval(() => {
    const now = Date.now();
    for (const session of [...sessions.values()]) {
      const idle = now - session.lastActivityAt;
      const quiet = session.attachedStreams === 0;
      const runningStale = session.state === 'running' && quiet && idle > config.terminal.idleTimeoutMs;
      const exitedStale = session.state === 'exited' && quiet && idle > 5 * 60 * 1000;
      if (runningStale || exitedStale) {
        reapedLogger.info('reaping stale session', { id: session.id, state: session.state, idleMs: idle });
        void remove(session.id).catch((err) => reapedLogger.error('stale session cleanup failed', { id: session.id, err }));
      }
    }
  }, REAP_INTERVAL_MS);
  reaper.unref();

  return { create, get, remove, list, shutdown, scheduleDisconnectCleanup, cancelDisconnectCleanup, pickBackend, sessions };
}
