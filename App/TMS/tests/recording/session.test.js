import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { EventEmitter } from 'node:events';
import { Writable } from 'node:stream';
import { createRecordingManager } from '../../src/recording/session.js';

function recorderChild(output) {
  const child = new EventEmitter();
  child.exitCode = null;
  child.signalCode = null;
  const stderr = new EventEmitter();
  stderr.setEncoding = () => {};
  const stdin = new Writable({
    write(_chunk, _encoding, callback) { callback(); },
    final(callback) {
      fs.writeFileSync(output, Buffer.alloc(2048));
      child.exitCode = 0;
      queueMicrotask(() => child.emit('close', 0, null));
      callback();
    },
  });
  const audio = new Writable({
    write(_chunk, _encoding, callback) { callback(); },
    final(callback) { callback(); },
  });
  child.stdin = stdin;
  child.stderr = stderr;
  child.stdio = [stdin, null, stderr, audio];
  child.kill = () => {
    child.exitCode = 0;
    queueMicrotask(() => child.emit('close', 0, null));
    return true;
  };
  return child;
}

function fakeDesktop({ fail = false, noDisplay = false } = {}) {
  const calls = [];
  const publishers = [];
  return {
    calls,
    publishers,
    status: () => ({
      displayId: noDisplay ? null : 'a'.repeat(16),
      hasFrame: !noDisplay,
      state: 'ready',
    }),
    async startPublisher(options) {
      calls.push(options);
      if (fail) throw new Error('media engine failed');
      const child = new EventEmitter();
      child.exitCode = null;
      child.signalCode = null;
      let stopped = false;
      publishers.push(child);
      return {
        child,
        async stop() {
          if (stopped) return;
          stopped = true;
          options.destination.end?.();
          child.exitCode = 0;
          child.emit('close', 0, null);
        },
      };
    },
  };
}

function fakeAudio() {
  const events = { starts: 0, stops: 0 };
  return {
    events,
    async start() { events.starts += 1; },
    async stop() { events.stops += 1; },
  };
}

function fixture({
  desktop = fakeDesktop(),
  audioEnabled = false,
  failSpawn = false,
  probeFn,
  transcodeFn,
  vaapiDevice,
} = {}) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-recording-'));
  const audio = fakeAudio();
  const spawns = [];
  const manager = createRecordingManager({
    recordingsDir: dir,
    desktop,
    nativeAudio: audio,
    spawnFn: (_ffmpeg, args) => {
      if (failSpawn) throw new Error('spawn failed');
      const output = args.at(-1);
      const child = recorderChild(output);
      spawns.push({ args, child });
      return child;
    },
    readSettings: () => ({ micVolume: 1.5, micGate: 0, noiseSuppression: true }),
    remuxFn: async (_ffmpeg, input, output) => { fs.copyFileSync(input, output); },
    transcodeFn: transcodeFn ?? (async () => {}),
    vaapiDevice,
    probeFn: probeFn ?? (async () => ({
      width: 1920, height: 1080, fps: 60, codec: 'h264', durationMs: 5000, audio: audioEnabled,
    })),
  });
  return { dir, manager, desktop, audio, spawns };
}

test('start, block a second start, stop and publish a verified MP4', async () => {
  const { dir, manager, desktop, spawns } = fixture();
  try {
    const started = await manager.start({ audio: false });
    assert.equal(started.state, 'recording');
    assert.equal(started.width, 1920);
    assert.equal(started.height, 1080);
    assert.equal(started.fps, 60);
    assert.equal(desktop.calls[0].fps, 60);
    assert.ok(spawns[0].args.includes('-c:v'));
    assert.ok(spawns[0].args.includes('copy'));

    await assert.rejects(manager.start({ audio: false }), /already in progress/);

    const stopped = await manager.stop();
    assert.equal(stopped.state, 'ready');
    assert.equal(stopped.durationMs, 5000);
    assert.match(stopped.file, /^TMS-.*\.mp4$/);
    assert.ok(fs.existsSync(path.join(dir, stopped.file)));
    assert.equal(fs.readdirSync(dir).some((name) => name.startsWith('.recording-')), false);
    assert.ok(fs.existsSync(path.join(dir, stopped.file.replace(/\.mp4$/, '.json'))));

    const list = await manager.list();
    assert.equal(list.length, 1);
    assert.equal(list[0].durationMs, 5000);
    await assert.rejects(manager.stop(), /No screen recording/);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('starts audio capture on fd 3 and stops it with the recording', async () => {
  const { dir, manager, audio, spawns } = fixture({ audioEnabled: true });
  try {
    await manager.start({ audio: true, micEnabled: true, micVolume: 2, micGate: 10 });
    assert.equal(audio.events.starts, 1);
    assert.ok(spawns[0].args.includes('pipe:3'));
    await manager.stop();
    assert.ok(audio.events.stops >= 1);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('refuses to start before DRM/KMS capture is ready', async () => {
  const { dir, manager } = fixture({ desktop: fakeDesktop({ noDisplay: true }) });
  try {
    await assert.rejects(manager.start({ audio: false }), /Start DRM\/KMS screen capture/);
    assert.equal(manager.status().state, 'idle');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('failed media start leaves no temporary file and reports the error', async () => {
  const { dir, manager } = fixture({ desktop: fakeDesktop({ fail: true }) });
  try {
    await assert.rejects(manager.start({ audio: false }), /Could not start screen recording/);
    assert.equal(manager.status().state, 'failed');
    assert.equal(fs.readdirSync(dir).filter((name) => name.startsWith('.recording-')).length, 0);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('a dead capture process fails the recording instead of leaving it running', async () => {
  const { dir, manager, desktop } = fixture();
  try {
    await manager.start({ audio: false });
    desktop.publishers[0].emit('close', 1, null);
    await new Promise((resolve) => setTimeout(resolve, 20));
    assert.equal(manager.status().state, 'failed');
    assert.match(manager.status().error, /media engine stopped/);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('a non-CFR source is transcoded once with VA-API before publishing', async () => {
  let probes = 0;
  const transcodes = [];
  const { dir, manager } = fixture({
    vaapiDevice: '/dev/dri/renderD128',
    probeFn: async () => {
      probes += 1;
      if (probes === 1) {
        throw Object.assign(new Error('The recording frame rate is 59.94, not 60'), {
          code: 'RECORDING_INVALID',
        });
      }
      return { width: 1920, height: 1080, fps: 60, codec: 'h264', durationMs: 5000, audio: false };
    },
    transcodeFn: async (_ffmpeg, input, output, device) => {
      transcodes.push({ input, output, device });
      fs.copyFileSync(input, output);
    },
  });
  try {
    await manager.start({ audio: false });
    const result = await manager.stop();
    assert.equal(result.state, 'ready');
    assert.equal(result.transcoded, true);
    assert.equal(transcodes.length, 1);
    assert.equal(transcodes[0].device, '/dev/dri/renderD128');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('recording IDs cannot escape the recordings directory', async () => {
  const { dir, manager } = fixture();
  try {
    for (const id of ['../secret', 'a/b', '.hidden', '', '..']) {
      assert.throws(() => manager.file(id), /Invalid recording ID/);
    }
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('delete removes only the selected MP4 and sidecar', async () => {
  const { dir, manager } = fixture();
  try {
    const base = path.join(dir, 'TMS-2026-11-18_10-00-00-abc123');
    fs.writeFileSync(`${base}.mp4`, Buffer.alloc(10));
    fs.writeFileSync(`${base}.json`, '{}');
    fs.writeFileSync(path.join(dir, 'keep.txt'), 'x');
    const result = await manager.remove('TMS-2026-11-18_10-00-00-abc123');
    assert.equal(result.deleted, true);
    assert.equal(fs.existsSync(`${base}.mp4`), false);
    assert.equal(fs.existsSync(`${base}.json`), false);
    assert.equal(fs.existsSync(path.join(dir, 'keep.txt')), true);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});
