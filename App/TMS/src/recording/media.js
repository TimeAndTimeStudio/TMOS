// Owner: Time And Time Studio
// Date: 2026-11-18
//
// Local screen recording helpers. The DRM/KMS media engine already emits
// H.264 Matroska, so recording copies the video bitstream and only remuxes it
// into an MP4 container. Audio comes from the existing native audio capture
// (system output + optional microphone) on fd 3, exactly like the RTMP path.

import { StreamError } from '../core/errors.js';
import { tmosFfmpegEnv } from '../stream/ffmpeg.js';

export const RECORDING_WIDTH = 1920;
export const RECORDING_HEIGHT = 1080;
export const RECORDING_FPS = 60;
export const RECORDING_AUDIO_BITRATE = '128k';

function audioInputArgs(enabled) {
  return enabled
    ? ['-f', 's16le', '-ar', '48000', '-ac', '1', '-thread_queue_size', '512', '-i', 'pipe:3']
    : [];
}

export function buildRecorderArgs(output, { audio = true } = {}) {
  if (typeof output !== 'string' || output === '') {
    throw new TypeError('buildRecorderArgs: output path is required');
  }
  const args = [
    '-hide_banner', '-loglevel', 'warning', '-nostdin', '-nostats',
    '-thread_queue_size', '32', '-f', 'matroska', '-i', 'pipe:0',
    ...audioInputArgs(audio),
    '-map', '0:v:0',
  ];
  if (audio) args.push('-map', '1:a:0');
  args.push('-c:v', 'copy');
  if (audio) {
    args.push('-c:a', 'aac', '-b:a', RECORDING_AUDIO_BITRATE, '-ar', '48000', '-ac', '1');
  }
  args.push('-f', 'matroska', '-y', output);
  return args;
}

export function buildRemuxArgs(input, output) {
  if (typeof input !== 'string' || input === '' || typeof output !== 'string' || output === '') {
    throw new TypeError('buildRemuxArgs: input and output paths are required');
  }
  return [
    '-hide_banner', '-loglevel', 'warning', '-nostdin', '-nostats',
    '-i', input,
    '-map', '0', '-c', 'copy',
    '-movflags', '+faststart',
    '-f', 'mp4', '-y', output,
  ];
}

export function buildTranscodeArgs(input, output, device) {
  if (typeof input !== 'string' || input === '' || typeof output !== 'string' || output === '') {
    throw new TypeError('buildTranscodeArgs: input and output paths are required');
  }
  if (typeof device !== 'string' || !device.startsWith('/dev/dri/')) {
    throw new TypeError('buildTranscodeArgs: a DRM render node is required');
  }
  return [
    '-hide_banner', '-loglevel', 'warning', '-nostdin', '-nostats',
    '-vaapi_device', device,
    '-i', input,
    '-map', '0:v:0', '-map', '0:a?',
    '-vf', 'fps=60,scale=1920:1080:force_original_aspect_ratio=decrease,'
      + 'pad=1920:1080:(ow-iw)/2:(oh-ih)/2,setsar=1,format=nv12,hwupload',
    '-c:v', 'h264_vaapi', '-rc_mode', 'CQP', '-qp', '22',
    '-r', '60', '-fps_mode', 'cfr',
    '-c:a', 'aac', '-b:a', RECORDING_AUDIO_BITRATE,
    '-movflags', '+faststart', '-f', 'mp4', '-y', output,
  ];
}

function rate(value) {
  const [num, den] = String(value ?? '').split('/').map(Number);
  return Number.isFinite(num) && Number.isFinite(den) && den > 0 ? num / den : 0;
}

export function validateRecordingProbe(data, { audio = true } = {}) {
  const streams = Array.isArray(data?.streams) ? data.streams : [];
  const video = streams.find((stream) => stream?.codec_type === 'video' && !stream?.disposition?.attached_pic);
  if (!video) {
    throw new StreamError('The recording has no video stream', {
      code: 'RECORDING_INVALID', status: 422,
    });
  }
  const fps = rate(video.avg_frame_rate) || rate(video.r_frame_rate);
  const duration = Number(data?.format?.duration) || Number(video.duration) || 0;
  if (video.codec_name !== 'h264') {
    throw new StreamError(`The recording codec is ${video.codec_name || 'unknown'}, not h264`, {
      code: 'RECORDING_INVALID', status: 422,
    });
  }
  if (Number(video.width) !== RECORDING_WIDTH || Number(video.height) !== RECORDING_HEIGHT) {
    throw new StreamError(
      `The recording is ${video.width || 0}×${video.height || 0}, not ${RECORDING_WIDTH}×${RECORDING_HEIGHT}`,
      { code: 'RECORDING_INVALID', status: 422 },
    );
  }
  if (Math.abs(fps - RECORDING_FPS) > 1e-6) {
    throw new StreamError(`The recording frame rate is ${fps || 0}, not ${RECORDING_FPS}`, {
      code: 'RECORDING_INVALID', status: 422,
    });
  }
  if (!(duration > 0.2)) {
    throw new StreamError('The recording is empty or too short', {
      code: 'RECORDING_INVALID', status: 422,
    });
  }
  if (audio && !streams.some((stream) => stream?.codec_type === 'audio')) {
    throw new StreamError('The recording has no audio track', {
      code: 'RECORDING_INVALID', status: 422,
    });
  }
  return {
    width: Number(video.width),
    height: Number(video.height),
    fps,
    codec: video.codec_name,
    pixelFormat: video.pix_fmt ?? null,
    durationMs: Math.round(duration * 1000),
    audio: streams.some((stream) => stream?.codec_type === 'audio'),
  };
}

export async function remuxRecording(ffmpegPath, input, output, execFileFn) {
  await execFileFn(ffmpegPath, buildRemuxArgs(input, output), {
    timeout: 120_000,
    maxBuffer: 4 * 1024 * 1024,
    env: tmosFfmpegEnv(),
    windowsHide: true,
  });
}

export async function transcodeRecording(ffmpegPath, input, output, device, execFileFn) {
  await execFileFn(ffmpegPath, buildTranscodeArgs(input, output, device), {
    timeout: 30 * 60 * 1000,
    maxBuffer: 8 * 1024 * 1024,
    env: tmosFfmpegEnv(),
    windowsHide: true,
  });
}

export async function probeRecording(ffprobePath, file, execFileFn, { audio = true } = {}) {
  let stdout;
  try {
    ({ stdout } = await execFileFn(ffprobePath, [
      '-v', 'error', '-show_streams', '-show_format', '-of', 'json', file,
    ], { timeout: 15_000, maxBuffer: 4 * 1024 * 1024, windowsHide: true }));
  } catch (cause) {
    throw new StreamError(`Could not inspect the recording: ${cause.message}`, {
      code: 'RECORDING_INVALID', status: 422, cause,
    });
  }
  let data;
  try {
    data = JSON.parse(stdout);
  } catch (cause) {
    throw new StreamError('Could not inspect the recording metadata', {
      code: 'RECORDING_INVALID', status: 422, cause,
    });
  }
  return validateRecordingProbe(data, { audio });
}
