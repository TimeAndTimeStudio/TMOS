import test from 'node:test';
import assert from 'node:assert/strict';
import { buildFfmpegPublisherArgs } from '../../src/stream/ffmpeg.js';

test('the publisher copies native KMS H.264 and keeps PipeWire PCM on its separate input', () => {
  const args = buildFfmpegPublisherArgs({
    rtmpUrl: 'rtmp://example.invalid/live/test',
    audio: true,
  });
  const joined = args.join(' ');

  assert.match(joined, /-f matroska -i pipe:0/);
  assert.match(joined, /-f s16le -ar 48000 -ac 1 .* -i pipe:3/);
  assert.match(joined, /-c:v copy/);
  assert.match(joined, /-c:a aac/);
  assert.match(joined, /-f flv rtmp:\/\/example\.invalid\/live\/test$/);
  assert.doesNotMatch(joined, /rawvideo|rgba|hwupload|vaapi_device/);
});

test('video-only publishing does not add an audio input or encoder', () => {
  const args = buildFfmpegPublisherArgs({
    rtmpUrl: 'rtmps://example.invalid/live/test',
    audio: false,
  });
  const joined = args.join(' ');

  assert.equal(args.filter((arg) => arg === '-i').length, 1);
  assert.match(joined, /-c:v copy/);
  assert.doesNotMatch(joined, /pipe:3|-c:a|aac/);
});
