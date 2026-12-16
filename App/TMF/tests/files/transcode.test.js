import test from 'node:test';
import assert from 'node:assert/strict';
import {
  VIDEO_ENCODER,
  buildVideoTranscodeArgs,
  findGpuRenderDevice,
  selectVideoEncoder,
} from '../../src/files/transcode.js';

test('findGpuRenderDevice accepts supported Intel and AMD PCI vendors', async () => {
  const vendors = new Map([
    ['/sys/class/drm/renderD128/device/vendor', '0x8086\n'],
    ['/sys/class/drm/renderD129/device/vendor', '0x1002\n'],
  ]);
  const found = await findGpuRenderDevice({
    readdir: async () => ['renderD128', 'card0', 'renderD129'],
    readFile: async (file) => {
      if (!vendors.has(file)) throw new Error('missing vendor');
      return vendors.get(file);
    },
    access: async (device) => {
      if (device !== '/dev/dri/renderD128') throw new Error('device unavailable');
    },
  });

  assert.equal(found, '/dev/dri/renderD128');
});

test('findGpuRenderDevice returns null if no supported DRM node is usable', async () => {
  const found = await findGpuRenderDevice({
    readdir: async () => ['renderD128'],
    readFile: async () => '0x10de',
    access: async () => {},
  });
  assert.equal(found, null);
});

test('TMF selects hardware VA-API only after the encoder probe passes', () => {
  const available = new Set(['libopenh264', 'h264_vaapi']);
  assert.equal(VIDEO_ENCODER, 'h264_vaapi');
  assert.deepEqual(selectVideoEncoder({
    device: '/dev/dri/renderD129',
    available,
    vaapiReady: true,
  }), { name: 'h264_vaapi', device: '/dev/dri/renderD129' });

  assert.equal(selectVideoEncoder({
    device: '/dev/dri/renderD129',
    available,
    vaapiReady: false,
  }), null);
  assert.equal(selectVideoEncoder({
    device: null,
    available,
    vaapiReady: true,
  }), null);
  assert.equal(selectVideoEncoder({
    device: '/dev/dri/renderD129',
    available: new Set(['libopenh264']),
    vaapiReady: true,
  }), null);
});

test('transcode uploads frames to the selected VA-API node for hardware H.264 encoding', () => {
  const args = buildVideoTranscodeArgs({
    encoder: { name: 'h264_vaapi', device: '/dev/dri/renderD129' },
    input: '/tmp/source.webm',
    output: '/tmp/converted.mp4',
  });

  assert.deepEqual(args, [
    '-y', '-vaapi_device', '/dev/dri/renderD129',
    '-i', '/tmp/source.webm',
    '-vf', 'format=nv12,hwupload',
    '-c:v', 'h264_vaapi', '-rc_mode', 'CQP', '-qp', '23',
    '-c:a', 'aac', '-b:a', '128k', '-movflags', '+faststart', '/tmp/converted.mp4',
  ]);
});

test('TMF refuses software video encoders and never builds VA-API without a GPU node', () => {
  assert.throws(() => buildVideoTranscodeArgs({
    encoder: { name: 'libopenh264', device: null },
    input: '/tmp/source.webm',
    output: '/tmp/converted.mp4',
  }), /Unsupported TMF video encoder/);
  assert.throws(() => buildVideoTranscodeArgs({
    encoder: { name: 'h264_vaapi', device: null },
    input: '/tmp/source.webm',
    output: '/tmp/converted.mp4',
  }), /VA-API requires a supported GPU render device/);
});

test('TMF VA-API probe uses an encoder-supported frame size and writes failure details to its app logger', async () => {
  const { probeVaapi } = await import('../../src/files/transcode.js');
  const messages = [];
  const logger = { error: (message, details) => messages.push({ message, details }) };
  let args;
  const ready = await probeVaapi('/dev/dri/renderD129', {
    runner: async (received) => { args = received; throw Object.assign(new Error('VAAPI init failed'), { code:1, stderr:'frame too small' }); },
    logger,
  });
  assert.equal(ready, false);
  assert.ok(args.includes('color=c=black:s=256x256:r=1'));
  assert.equal(messages[0].details.device, '/dev/dri/renderD129');
  assert.equal(messages[0].details.exitCode, 1);
  assert.match(messages[0].details.stderr, /frame too small/);
});
