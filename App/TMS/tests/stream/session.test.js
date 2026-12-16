// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { createStreamManager } from '../../src/stream/session.js';
import { STREAM_AUDIO_FILTER } from '../../src/stream/ffmpeg.js';

function makeChild() {
  const events = new EventEmitter();
  const stream = (name) => {
    const target = new EventEmitter();
    target.name = name;
    target.destroyed = false;
    target.writableLength = 0;
    target.chunks = [];
    target.ended = false;
    target.write = function write(chunk) {
      this.chunks.push(Buffer.from(chunk));
      return true;
    };
    target.end = function end() {
      this.ended = true;
    };
    return target;
  };

  const stdin = stream('stdin');
  const audio = stream('audio');
  const stderr = stream('stderr');

  const child = Object.assign(events, {
    stdin,
    stderr,
    stdio: [stdin, null, stderr, audio],
    audio,
    exitCode: null,
    signalCode: null,
    killedWith: null,
    kill(signal) {
      this.killedWith = signal;
      this.exitCode = 0;
      queueMicrotask(() => events.emit('close', 0, signal));
      return true;
    },
  });
  return child;
}

function makeManager({ settings = {}, children = [] } = {}) {
  const spawned = [];
  const captureReports = [];
  const manager = createStreamManager({
    ffmpegPath: 'ffmpeg',
    encoder: 'h264_vaapi',
    vaapiDevice: '/dev/dri/renderD129',
    readSettings: () => ({
      rtmpUrl: 'rtmp://host/live/KEY',
      quality: '1080p30',
      ...settings,
    }),
    logger: null,
    videoSources: {
      desktop: {
        async startPublisher({ onStatus }) {
          captureReports.push(onStatus);
          const child = new EventEmitter();
          child.exitCode = null;
          child.signalCode = null;
          return { child, async stop() {} };
        },
      },
    },
    spawnFn: (path, args, options) => {
      const child = makeChild();
      spawned.push({ path, args, options, child });
      children.push(child);
      return child;
    },
  });
  return { manager, spawned, captureReports };
}

test('start → live → stop follows the native KMS status events', async () => {
  const { manager, spawned, captureReports } = makeManager();

  const started = await manager.start({ audio: true });
  assert.equal(started.state, 'starting');
  assert.equal(started.audio, true);
  assert.equal(started.encoder, 'h264_vaapi via DRM/KMS media engine');
  assert.equal(started.target, 'rtmp://host/live/****');
  assert.equal(started.quality, '1080p30');
  assert.equal(spawned.length, 1);
  assert.equal(spawned[0].path, 'ffmpeg');
  assert.equal(spawned[0].options.stdio.join(','), 'pipe,ignore,pipe,pipe');

  const args = spawned[0].args.join(' ');
  assert.ok(args.includes('-i pipe:0'));
  assert.ok(args.includes('-i pipe:3'));
  assert.equal(spawned[0].args.at(-1), 'rtmp://host/live/KEY');

  assert.equal(manager.attach, undefined);

  captureReports[0]({ captured: 1, encoded: 0, compositedFps: 30, encodedFps: 0 });
  const live = manager.status();
  assert.equal(live.state, 'live');
  assert.equal(live.stats.videoFrames, 1);
  assert.equal(live.stats.videoBytes, 0, 'video bytes never pass through Node');
  spawned[0].child.stderr.emit('data', Buffer.from('TMS_VIDEO_BYTES=245\n'));
  assert.equal(manager.status().stats.encodedFrames, 1);
  assert.equal(manager.status().stats.encodedVideoBytes, 245);

  assert.equal(spawned[0].child.stdin.chunks.length, 0, 'H.264 arrives from the native KMS producer');
  assert.equal(spawned[0].child.audio.chunks.length, 0, 'PipeWire audio writes directly to the audio pipe');

  const stopped = await manager.stop('requested');
  assert.equal(stopped.state, 'idle');
  assert.equal(manager.status().state, 'idle');
  assert.equal(spawned[0].child.killedWith, 'SIGTERM');
  assert.equal(spawned[0].child.stdin.ended, true);
  assert.equal(spawned[0].child.audio.ended, true);
});

test('DRM/KMS stream closes the Matroska producer before ending the publisher input', async () => {
  const publisher = makeChild();
  const media = new EventEmitter();
  media.exitCode = null;
  media.signalCode = null;
  const order = [];
  publisher.stdin.end = function end() { order.push('publisher-eof'); this.ended = true; };
  publisher.kill = function kill(signal) {
    order.push(`publisher-${signal}`);
    this.killedWith = signal; this.exitCode = 0;
    queueMicrotask(() => this.emit('close', 0, signal));
    return true;
  };
  media.kill = function kill(signal) {
    this.signalCode = signal;
    queueMicrotask(() => this.emit('close', 0, signal));
    return true;
  };
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg', encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://host/live/KEY', quality: '1080p60' }),
    spawnFn: () => publisher,
    videoSources: { desktop: {
      startPublisher: async ({ onStatus }) => {
        onStatus({ captured: 1, captureFps: 60, compositedFps: 30, encoded: 1, encodedFps: 30 });
        return { child: media, stop: async () => { order.push('media-stopped'); } };
      },
    } },
  });
  const started = await manager.start({ source: 'screen', audio: false });
  assert.equal(started.state, 'live');
  assert.equal(started.encoder, 'h264_vaapi via DRM/KMS media engine');
  assert.equal(started.stats.submittedFps, 30, 'stream submission rate comes from composited output, not broker sampling');
  assert.ok(started.stats.encodedFps >= 0);
  assert.ok(order.length === 0);
  const stopped = await manager.stop();
  assert.equal(stopped.state, 'idle');
  assert.deepEqual(order, ['media-stopped', 'publisher-eof', 'publisher-SIGTERM']);
});

test('Android RTMP uses the native DRM/KMS publisher instead of the CPU/JPEG worker', async () => {
  const publisher = makeChild();
  const media = new EventEmitter();
  media.exitCode = null; media.signalCode = null;
  const order = []; let publisherArgs = [];
  publisher.stdin.end = function end() { order.push('publisher-eof'); this.ended = true; };
  publisher.kill = function kill(signal) { order.push(`publisher-${signal}`); this.exitCode = 0; queueMicrotask(() => this.emit('close', 0, signal)); return true; };
  media.kill = function kill(signal) { this.signalCode = signal; queueMicrotask(() => this.emit('close', 0, signal)); return true; };
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg', encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://host/live/KEY', quality: '1080p60' }),
    spawnFn: (_path, args) => { publisherArgs = args; return publisher; },
    videoSources: { phone: {
      startPublisher: async ({ fps, onStatus }) => {
        assert.equal(fps, 60);
        onStatus({ captured: 1, compositedFps: 60, encodedFps: 60 });
        return { child: media, stop: async () => { order.push('android-gpu-composition-stopped'); } };
      },
    } },
  });
  const started = await manager.start({ source: 'android', audio: false });
  assert.equal(started.state, 'live');
  assert.match(started.encoder, /DRM\/KMS media engine/);
  assert.ok(publisherArgs.includes('copy'), 'RTMP publisher copies native H.264 instead of encoding video a second time');
  assert.ok(publisher.stdin.chunks.length === 0, 'video packets arrive from the native producer, not JS pixel ingest');
  await manager.stop();
  assert.deepEqual(order, ['android-gpu-composition-stopped', 'publisher-eof', 'publisher-SIGTERM']);
});

test('configured video sources fail closed instead of falling back to software composition', async () => {
  const publisher = makeChild();
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg', encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://host/live/KEY', quality: '1080p30' }),
    spawnFn: () => publisher,
    videoSources: { phone: { frame: () => Buffer.from('legacy jpeg') } },
  });
  await assert.rejects(manager.start({ source: 'android', audio: false }), /software\/JPEG fallback is disabled/);
  assert.equal(publisher.exitCode, null, 'reject before starting the RTMP publisher');
});

test('process shutdown awaits DRM/KMS and publisher cleanup without restarting preview', async () => {
  const publisher = makeChild();
  const media = new EventEmitter();
  media.exitCode = null; media.signalCode = null;
  const order = [];
  publisher.stdin.end = function end() { order.push('publisher-eof'); this.ended = true; };
  publisher.kill = function kill(signal) { order.push(`publisher-${signal}`); this.exitCode = 0; queueMicrotask(() => this.emit('close', 0, signal)); return true; };
  media.kill = function kill(signal) { this.signalCode = signal; queueMicrotask(() => this.emit('close', 0, signal)); return true; };
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg', encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://host/live/KEY', quality: '1080p30' }),
    spawnFn: () => publisher,
    videoSources: { desktop: {
      startPublisher: async ({ onStatus }) => {
        onStatus({ captured: 1, captureFps: 30 });
        return { child: media, stop: async ({ resumePreview }) => { order.push(`media-stopped-resume=${resumePreview}`); } };
      },
    } },
  });
  await manager.start({ source: 'screen', audio: false });
  await manager.shutdown();
  assert.equal(manager.status().state, 'idle');
  assert.deepEqual(order, ['media-stopped-resume=false', 'publisher-eof', 'publisher-SIGTERM']);
});

test('the stream manager exposes no JavaScript raw-frame ingestion path', async () => {
  const { manager, spawned } = makeManager();
  await manager.start({ audio: false });
  assert.equal(manager.ingest, undefined);
  const args = spawned[0].args.join(' ');
  assert.doesNotMatch(args, /rawvideo|rgba/);
  assert.ok(spawned[0].child.stdin.chunks.length === 0);
  await manager.stop();
});

test('a second stream is refused while one is running', async () => {
  const { manager } = makeManager();
  await manager.start();
  await assert.rejects(() => manager.start(), (err) => {
    assert.equal(err.code, 'STREAM_ALREADY_RUNNING');
    assert.equal(err.status, 409);
    return true;
  });
  await manager.stop();
  await assert.rejects(() => manager.stop(), (err) => {
    assert.equal(err.code, 'STREAM_NOT_RUNNING');
    return true;
  });
});

test('no RTMP URL anywhere → 400 before ffmpeg is spawned', async () => {
  const { manager, spawned } = makeManager({ settings: { rtmpUrl: null } });
  await assert.rejects(() => manager.start({}), (err) => {
    assert.equal(err.code, 'RTMP_URL_MISSING');
    assert.equal(err.status, 400);
    return true;
  });
  assert.equal(spawned.length, 0);
});

test('a non-RTMP URL in the start body is refused', async () => {
  const { manager, spawned } = makeManager();
  await assert.rejects(() => manager.start({ rtmpUrl: 'srt://host:9000' }), (err) => {
    assert.equal(err.code, 'RTMP_ONLY');
    return true;
  });
  assert.equal(spawned.length, 0);
});

test('ffmpeg dying is reported as an error session, and can be restarted', async () => {
  const { manager, spawned } = makeManager();
  const started = await manager.start();
  const child = spawned[0].child;

  child.exitCode = 1;
  child.emit('close', 1, null);

  const failed = manager.status();
  assert.equal(failed.state, 'error');
  assert.equal(failed.error.code, 'FFMPEG_EXITED');
  assert.match(failed.error.message, /exited with code 1/);

  // The next start replaces the errored session instead of refusing it.
  const again = await manager.start();
  assert.equal(again.state, 'starting');
  assert.notEqual(again.id, started.id);
  await manager.stop();
});

test('stream state does not depend on a browser WebSocket client', async () => {
  const { manager, captureReports } = makeManager();
  const started = await manager.start();

  assert.equal(manager.attach, undefined);
  captureReports[0]({ captured: 1, encoded: 1, compositedFps: 30, encodedFps: 30 });
  assert.equal(manager.status().state, 'live');
  assert.equal(manager.status().error, null);
  await manager.stop();
});

test('both capture modes receive a safety limiter without a second neural denoiser', async () => {
  const on = makeManager();
  await on.manager.start();
  assert.ok(on.spawned[0].args.join(' ').includes(STREAM_AUDIO_FILTER));

  const off = makeManager({ settings: { noiseSuppression: false } });
  await off.manager.start();
  assert.ok(off.spawned[0].args.join(' ').includes(STREAM_AUDIO_FILTER));

  const muted = makeManager({ settings: { noiseSuppression: true } });
  await muted.manager.start({ audio: false });
  assert.ok(!muted.spawned[0].args.join(' ').includes(STREAM_AUDIO_FILTER));
});

test('an encoder error remains visible to HTTP status polling', async () => {
  const {manager,spawned}=makeManager();await manager.start();
  spawned[0].child.emit('error',new Error('test encoder failure'));
  await new Promise(resolve=>setTimeout(resolve,180));
  assert.equal(manager.status().state,'error');assert.equal(manager.status().error.code,'FFMPEG_SPAWN_FAILED');manager.shutdown();
});

test('a previous encoder exit cannot fail a newer session', async () => {
  const {manager,spawned}=makeManager();await manager.start();const old=spawned[0].child;old.kill=()=>true;
  old.emit('error',new Error('old encoder failed'));
  const next=await manager.start();old.emit('close',1,null);old.stderr.emit('data','old error log');
  assert.equal(manager.status().id,next.id);assert.equal(manager.status().state,'starting');assert.deepEqual(manager.status().stderrTail,[]);manager.shutdown();
});

test('a gap after the first captured frame does not stop the stream', async () => {
  const originalInterval=globalThis.setInterval, originalNow=Date.now;const ticks=[];
  const {manager,captureReports}=makeManager();
  try{
    globalThis.setInterval=(callback)=>{ticks.push(callback);return{unref(){}};};
    await manager.start({audio:false});globalThis.setInterval=originalInterval;
    captureReports[0]({captured:1,encoded:1,compositedFps:30,encodedFps:30});
    const now=Date.now();Date.now=()=>now+11000;for(const tick of ticks)tick();
    assert.equal(manager.status().state,'live');assert.equal(manager.status().error,null);
  }finally{globalThis.setInterval=originalInterval;Date.now=originalNow;manager.shutdown();}
});

test('encoder pipe errors become session errors instead of an uncaught EPIPE', async () => {
  const {manager,spawned}=makeManager();await manager.start();
  spawned[0].child.stdin.emit('error',new Error('EPIPE'));
  assert.equal(manager.status().state,'error');assert.equal(manager.status().error.code,'FFMPEG_INPUT_CLOSED');manager.shutdown();
});
