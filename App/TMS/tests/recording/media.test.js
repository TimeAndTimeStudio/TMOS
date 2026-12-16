import test from 'node:test';
import assert from 'node:assert/strict';
import {
  RECORDING_FPS,
  RECORDING_HEIGHT,
  RECORDING_WIDTH,
  buildRecorderArgs,
  buildRemuxArgs,
  buildTranscodeArgs,
  validateRecordingProbe,
} from '../../src/recording/media.js';

function probe(overrides = {}) {
  const streams = [
    {
      codec_type: 'video',
      codec_name: 'h264',
      width: RECORDING_WIDTH,
      height: RECORDING_HEIGHT,
      avg_frame_rate: `${RECORDING_FPS}/1`,
      r_frame_rate: `${RECORDING_FPS}/1`,
      pix_fmt: 'yuv420p',
      ...overrides.video,
    },
  ];
  if (overrides.audio !== null) streams.push({ codec_type: 'audio', codec_name: 'aac', ...(overrides.audio ?? {}) });
  return {
    streams,
    format: { duration: '12.5', ...overrides.format },
  };
}

test('recorder copies the DRM/KMS H.264 stream and muxes AAC audio', () => {
  const args = buildRecorderArgs('/tmp/recording.mkv');
  assert.ok(args.includes('matroska'));
  assert.ok(args.includes('pipe:0'));
  assert.ok(args.includes('pipe:3'));
  assert.ok(args.includes('-c:v'));
  assert.ok(args.includes('copy'));
  assert.ok(args.includes('aac'));
  assert.ok(args.includes('-f'));
  assert.equal(args.at(-3), 'matroska');
  assert.equal(args.at(-1), '/tmp/recording.mkv');
});

test('recorder can omit the audio input without changing the video path', () => {
  const args = buildRecorderArgs('/tmp/recording.mkv', { audio: false });
  assert.ok(!args.includes('pipe:3'));
  assert.ok(!args.includes('aac'));
  assert.ok(args.includes('copy'));
});

test('remux copies all streams into a faststart MP4', () => {
  const args = buildRemuxArgs('/tmp/recording.mkv', '/tmp/recording.mp4');
  assert.ok(args.includes('-c'));
  assert.ok(args.includes('copy'));
  assert.ok(args.includes('+faststart'));
  assert.equal(args.at(-1), '/tmp/recording.mp4');
});

test('fallback transcode locks fps=60 and scales/pads to 1920x1080 with VA-API', () => {
  const args = buildTranscodeArgs('/tmp/recording.mkv', '/tmp/recording.mp4', '/dev/dri/renderD128');
  assert.ok(args.includes('-vaapi_device'));
  assert.ok(args.includes('h264_vaapi'));
  assert.ok(args.some((arg) => arg.includes('fps=60')));
  assert.ok(args.some((arg) => arg.includes('scale=1920:1080')));
  assert.ok(args.some((arg) => arg.includes('pad=1920:1080')));
  assert.ok(args.includes('-fps_mode'));
  assert.ok(args.includes('cfr'));
  assert.equal(args.at(-1), '/tmp/recording.mp4');
  assert.throws(() => buildTranscodeArgs('/tmp/a', '/tmp/b', 'renderD128'), /DRM render node/);
});

test('probe accepts only locked 1920x1080 H.264 60/1 with audio', () => {
  const info = validateRecordingProbe(probe());
  assert.equal(info.width, 1920);
  assert.equal(info.height, 1080);
  assert.equal(info.fps, 60);
  assert.equal(info.codec, 'h264');
  assert.equal(info.durationMs, 12500);
  assert.equal(info.audio, true);
});

test('probe rejects the wrong resolution, codec, frame rate, duration and missing audio', () => {
  assert.throws(() => validateRecordingProbe(probe({ video: { width: 1280, height: 720 } })), /1920×1080/);
  assert.throws(() => validateRecordingProbe(probe({ video: { codec_name: 'vp9' } })), /h264/);
  assert.throws(() => validateRecordingProbe(probe({ video: { avg_frame_rate: '30000/1001', r_frame_rate: '30000/1001' } })), /frame rate/);
  assert.throws(() => validateRecordingProbe(probe({ format: { duration: '0' } })), /empty/);
  assert.throws(() => validateRecordingProbe(probe({ audio: null })), /audio track/);
  assert.doesNotThrow(() => validateRecordingProbe(probe({ audio: null }), { audio: false }));
});

test('probe falls back to r_frame_rate when avg is unknown', () => {
  const info = validateRecordingProbe(probe({ video: { avg_frame_rate: '0/0' } }));
  assert.equal(info.fps, 60);
});
