// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import fs from 'node:fs';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';

const execFileAsync = promisify(execFile);

// TMS uses the selected GPU's VA-API H.264 hardware encoder for RTMP/FLV output.
export const ENCODER_CANDIDATES = Object.freeze(['h264_vaapi']);
// TMOS installs the single supported FFmpeg build here. Do not search PATH or
// accept an environment override: those can silently select a different ABI.
export const REQUIRED_FFMPEG = '/usr/bin/ffmpeg';
export const TMOS_FFMPEG_MANIFEST = '/usr/share/tmos/media-stack-versions.txt';
export const STREAM_FPS = 30;
export const SUPPORTED_STREAM_FPS = Object.freeze([30, 60]);
export const STREAM_VIDEO_BITRATE_KBPS = 4500;

export function tmosFfmpegEnv(env = process.env, device = null) {
  const clean = { ...env, LD_LIBRARY_PATH: '/usr/lib64:/usr/lib' };
  if (device) {
    const driver = vaapiDriverForDevice(device);
    if (driver) clean.LIBVA_DRIVER_NAME = driver;
  }
  delete clean.LD_PRELOAD;
  delete clean.LD_AUDIT;
  delete clean.LD_ORIGIN_PATH;
  return clean;
}

export function findVaapiDevice({ drmSysfs = '/sys/class/drm', deviceDir = '/dev/dri' } = {}) {
  return listVaapiDevices({ drmSysfs, deviceDir })[0] ?? null;
}

// Intel HD Graphics 2500/4000-era PCI IDs require the legacy i965 driver;
// newer Intel devices use iHD. AMD uses radeonsi. Unsupported vendors are
// deliberately excluded instead of silently selecting a software codec.
export function vaapiDriverForPci(vendor, deviceId) {
  const normalizedVendor = String(vendor ?? '').trim().toLowerCase();
  const normalizedDevice = String(deviceId ?? '').trim().toLowerCase();
  if (normalizedVendor === '0x1002') return 'radeonsi';
  if (normalizedVendor === '0x8086') {
    return new Set(['0x0152', '0x0156', '0x015a', '0x015e']).has(normalizedDevice) ? 'i965' : 'iHD';
  }
  return null;
}

export function listVaapiDevices({ drmSysfs = '/sys/class/drm', deviceDir = '/dev/dri' } = {}) {
  let entries;
  try { entries = fs.readdirSync(drmSysfs); } catch { return []; }
  const devices = [];
  for (const entry of entries.filter((name) => /^renderD\d+$/.test(name)).sort()) {
    try {
      const vendor = fs.readFileSync(`${drmSysfs}/${entry}/device/vendor`, 'utf8').trim().toLowerCase();
      const deviceId = fs.readFileSync(`${drmSysfs}/${entry}/device/device`, 'utf8').trim().toLowerCase();
      const device = `${deviceDir}/${entry}`;
      fs.accessSync(device, fs.constants.R_OK | fs.constants.W_OK);
      if (vaapiDriverForPci(vendor, deviceId)) devices.push(device);
    } catch { /* skip unavailable, inaccessible, or unsupported render nodes */ }
  }
  return devices;
}

export function isVaapiDevice(device, { drmSysfs = '/sys/class/drm', deviceDir = '/dev/dri' } = {}) {
  if (typeof device !== 'string' || !/^renderD\d+$/.test(path.basename(device)) ||
      path.resolve(deviceDir, path.basename(device)) !== path.resolve(device)) return false;
  try {
    fs.accessSync(device, fs.constants.R_OK | fs.constants.W_OK);
    const pciPath = path.join(drmSysfs, path.basename(device), 'device');
    return Boolean(vaapiDriverForPci(
      fs.readFileSync(path.join(pciPath, 'vendor'), 'utf8'),
      fs.readFileSync(path.join(pciPath, 'device'), 'utf8'),
    ));
  } catch {
    return false;
  }
}

export function vaapiDriverForDevice(device, { drmSysfs = '/sys/class/drm', deviceDir = '/dev/dri' } = {}) {
  if (typeof device !== 'string' || !/^renderD\d+$/.test(path.basename(device)) ||
      path.resolve(deviceDir, path.basename(device)) !== path.resolve(device)) return null;
  try {
    const pciPath = path.join(drmSysfs, path.basename(device), 'device');
    return vaapiDriverForPci(
      fs.readFileSync(path.join(pciPath, 'vendor'), 'utf8'),
      fs.readFileSync(path.join(pciPath, 'device'), 'utf8'),
    );
  } catch { return null; }
}

function firstLine(text) {
  const line = String(text ?? '').split('\n', 1)[0].trim();
  return line === '' ? null : line;
}

// Locate only the FFmpeg binary packaged by TMOS and report its banner.
export async function findFfmpeg({ runner = execFileAsync, readManifest = fs.readFileSync,
  manifestPath = TMOS_FFMPEG_MANIFEST } = {}) {
  const target = REQUIRED_FFMPEG;
  try {
    const manifest = readManifest(manifestPath, 'utf8');
    const expected = String(manifest).match(/^FFmpeg: FFmpeg\/FFmpeg n?([0-9]+(?:\.[0-9]+){1,2}) \(([0-9a-f]{40})\)$/m);
    if (!expected) return null;
    const { stdout } = await runner(target, ['-version'], {
      timeout: 5000,
      maxBuffer: 1024 * 1024,
      windowsHide: true,
      env: tmosFfmpegEnv(),
    });
    const actual = String(stdout).match(/^ffmpeg version n?([0-9]+(?:\.[0-9]+){1,2})\b/m);
    if (!actual || actual[1] !== expected[1]) return null;
    const owner = await runner('/usr/bin/rpm', ['-qf', '--qf', '%{NAME} %{VERSION}-%{RELEASE}\n', target], {
      timeout: 5000, maxBuffer: 64 * 1024, windowsHide: true,
    });
    const packageIdentity = String(owner.stdout).trim().split(/\s+/);
    if (packageIdentity[0] !== 'tmos-ffmpeg' || !packageIdentity[1]?.startsWith(`${expected[1]}-`)) return null;
    return {
      path: target,
      version: firstLine(stdout) ?? 'ffmpeg',
      buildTag: `n${expected[1]}`,
      buildCommit: expected[2],
      package: packageIdentity[0],
      packageRelease: packageIdentity[1],
    };
  } catch {
    return null;
  }
}

// `ffmpeg -encoders` lists one encoder per line as: " V....D name  description".
export function parseEncoderList(stdout) {
  const names = new Set();
  for (const line of String(stdout ?? '').split('\n')) {
    const match = line.match(/^\s*([VAS][^\s]{5})\s+([A-Za-z0-9_:-]+)\s+/);
    if (match) names.add(match[2]);
  }
  return names;
}

// `ffmpeg -decoders` uses the same six capability columns as `-encoders`.
export function parseDecoderList(stdout) {
  const names = new Set();
  for (const line of String(stdout ?? '').split('\n')) {
    const match = line.match(/^\s*([VAS][^\s]{5})\s+([A-Za-z0-9_:-]+)\s+/);
    if (match) names.add(match[2]);
  }
  return names;
}

export async function probeEncoders(ffmpegPath, { runner = execFileAsync } = {}) {
  try {
    const { stdout } = await runner(ffmpegPath, ['-hide_banner', '-encoders'], {
      timeout: 8000,
      maxBuffer: 4 * 1024 * 1024,
      windowsHide: true,
      env: tmosFfmpegEnv(),
    });
    return parseEncoderList(stdout);
  } catch {
    return new Set();
  }
}

export async function probeDecoders(ffmpegPath, { runner = execFileAsync } = {}) {
  try {
    const { stdout } = await runner(ffmpegPath, ['-hide_banner', '-decoders'], {
      timeout: 8000,
      maxBuffer: 4 * 1024 * 1024,
      windowsHide: true,
      env: tmosFfmpegEnv(),
    });
    return parseDecoderList(stdout);
  } catch {
    return new Set();
  }
}

export async function probeVaapiEncoder(ffmpegPath, {
  device,
  runner = execFileAsync,
  onError = null,
} = {}) {
  if (typeof device !== 'string' || !/^\/dev\/dri\/renderD\d+$/.test(device)) return false;
  try {
    await runner(ffmpegPath, [
      '-hide_banner', '-loglevel', 'error', '-vaapi_device', device,
      '-f', 'lavfi', '-i', 'color=c=black:s=256x256:r=1',
      '-vf', 'format=nv12,hwupload', '-frames:v', '1',
      '-c:v', 'h264_vaapi', '-f', 'null', '-',
    ], { timeout: 15000, maxBuffer: 1024 * 1024, windowsHide: true, env: tmosFfmpegEnv(process.env, device) });
    return true;
  } catch (error) {
    onError?.(error);
    return false;
  }
}

export async function probeVaapiDecoder(mediaEnginePath, {
  device,
  runner = execFileAsync,
} = {}) {
  if (typeof device !== 'string' || !device.startsWith('/')) return false;
  try {
    const { stdout } = await runner(mediaEnginePath, ['--probe-h264-vaapi', device], {
      timeout: 10000,
      maxBuffer: 1024 * 1024,
      windowsHide: true,
      env: tmosFfmpegEnv(process.env, device),
    });
    return String(stdout).trim() === 'TMS_FFMPEG_VAAPI_H264_DECODER=ready';
  } catch {
    return false;
  }
}

export function pickEncoder(available) {
  const set = available instanceof Set ? available : new Set(available ?? []);
  for (const candidate of ENCODER_CANDIDATES) {
    if (set.has(candidate)) return candidate;
  }
  return null;
}

export function encoderArgs(encoder) {
  if (encoder !== 'h264_vaapi') throw new TypeError('TMS is locked to the h264_vaapi hardware encoder');
  return ['-rc_mode', 'CBR'];
}

// Capture sends processed PCM; only a final safety limiter belongs here.
export const STREAM_AUDIO_FILTER = 'alimiter=limit=0.95:level=false:latency=true';

// One session, one command line: RGBA rawvideo frames in on stdin, 48 kHz mono
// s16le on fd 3, H.264 + AAC out to the RTMP URL with `-f flv`.
export function buildFfmpegArgs({
  ffmpegPath = REQUIRED_FFMPEG,
  encoder,
  rtmpUrl,
  width,
  height,
  fps,
  bitrateKbps,
  audio = true,
  vaapiDevice,
}) {
  if (typeof rtmpUrl !== 'string' || rtmpUrl === '') {
    throw new TypeError('buildFfmpegArgs: rtmpUrl is required');
  }
  if (encoder !== 'h264_vaapi') throw new TypeError('buildFfmpegArgs: TMS requires h264_vaapi hardware encoding');
  if (typeof vaapiDevice !== 'string' || vaapiDevice.trim() === '') {
    throw new TypeError('buildFfmpegArgs: a VA-API render device is required');
  }
  if (!/^\/dev\/dri\/renderD\d+$/.test(vaapiDevice)) {
    throw new TypeError('buildFfmpegArgs: VA-API device must be a supported DRM render node');
  }
  if (!Number.isInteger(width) || !Number.isInteger(height) || width <= 0 || height <= 0) {
    throw new TypeError('buildFfmpegArgs: width/height must be positive integers');
  }
  if (!SUPPORTED_STREAM_FPS.includes(fps)) throw new TypeError(`buildFfmpegArgs: FPS must be one of ${SUPPORTED_STREAM_FPS.join(', ')}`);
  if (!Number.isInteger(bitrateKbps) || bitrateKbps <= 0) {
    throw new TypeError('buildFfmpegArgs: bitrateKbps must be a positive integer');
  }
  if (bitrateKbps !== STREAM_VIDEO_BITRATE_KBPS) throw new TypeError(`TMS video bitrate is locked to ${STREAM_VIDEO_BITRATE_KBPS} kbps`);

  const gop = Math.max(fps * 2, fps);
  const args = [
    '-hide_banner',
    '-loglevel', 'warning',
    '-nostdin',
    '-nostats',
    '-vaapi_device', vaapiDevice,
    // video: uncompressed RGBA frames composed by the Node live worker
    '-f', 'rawvideo',
    '-pixel_format', 'rgba',
    '-video_size', `${width}x${height}`,
    '-framerate', String(fps),
    '-thread_queue_size', '512',
    '-i', 'pipe:0',
  ];

  if (audio) {
    args.push(
      '-f', 's16le',
      '-ar', '48000',
      '-ac', '1',
      '-thread_queue_size', '512',
      '-i', 'pipe:3',
    );
  }

  args.push('-map', '0:v:0');
  if (audio) args.push('-map', '1:a:0');

  args.push(
    '-c:v', encoder,
    ...encoderArgs(encoder),
    '-r', String(fps),
    '-b:v', `${bitrateKbps}k`,
    '-maxrate', `${bitrateKbps}k`,
    '-bufsize', `${bitrateKbps * 2}k`,
    // Packet telemetry is written to the existing stderr pipe, not to disk.
    // Count compressed video only, excluding raw input, audio and FLV overhead.
    '-stats_enc_post:v', 'pipe:2',
    '-stats_enc_post_fmt:v', 'TMS_VIDEO_BYTES={size}',
    '-g', String(gop),
    '-bf', '0',
    // Convert the CPU-composed RGBA frame, upload NV12 to VA-API, then encode on the GPU.
    '-vf', `scale=${width}:${height},format=nv12,hwupload`,
  );

  if (audio) {
    // The Node audio mixer already applied noise reduction and speech gating.
    args.push('-af', STREAM_AUDIO_FILTER);
    args.push('-c:a', 'aac', '-b:a', '128k', '-ar', '48000', '-ac', '1');
  }

  args.push('-flvflags', 'no_duration_filesize', '-f', 'flv', rtmpUrl);
  return args;
}

// Publisher path for video already encoded by the native KMS/VA-API engine.
// The Matroska input preserves the engine's monotonic PTS; FFmpeg only copies
// H.264 and encodes the existing PipeWire/DSP PCM input as AAC.
export function buildFfmpegPublisherArgs({ rtmpUrl, audio = true } = {}) {
  if (typeof rtmpUrl !== 'string' || rtmpUrl === '') {
    throw new TypeError('buildFfmpegPublisherArgs: rtmpUrl is required');
  }
  let url;
  try { url = new URL(rtmpUrl); } catch (cause) {
    throw new TypeError('buildFfmpegPublisherArgs: RTMP URL is invalid', { cause });
  }
  if (!['rtmp:', 'rtmps:'].includes(url.protocol)) {
    throw new TypeError('buildFfmpegPublisherArgs: only rtmp:// and rtmps:// are supported');
  }
  const args = [
    '-hide_banner', '-loglevel', 'warning', '-nostdin', '-nostats',
    '-thread_queue_size', '32', '-f', 'matroska', '-i', 'pipe:0',
  ];
  if (audio) args.push('-f', 's16le', '-ar', '48000', '-ac', '1', '-thread_queue_size', '512', '-i', 'pipe:3');
  args.push('-map', '0:v:0');
  if (audio) args.push('-map', '1:a:0');
  args.push('-c:v', 'copy');
  if (audio) args.push('-af', STREAM_AUDIO_FILTER, '-c:a', 'aac', '-b:a', '128k', '-ar', '48000', '-ac', '1');
  args.push('-flvflags', 'no_duration_filesize', '-f', 'flv', rtmpUrl);
  return args;
}
