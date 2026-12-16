// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import { spawn } from 'node:child_process';
import { EventEmitter } from 'node:events';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { fileURLToPath } from 'node:url';

const FRAME_INPUT = 0x00;
const FRAME_CONTROL = 0x01;
const FRAME_SHUTDOWN = 0x02;
const DEFAULT_HISTORY_BYTES = 512 * 1024;
let realHost = 'tmos';
try {
  const h = fs.readFileSync('/etc/hostname', 'utf8').trim();
  if (h && h !== 'sandbox') realHost = h;
} catch {}
if (realHost === 'sandbox') realHost = process.env.HOSTNAME || 'tmos';
if (realHost === 'sandbox') realHost = 'tmos';

// A light two-line frame with orange accents and a plain identity/directory.
// Readline must exclude every colour sequence when calculating prompt width.
const BASH_PROMPT = [
  String.raw`\n\[\e[0;38;5;208m\]┌─[TMT] `,
  String.raw`\[\e[1;38;5;208m\]\u`,
  String.raw`\[\e[1;37m\]@${realHost}`,
  String.raw`\[\e[0;38;2;160;160;160m\] \w`,
  String.raw`\[\e[0m\]\n\[\e[38;5;208m\]└─> \[\e[0m\]`,
].join('');

function shellLaunch(shell, env) {
  const name = path.basename(shell).toLowerCase();
  if (name !== 'bash' && !/^bash[0-9.]+$/.test(name)) {
    return { command: shell, args: [], env };
  }

  const shellEnv = { ...env, SHELL: shell, PS1: BASH_PROMPT };
  // Bash can read this file for non-interactive shells. TMT sessions should
  // stay independent from startup files in the user's home directory.
  delete shellEnv.BASH_ENV;

  return {
    command: shell,
    args: ['--noprofile', '--rcfile', fileURLToPath(new URL('../../web/tmt.bashrc', import.meta.url)), '-i'],
    env: shellEnv,
  };
}

function inputFrame(payload) {
  const header = Buffer.allocUnsafe(5);
  header.writeUInt8(FRAME_INPUT, 0);
  header.writeUInt32BE(payload.length, 1);
  return Buffer.concat([header, payload]);
}

function resizeFrame(rows, cols) {
  const frame = Buffer.allocUnsafe(13);
  frame.writeUInt8(FRAME_CONTROL, 0);
  frame.writeUInt32BE(8, 1);
  frame.writeUInt32BE(rows, 5);
  frame.writeUInt32BE(cols, 9);
  return frame;
}

function shutdownFrame() {
  const frame = Buffer.allocUnsafe(5);
  frame.writeUInt8(FRAME_SHUTDOWN, 0);
  frame.writeUInt32BE(0, 1);
  return frame;
}

export class TerminalSession extends EventEmitter {
  constructor({ id, logger, backend, shell, term, cols, rows, helper, cwd, historyBytes }) {
    super();
    this.setMaxListeners(50);

    this.id = id;
    this.logger = logger.child({ session: id });
    this.backend = backend;
    this.shell = shell;
    this.term = term;
    this.cols = cols;
    this.rows = rows;
    this.helper = helper;
    this.cwd = cwd || process.env.HOME || os.homedir() || '/var/lib/tmos/tmsystem';
    this.historyBytes = historyBytes ?? DEFAULT_HISTORY_BYTES;

    this.state = 'starting';
    this.exitCode = null;
    this.exitSignal = null;
    this.createdAt = Date.now();
    this.lastActivityAt = this.createdAt;
    this.attachedStreams = 0;

    this.nextSeq = 1;
    this.chunks = [];
    this.bufferedBytes = 0;

    this.child = null;
    this.disposed = false;
    this.disposePromise = null;
  }

  start() {
    if (this.state !== 'starting') return this;

    const env = {
      ...process.env,
      TERM: this.term,
    };
    const launch = shellLaunch(this.shell, env);

    // Every session runs through the PTY helper; there is no pipe fallback.
    const child = spawn(this.helper, [
      '--rows', String(this.rows), '--cols', String(this.cols), '--', launch.command, ...launch.args,
    ], {
      stdio: ['pipe', 'pipe', 'pipe'],
      env: launch.env,
      cwd: this.cwd,
    });

    this.child = child;
    this.state = 'running';

    child.stdout.on('data', (data) => this.appendOutput(data));
    child.stderr.on('data', (data) => {
      const text = data.toString('utf8').trimEnd();
      if (text) this.logger.debug('backend stderr', { text: text.slice(0, 500) });
    });

    child.on('error', (err) => {
      this.logger.error('backend failed to start', { err });
      this.appendOutput(Buffer.from(`\r\n\x1b[31mtmt: cannot start the shell: ${err.message}\x1b[0m\r\n`));
      this.finish(null, null);
    });

    child.on('exit', (code, signal) => this.finish(code, signal));

    // A dead stdin must not crash the process — input to an exited session
    // is simply dropped by write().
    child.stdin.on('error', () => {});

    return this;
  }

  appendOutput(buffer) {
    if (this.disposed || buffer.length === 0) return;

    const data = buffer;
    const seq = this.nextSeq;
    this.nextSeq += 1;
    const chunk = { seq, buf: Buffer.from(data) };

    this.chunks.push(chunk);
    this.bufferedBytes += chunk.buf.length;
    while (this.bufferedBytes > this.historyBytes && this.chunks.length > 1) {
      const dropped = this.chunks.shift();
      this.bufferedBytes -= dropped.buf.length;
    }

    this.lastActivityAt = Date.now();
    this.emit('output', chunk);
  }

  write(payload) {
    if (this.state !== 'running' || !this.child || this.disposed) return false;
    if (payload.length === 0) return true;

    this.lastActivityAt = Date.now();
    this.child.stdin.write(inputFrame(payload));
    return true;
  }

  resize(cols, rows) {
    this.cols = cols;
    this.rows = rows;
    this.lastActivityAt = Date.now();

    if (this.state !== 'running' || !this.child) return false;
    this.child.stdin.write(resizeFrame(rows, cols));
    return true;
  }

  replay(afterSeq) {
    if (!Number.isFinite(afterSeq) || afterSeq <= 0) return this.chunks;
    return this.chunks.filter((chunk) => chunk.seq > afterSeq);
  }

  attach() {
    this.attachedStreams += 1;
    this.lastActivityAt = Date.now();
  }

  detach() {
    this.attachedStreams = Math.max(0, this.attachedStreams - 1);
    this.lastActivityAt = Date.now();
  }

  touch() {
    this.lastActivityAt = Date.now();
  }

  finish(code, signal) {
    if (this.state === 'exited') return;
    this.state = 'exited';
    this.exitCode = code;
    this.exitSignal = signal ?? null;
    this.lastActivityAt = Date.now();
    this.logger.info('shell exited', { code, signal });
    this.emit('exit', { code, signal: this.exitSignal });
  }

  async dispose() {
    if (this.disposePromise) return this.disposePromise;
    this.disposed = true;
    if (this.state !== 'exited') this.state = 'stopping';
    this.disposePromise = (async () => {
      const child = this.child;
      if (child && child.exitCode === null && child.signalCode === null) {
        if (child.stdin.writable) {
          child.stdin.write(shutdownFrame());
        }
        await new Promise((resolve) => {
          if (child.exitCode !== null || child.signalCode !== null) return resolve();
          const timeout = setTimeout(() => {
            try { child.kill('SIGKILL'); } catch {}
            resolve();
          }, 6500);
          timeout.unref();
          child.once('exit', () => { clearTimeout(timeout); resolve(); });
        });
      }
      this.removeAllListeners();
    })();
    return this.disposePromise;
  }

  summary() {
    return {
      id: this.id,
      backend: this.backend,
      state: this.state,
      cols: this.cols,
      rows: this.rows,
      shell: this.shell,
      createdAt: this.createdAt,
      exitCode: this.exitCode,
      nextSeq: this.nextSeq,
    };
  }
}
