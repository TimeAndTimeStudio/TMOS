// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {
  STREAM_AUDIO_FILTER,
  ENCODER_CANDIDATES,
  buildFfmpegArgs,
  buildFfmpegPublisherArgs,
  encoderArgs,
  findVaapiDevice,
  listVaapiDevices,
  isVaapiDevice,
  vaapiDriverForPci,
  parseEncoderList,
  parseDecoderList,
  pickEncoder,
  findFfmpeg,
} from '../../src/stream/ffmpeg.js';

const ENCODERS_OUTPUT = `Encoders:
 V..... = Video
 A..... = Audio
 S..... = Subtitle
 .F.... = Frame-level multithreading
 ..S... = Slice-level multithreading
 ...X.. = Codec is experimental
 ....B. = Supports draw_horiz_band
 .....D = Supports direct rendering method 1
 ------
 V....D libopenh264          OpenH264 H.264 / AVC / MPEG-4 AVC / MPEG-4 part 10 (codec h264)
 V....D h264_vaapi           H.264/AVC (VAAPI) (codec h264)
 A....D aac                  AAC (Advanced Audio Coding)
 V....D mpeg4                MPEG-4 part 2
 V....D libx264              libx264 H.264 / AVC / MPEG-4 AVC / MPEG-4 part 10
`;

test('encoder list parsing keeps only real encoder names', () => {
  const names = parseEncoderList(ENCODERS_OUTPUT);
  assert.ok(names.has('libopenh264'));
  assert.ok(names.has('h264_vaapi'));
  assert.ok(names.has('libx264'));
  assert.ok(names.has('aac'));
  assert.ok(!names.has('Video'));
  assert.ok(!names.has('------'));
  assert.deepEqual([...parseEncoderList('')], []);
});

test('decoder list parsing detects H.264 and ignores headings', () => {
  const decoders = parseDecoderList(`Decoders:\n V..... = Video\n A....D = Audio\n ------\n VFS..D h264 H.264 / AVC / MPEG-4 AVC\n V....D mjpeg Motion JPEG\n`);
  assert.deepEqual([...decoders], ['h264', 'mjpeg']);
  assert.deepEqual([...parseDecoderList('')], []);
});

test('runtime decoder probe reads only the packaged FFmpeg decoder list', async () => {
  const { probeDecoders } = await import('../../src/stream/ffmpeg.js');
  let invocation;
  const decoders = await probeDecoders('/usr/bin/ffmpeg', {
    runner: async (...args) => {
      invocation = args;
      return { stdout: ' VFS..D h264 H.264 / AVC\n' };
    },
  });
  assert.deepEqual(invocation[0], '/usr/bin/ffmpeg');
  assert.deepEqual(invocation[1], ['-hide_banner', '-decoders']);
  assert.equal(invocation[2].env.LD_LIBRARY_PATH, '/usr/lib64:/usr/lib');
  assert.ok(decoders.has('h264'));
});

test('runtime always selects the TMOS FFmpeg path and ignores user overrides', async () => {
  const calls = [];
  const commit = 'a'.repeat(40);
  const found = await findFfmpeg({
    env: { TMS_FFMPEG: '/tmp/unrelated-ffmpeg' },
    readManifest: () => `FFmpeg: FFmpeg/FFmpeg n8.1.3 (${commit})\n`,
    runner: async (file, args, options) => {
      calls.push({ file, args, options });
      if (file === '/usr/bin/ffmpeg') return { stdout: 'ffmpeg version 8.1.3 Copyright (TMOS)\n' };
      return { stdout: 'tmos-ffmpeg 8.1.3-2.fc44\n' };
    },
  });
  assert.equal(calls[0].file, '/usr/bin/ffmpeg');
  assert.deepEqual(calls[0].args, ['-version']);
  assert.equal(calls[0].options.env.LD_LIBRARY_PATH, '/usr/lib64:/usr/lib');
  assert.equal(calls[1].file, '/usr/bin/rpm');
  assert.deepEqual(calls[1].args, ['-qf', '--qf', '%{NAME} %{VERSION}-%{RELEASE}\n', '/usr/bin/ffmpeg']);
  assert.deepEqual(found, {
    path: '/usr/bin/ffmpeg', version: 'ffmpeg version 8.1.3 Copyright (TMOS)',
    buildTag: 'n8.1.3', buildCommit: commit, package: 'tmos-ffmpeg', packageRelease: '8.1.3-2.fc44',
  });
  assert.equal(await findFfmpeg({
    readManifest: () => `FFmpeg: FFmpeg/FFmpeg n8.1.3 (${commit})\n`,
    runner: async file => ({ stdout: file === '/usr/bin/ffmpeg' ? 'ffmpeg version 8.1.3\n' : 'ffmpeg-free 8.1.3-1.fc44\n' }),
  }), null, 'Fedora FFmpeg must be rejected even when its version matches');
});

test('hardware VA-API is required; software encoders are not fallbacks', () => {
  assert.deepEqual([...ENCODER_CANDIDATES], ['h264_vaapi']);
  assert.equal(pickEncoder(new Set(['h264_vaapi', 'libopenh264'])), 'h264_vaapi');
  assert.equal(pickEncoder(['libopenh264', 'mpeg4']), null);
  assert.equal(pickEncoder(['mpeg4', 'flv']), null);
  assert.equal(pickEncoder([]), null);
  assert.equal(pickEncoder(undefined), null);
});

test('supported render nodes are resolved from DRM sysfs instead of assuming renderD128', () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-drm-probe-'));
  try {
    const sysfs = path.join(root, 'sys');
    const devices = path.join(root, 'dev');
    fs.mkdirSync(path.join(sysfs, 'renderD129', 'device'), { recursive: true });
    fs.mkdirSync(path.join(sysfs, 'renderD130', 'device'), { recursive: true });
    fs.mkdirSync(path.join(sysfs, 'renderD131', 'device'), { recursive: true });
    fs.mkdirSync(path.join(sysfs, 'renderD132', 'device'), { recursive: true });
    fs.mkdirSync(devices, { recursive: true });
    fs.writeFileSync(path.join(sysfs, 'renderD129', 'device', 'vendor'), '0x8086\n');
    fs.writeFileSync(path.join(sysfs, 'renderD129', 'device', 'device'), '0x46d1\n');
    fs.writeFileSync(path.join(sysfs, 'renderD130', 'device', 'vendor'), '0x1002\n');
    fs.writeFileSync(path.join(sysfs, 'renderD130', 'device', 'device'), '0x73bf\n');
    fs.writeFileSync(path.join(sysfs, 'renderD131', 'device', 'vendor'), '0x1002\n');
    fs.writeFileSync(path.join(sysfs, 'renderD131', 'device', 'device'), '0x73bf\n');
    fs.writeFileSync(path.join(sysfs, 'renderD132', 'device', 'vendor'), '0x1002\n');
    fs.writeFileSync(path.join(sysfs, 'renderD132', 'device', 'device'), '0x73bf\n');
    fs.writeFileSync(path.join(devices, 'renderD129'), '');
    fs.writeFileSync(path.join(devices, 'renderD130'), '');
    fs.writeFileSync(path.join(devices, 'renderD132'), '');
    // renderD131 is an AMD card without a usable device node.
    assert.equal(findVaapiDevice({ drmSysfs: sysfs, deviceDir: devices }), path.join(devices, 'renderD129'));
    assert.deepEqual(listVaapiDevices({ drmSysfs: sysfs, deviceDir: devices }), [path.join(devices, 'renderD129'), path.join(devices, 'renderD130'), path.join(devices, 'renderD132')]);
    assert.equal(isVaapiDevice(path.join(devices, 'renderD130'), { drmSysfs: sysfs, deviceDir: devices }), true);
    assert.equal(isVaapiDevice(path.join(devices, 'renderD129'), { drmSysfs: sysfs, deviceDir: devices }), true);
    fs.rmSync(path.join(devices, 'renderD130'));
    assert.equal(findVaapiDevice({ drmSysfs: sysfs, deviceDir: devices }), path.join(devices, 'renderD129'));
    assert.deepEqual(listVaapiDevices({ drmSysfs: sysfs, deviceDir: devices }), [path.join(devices, 'renderD129'), path.join(devices, 'renderD132')]);
    fs.rmSync(path.join(devices, 'renderD132'));
    assert.equal(findVaapiDevice({ drmSysfs: sysfs, deviceDir: devices }), path.join(devices, 'renderD129'));
    assert.equal(isVaapiDevice(path.join(devices, 'renderD130'), { drmSysfs: sysfs, deviceDir: devices }), false);
  } finally { fs.rmSync(root, { recursive: true, force: true }); }
});

test('VA-API maps supported GPU vendors and legacy Intel IDs to their packaged driver', () => {
  assert.equal(vaapiDriverForPci('0x1002', '0x73bf'), 'radeonsi');
  assert.equal(vaapiDriverForPci('0x8086', '0x46d1'), 'iHD');
  assert.equal(vaapiDriverForPci('0x8086', '0x0152'), 'i965');
  assert.equal(vaapiDriverForPci('0x10de', '0x1234'), null);
});

test('VA-API uses constant-bitrate control', () => {
  assert.deepEqual(encoderArgs('h264_vaapi'), ['-rc_mode', 'CBR']);
});

test('command line: RGBA rawvideo + PCM in, FLV out to the RTMP URL', () => {
  const args = buildFfmpegArgs({
    ffmpegPath: 'ffmpeg',
    encoder: 'h264_vaapi',
    rtmpUrl: 'rtmp://example.com/live/KEY',
    width: 1920,
    height: 1080,
    fps: 30,
    bitrateKbps: 4500,
    audio: true,
    vaapiDevice: '/dev/dri/renderD129',
    vaapiDevice: '/dev/dri/renderD129',
  });

  assert.equal(args.at(-1), 'rtmp://example.com/live/KEY');
  assert.equal(args.at(-2), 'flv');
  assert.equal(args.at(-3), '-f');
  assert.equal(args.at(-4), 'no_duration_filesize');
  assert.equal(args.at(-5), '-flvflags');

  const joined = args.join(' ');
  assert.ok(joined.includes('-f rawvideo -pixel_format rgba -video_size 1920x1080 -framerate 30'));
  assert.ok(joined.includes('-f s16le -ar 48000 -ac 1'));
  assert.ok(joined.includes('-i pipe:0'));
  assert.ok(joined.includes('-i pipe:3'));
  assert.ok(joined.includes('-map 0:v:0'));
  assert.ok(joined.includes('-map 1:a:0'));
  assert.ok(joined.includes('-vaapi_device /dev/dri/renderD129'));
  assert.ok(joined.includes('-c:v h264_vaapi'));
  assert.ok(joined.includes('-c:a aac'));
  assert.ok(joined.includes('-b:v 4500k'));
  assert.ok(joined.includes('-maxrate 4500k'));
  assert.ok(joined.includes('-bufsize 9000k'));
  assert.ok(joined.includes('-g 60'));
  assert.ok(joined.includes('-vf scale=1920:1080,format=nv12,hwupload'));

  // The audio input must be absent when the microphone is off, and so must
  // the AAC track.
  const videoOnly = buildFfmpegArgs({
    encoder: 'h264_vaapi',
    rtmpUrl: 'rtmp://example.com/live/KEY',
    width: 1280,
    height: 720,
    fps: 30,
    bitrateKbps: 4500,
    vaapiDevice: '/dev/dri/renderD129',
    audio: false,
  });
  const videoOnlyText = videoOnly.join(' ');
  assert.ok(!videoOnlyText.includes('pipe:3'));
  assert.ok(!videoOnlyText.includes('-c:a aac'));
  assert.ok(!videoOnlyText.includes('-map 1:a:0'));
  assert.ok(videoOnlyText.includes('format=nv12,hwupload'));
  assert.ok(videoOnlyText.includes('-g 60'));
  assert.ok(videoOnly.includes('-i') && videoOnly.includes('pipe:0'));
  assert.equal(videoOnly.filter((arg) => arg === '-i').length, 1);

  const sixty = buildFfmpegArgs({ encoder: 'h264_vaapi', rtmpUrl: 'rtmp://example.com/live/KEY', width: 1920, height: 1080, fps: 60, bitrateKbps: 4500, audio: false, vaapiDevice: '/dev/dri/renderD129' });
  assert.ok(sixty.includes('-framerate') && sixty[sixty.indexOf('-framerate') + 1] === '60');
  assert.ok(sixty.includes('-r') && sixty[sixty.indexOf('-r') + 1] === '60');
  assert.ok(sixty.includes('-g') && sixty[sixty.indexOf('-g') + 1] === '120');
});

test('command line refuses nonsense input', () => {
  const base = { encoder: 'h264_vaapi', rtmpUrl: 'rtmp://h/a/k', width: 640, height: 360, fps: 30, bitrateKbps: 1000, vaapiDevice: '/dev/dri/renderD129' };
  assert.throws(() => buildFfmpegArgs({ ...base, rtmpUrl: '' }), TypeError);
  assert.throws(() => buildFfmpegArgs({ ...base, encoder: null }), TypeError);
  assert.throws(() => buildFfmpegArgs({ ...base, width: 0 }), TypeError);
  assert.throws(() => buildFfmpegArgs({ ...base, fps: 0 }), TypeError);
  assert.throws(() => buildFfmpegArgs({ ...base, fps: 45 }), TypeError);
  assert.throws(() => buildFfmpegArgs({ ...base, bitrateKbps: -5 }), TypeError);
});

test('native KMS publisher copies timestamped H.264 and keeps PCM audio on the existing side pipe', () => {
  const args = buildFfmpegPublisherArgs({ rtmpUrl: 'rtmp://example.com/live/key', audio: true });
  assert.ok(args.includes('-f') && args.includes('matroska') && args.includes('pipe:0'));
  assert.ok(args.includes('pipe:3'));
  assert.ok(args.includes('-c:v') && args[args.indexOf('-c:v') + 1] === 'copy');
  assert.ok(!args.includes('-vaapi_device'));
  assert.ok(args.includes('-c:a') && args[args.indexOf('-c:a') + 1] === 'aac');
  assert.equal(args.at(-1), 'rtmp://example.com/live/key');
  const videoOnly = buildFfmpegPublisherArgs({ rtmpUrl: 'rtmps://example.com/live/key', audio: false });
  assert.ok(!videoOnly.includes('pipe:3'));
  assert.ok(!videoOnly.includes('-c:a'));
  assert.throws(() => buildFfmpegPublisherArgs({ rtmpUrl: 'https://example.com/live/key' }), /only rtmp/);
});

test('VA-API hardware probe invokes a one-frame encoder check on the chosen render node', async () => {
  const { probeVaapiEncoder } = await import('../../src/stream/ffmpeg.js');
  let invocation;
  const ok = await probeVaapiEncoder('ffmpeg', {
    device: '/dev/dri/renderD129',
    runner: async (...args) => { invocation = args; return { stdout: '', stderr: '' }; },
  });
  assert.equal(ok, true);
  assert.equal(invocation[1][invocation[1].indexOf('-vaapi_device') + 1], '/dev/dri/renderD129');
  assert.ok(invocation[1].includes('h264_vaapi'));
  assert.ok(invocation[1].includes('format=nv12,hwupload'));
  assert.ok(invocation[1].includes('color=c=black:s=256x256:r=1'));
  assert.equal(await probeVaapiEncoder('ffmpeg', {
    device: '/dev/dri/renderD128',
    runner: async () => { throw new Error('must not probe an assumed render node'); },
  }), false);
});

test('legacy FFmpeg command builder requires an explicitly discovered DRM render node', () => {
  assert.throws(() => buildFfmpegArgs({
    encoder: 'h264_vaapi', rtmpUrl: 'rtmp://example.com/live/key',
    width: 1280, height: 720, fps: 30, bitrateKbps: 4500,
  }), /VA-API render device is required/);
  assert.throws(() => buildFfmpegArgs({
    encoder: 'h264_vaapi', rtmpUrl: 'rtmp://example.com/live/key',
    width: 1280, height: 720, fps: 30, bitrateKbps: 4500,
    vaapiDevice: '/dev/dri/card0',
  }), /supported DRM render node/);
});

test('native VA-API decoder probe checks the media engine and selected render node', async () => {
  const { probeVaapiDecoder } = await import('../../src/stream/ffmpeg.js');
  let invocation;
  const ok = await probeVaapiDecoder('/bundle/tools/tms-kms-media', {
    device: '/dev/dri/renderD129',
    runner: async (...args) => { invocation = args; return { stdout: 'TMS_FFMPEG_VAAPI_H264_DECODER=ready\n' }; },
  });
  assert.equal(ok, true);
  assert.equal(invocation[0], '/bundle/tools/tms-kms-media');
  assert.deepEqual(invocation[1], ['--probe-h264-vaapi', '/dev/dri/renderD129']);
  assert.equal(invocation[2].env.LD_LIBRARY_PATH, '/usr/lib64:/usr/lib');
  assert.equal(await probeVaapiDecoder('/bundle/tools/tms-kms-media', { device: 'relative-node', runner: async () => { throw Error('must not run'); } }), false);
});

test('processed audio gets only the output limiter, and video-only streams get no audio filters', () => {
  const base = {
    encoder: 'h264_vaapi',
    rtmpUrl: 'rtmp://example.com/live/KEY',
    width: 1280,
    height: 720,
    fps: 30,
    bitrateKbps: 4500,
    vaapiDevice: '/dev/dri/renderD129',
  };

  const denoised = buildFfmpegArgs({ ...base, audio: true, noiseSuppression: true }).join(' ');
  assert.ok(denoised.includes(`-af ${STREAM_AUDIO_FILTER}`));
  assert.ok(!denoised.includes('arnndn'));
  assert.ok(denoised.includes('-c:a aac'));

  const plain = buildFfmpegArgs({ ...base, audio: true, noiseSuppression: false }).join(' ');
  assert.ok(plain.includes(STREAM_AUDIO_FILTER));

  const defaulted = buildFfmpegArgs({ ...base, audio: true }).join(' ');
  assert.ok(defaulted.includes(STREAM_AUDIO_FILTER));

  const videoOnly = buildFfmpegArgs({ ...base, audio: false, noiseSuppression: true }).join(' ');
  assert.ok(!videoOnly.includes(STREAM_AUDIO_FILTER));
  assert.ok(!videoOnly.includes('-c:a'));
});
