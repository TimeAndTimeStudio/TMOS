import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { createStreamManager } from '../../src/stream/session.js';
import { fakeSpawn } from '../helpers/fake-ffmpeg.js';

test('native KMS publisher supplies the H.264 stream to FFmpeg without raw frames in Node', async (t) => {
  const publisher = fakeSpawn();
  const mediaChild = new EventEmitter();
  let stopped = false;
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg',
    encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://example.invalid/live/test', quality: '1080p60' }),
    logger: { info() {}, warn() {}, error() {} },
    spawnFn: publisher.spawnFn,
    videoSources: {
      desktop: {
        async startPublisher({ fps, destination, onStatus }) {
          assert.equal(fps, 60);
          assert.equal(destination, publisher.spawned[0].child.stdin);
          onStatus({ captured: 1, encoded: 1, encodedFps: 60, compositedFps: 60 });
          return { child: mediaChild, async stop() { stopped = true; } };
        },
      },
    },
  });
  t.after(() => manager.shutdown());

  await manager.start({ audio: false });

  assert.equal(manager.status().state, 'live');
  const args = publisher.spawned[0].args;
  assert.ok(args.includes('pipe:0'), 'FFmpeg reads the native Matroska publisher stream');
  assert.ok(args.includes('matroska'));
  assert.ok(args.includes('copy'), 'FFmpeg copies the already-encoded H.264 video');
  assert.ok(!args.includes('rawvideo'));
  assert.ok(!args.includes('rgba'));

  await manager.stop();
  assert.equal(stopped, true);
  assert.equal(manager.status().state, 'idle');
});

test('publisher does not emit CPU video frames into the FFmpeg input', async () => {
  const publisher = fakeSpawn();
  const capture = { child: new EventEmitter(), stop: async () => {} };
  const manager = createStreamManager({
    ffmpegPath: '/usr/bin/ffmpeg', encoder: 'h264_vaapi',
    readSettings: () => ({ rtmpUrl: 'rtmp://example.invalid/live/test', quality: '1080p30' }),
    logger: { info() {}, warn() {}, error() {} }, spawnFn: publisher.spawnFn,
    videoSources: { desktop: { startPublisher: async () => capture } },
  });
  try {
    await manager.start({ audio: false });
    assert.equal(manager.ingest, undefined);
    assert.equal(manager.status().stats.videoBytes, 0);
  } finally {
    await manager.shutdown();
  }
});
