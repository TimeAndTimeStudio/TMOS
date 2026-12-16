// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';

const COMPILERS = ['cc', 'gcc', 'clang'];
const COMPILE_TIMEOUT_MS = 30 * 1000;
const PROBE_TIMEOUT_MS = 5 * 1000;
const HELPER_PROTOCOL_REVISION = '2';

const probes = new Map();

// Building the helper is a one-shot `cc -o <bin> <source>` into the data
// directory — no makefile, no node-gyp, nothing kept in the repo. Returns null
// on success, or a human-readable reason.
function build(source, bin) {
  let dir;
  try {
    dir = path.dirname(bin);
    fs.mkdirSync(dir, { recursive: true });
  } catch (err) {
    return `cannot create ${dir}: ${err.message}`;
  }

  const tmp = `${bin}.${process.pid}.tmp`;
  let last = null;

  for (const cc of COMPILERS) {
    const run = spawnSync(cc, ['-O2', '-std=c11', '-o', tmp, source], {
      timeout: COMPILE_TIMEOUT_MS,
      encoding: 'utf8',
    });
    if (run.error) {
      last = `${cc}: ${run.error.message}`;
      continue;
    }
    if (run.status === 0) {
      try {
        fs.chmodSync(tmp, 0o755);
        fs.renameSync(tmp, bin); // atomic: a concurrent probe never sees a half build
        return null;
      } catch (err) {
        last = `cannot install the helper at ${bin}: ${err.message}`;
        break;
      }
    }
    last = `${cc} exited ${run.status}: ${String(run.stderr ?? '').trim().slice(0, 300)}`;
    fs.rmSync(tmp, { force: true });
  }

  fs.rmSync(tmp, { force: true });
  return last ?? 'no C compiler found (tried: cc, gcc, clang)';
}

function needsBuild(source, bin) {
  try {
    return fs.statSync(bin).mtimeMs < fs.statSync(source).mtimeMs;
  } catch {
    return true;
  }
}

function hasCompatibleProtocol(bin) {
  const run = spawnSync(bin, ['--protocol-revision'], { timeout: PROBE_TIMEOUT_MS, encoding: 'utf8' });
  return !run.error && run.status === 0 && run.stdout.trim() === HELPER_PROTOCOL_REVISION;
}

// Full terminals need a PTY, and a PTY needs ioctls Node cannot make — so a
// small C helper does the job. Probe once per (source, binary): the source is
// present, it builds with the local compiler, and the binary can hand out a
// PTY. A probe failure is fatal: sessions refuse to start without one.
export function probePty({ source = null, bin = null } = {}) {
  const key = `${source}\0${bin}`;
  const cached = probes.get(key);
  if (cached) return cached;

  const result = { available: false, reason: 'not probed' };

  if (!source || !fs.existsSync(source)) {
    result.reason = `helper source not found: ${source ?? '(no path)'}`;
  } else if (!bin) {
    result.reason = 'helper binary path not configured';
  } else {
    if (needsBuild(source, bin) || !hasCompatibleProtocol(bin)) {
      const failure = build(source, bin);
      if (failure) result.reason = `cannot build the pty helper: ${failure}`;
    }

    if (result.reason === 'not probed') {
      if (!hasCompatibleProtocol(bin)) {
        result.reason = `PTY helper protocol mismatch (expected ${HELPER_PROTOCOL_REVISION})`;
      }
    }

    if (result.reason === 'not probed') {
      const run = spawnSync(bin, ['--probe'], { timeout: PROBE_TIMEOUT_MS, stdio: 'ignore' });
      if (run.error) {
        result.reason = `helper not runnable: ${run.error.message}`;
      } else if (run.status !== 0) {
        result.reason = `helper probe failed (exit ${run.status})`;
      } else {
        result.available = true;
        result.reason = null;
      }
    }
  }

  const frozen = Object.freeze(result);
  probes.set(key, frozen);
  return frozen;
}

export function resetPtyProbeForTests() {
  probes.clear();
}
