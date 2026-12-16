// Owner: Time And Time Studio
// Date: 2026-10-11 20:30 +0700

import { spawn } from 'node:child_process';
import crypto from 'node:crypto';
import fsp from 'node:fs/promises';
import path from 'node:path';
import { ensureDirForFile } from '../core/filesystem.js';

// TMA Chromium ไม่มี opus/vp8/vp9 decoder — ต้องแปลงเป็น h264+aac (mp4) / mp3 ก่อนเสิร์ฟ
// ไฟล์ที่แปลงแล้วเก็บ cache ใน dataDir/cache/media/ keyed ด้วย path+mtime+size

const VIDEO_SAFE_EXT = new Set(['.mp4', '.m4v']);
const AUDIO_SAFE_EXT = new Set(['.mp3', '.wav', '.m4a', '.aac']);

let ffmpegAvailable = null;
let videoEncoder = null;

export const VIDEO_ENCODER = 'h264_vaapi';

export const DEFAULT_VAAPI_DEVICE = null;

// Select a supported AMD/Intel GPU by PCI vendor ID and return its DRM render node.
export async function findGpuRenderDevice({
  drmRoot = '/sys/class/drm',
  deviceRoot = '/dev/dri',
  readdir = fsp.readdir,
  readFile = fsp.readFile,
  access = fsp.access,
} = {}) {
  let entries;
  try {
    entries = await readdir(drmRoot);
  } catch {
    return null;
  }

  for (const name of entries.filter((entry) => /^renderD\d+$/.test(entry)).sort()) {
    try {
      const vendor = (await readFile(path.join(drmRoot, name, 'device', 'vendor'), 'utf8'))
        .trim()
        .toLowerCase();
      if (vendor !== '0x1002' && vendor !== '0x8086') continue;
      const device = path.join(deviceRoot, name);
      await access(device);
      return device;
    } catch {
      // Missing sysfs or an inaccessible DRM node is not a usable GPU device.
    }
  }
  return null;
}

export function selectVideoEncoder({ device = null, available = new Set(), vaapiReady = false } = {}) {
  const encoders = available instanceof Set ? available : new Set(available);
  if (device && encoders.has(VIDEO_ENCODER) && vaapiReady) {
    return { name: VIDEO_ENCODER, device };
  }
  return null;
}

export function buildVideoTranscodeArgs({ encoder, input, output }) {
  if (!encoder?.name) throw new TypeError('A video encoder is required');
  const args = ['-y'];
  if (encoder.name !== VIDEO_ENCODER) {
    throw new TypeError(`Unsupported TMF video encoder: ${encoder.name}`);
  }
  if (!encoder.device) throw new TypeError('VA-API requires a supported GPU render device');
  args.push('-vaapi_device', encoder.device);
  args.push('-i', input);
  // Upload NV12 frames to the selected VA-API device before H.264 encoding.
  args.push(
    '-vf', 'format=nv12,hwupload',
    '-c:v', VIDEO_ENCODER,
    '-rc_mode', 'CQP',
    '-qp', '23',
  );
  args.push('-c:a', 'aac', '-b:a', '128k', '-movflags', '+faststart', output);
  return args;
}

async function checkFfmpeg() {
  if (ffmpegAvailable !== null) return ffmpegAvailable;
  ffmpegAvailable = await new Promise((resolve) => {
    const proc = spawn('ffmpeg', ['-version'], { stdio: 'ignore' });
    proc.on('error', () => resolve(false));
    proc.on('exit', (code) => resolve(code === 0));
  });
  return ffmpegAvailable;
}

function listVideoEncoders() {
  return new Promise((resolve) => {
    const proc = spawn('ffmpeg', ['-hide_banner', '-encoders'], { stdio: ['ignore', 'pipe', 'ignore'] });
    let out = '';
    proc.stdout.on('data', (chunk) => { out += chunk; });
    proc.on('error', () => resolve(new Set()));
    proc.on('exit', (code) => {
      if (code !== 0) return resolve(new Set());
      resolve(new Set([VIDEO_ENCODER].filter((encoder) => out.includes(encoder))));
    });
  });
}

export async function probeVaapi(device, { runner = runFfmpeg, logger = null } = {}) {
  try {
    await runner([
      '-hide_banner', '-loglevel', 'error', '-vaapi_device', device,
      '-f', 'lavfi', '-i', 'color=c=black:s=256x256:r=1',
      '-vf', 'format=nv12,hwupload', '-frames:v', '1',
      '-c:v', 'h264_vaapi', '-f', 'null', '-',
    ], 15000);
    return true;
  } catch (error) {
    logger?.error('VA-API encoder probe failed', {
      device,
      exitCode: error?.code ?? null,
      stderr: String(error?.stderr || error?.message || '').slice(-4000),
    });
    return false;
  }
}

// TMOS uses hardware VA-API only; it never falls back to a software encoder.
async function detectVideoEncoder(logger = null) {
  if (videoEncoder !== null) return videoEncoder;
  const device = process.env.TMOS_VAAPI_DEVICE || await findGpuRenderDevice();
  const available = await listVideoEncoders();
  const vaapiReady = Boolean(device && available.has('h264_vaapi') && await probeVaapi(device, { logger }));
  videoEncoder = selectVideoEncoder({ device, available, vaapiReady });
  return videoEncoder;
}

function runFfmpeg(args, timeoutMs = 120000) {
  return new Promise((resolve, reject) => {
    const proc = spawn('ffmpeg', args, { stdio: ['ignore', 'ignore', 'pipe'] });
    let stderr = '';
    const timer = setTimeout(() => {
      proc.kill('SIGKILL');
      reject(new Error('ffmpeg timed out'));
    }, timeoutMs);
    proc.stderr.on('data', (chunk) => { stderr += chunk; });
    proc.on('error', (err) => {
      clearTimeout(timer);
      reject(err);
    });
    proc.on('exit', (code) => {
      clearTimeout(timer);
      if (code === 0) resolve();
      else reject(new Error(`ffmpeg exited ${code}: ${stderr.slice(-500)}`));
    });
  });
}

function cacheKey(filePath, stat) {
  return crypto
    .createHash('sha1')
    .update(`${filePath}:${stat.size}:${stat.mtimeMs}`)
    .digest('hex')
    .slice(0, 16);
}

// คืน { path, converted } — path ที่ปลอดภัยจะเสิร์ฟตรง, ไม่ปลอดภัยคือไฟล์ที่แปลงแล้วใน cache
export async function getPlayableSource(filePath, kind, cacheDir, logger = null) {
  const resolved = path.resolve(filePath);
  const ext = path.extname(resolved).toLowerCase();

  const safe = kind === 'video' ? VIDEO_SAFE_EXT.has(ext) : AUDIO_SAFE_EXT.has(ext);
  if (safe) return { path: resolved, converted: false };

  if (!(await checkFfmpeg())) {
    // ไม่มี ffmpeg — เสิร์ฟของเดิม อาจจะเล่นไม่ได้ใน TMA แต่ไม่บล็อก
    return { path: resolved, converted: false };
  }

  let stat;
  try {
    stat = await fsp.stat(resolved);
  } catch {
    return { path: resolved, converted: false };
  }

  const key = cacheKey(resolved, stat);
  const outExt = kind === 'video' ? '.mp4' : '.mp3';
  const outFile = path.join(cacheDir, 'media', `${key}${outExt}`);

  // cache ยังอยู่และใหม่พอ = ใช้เลย
  const cached = await fsp.stat(outFile).catch(() => null);
  if (cached && cached.size > 0) return { path: outFile, converted: true };

  await ensureDirForFile(outFile);

  const args = ['-y', '-i', resolved];
  if (kind === 'video') {
  const encoder = await detectVideoEncoder(logger);
    if (!encoder) return { path: resolved, converted: false };
    args.splice(0, args.length, ...buildVideoTranscodeArgs({ encoder, input: resolved, output: outFile }));
  } else {
    args.push('-c:a', 'libmp3lame', '-b:a', '192k', outFile);
  }

  try {
    await runFfmpeg(args);
    return { path: outFile, converted: true };
  } catch {
    // แปลงไม่ได้ — fallback เสิร์ฟของเดิม
    await fsp.rm(outFile, { force: true }).catch(() => {});
    return { path: resolved, converted: false };
  }
}

// ล้าง cache เก่า (ไฟล์ media ที่ไม่ได้อ้างอิงแล้ว) — เรียกตอน start แบบ fire-and-forget
export async function pruneMediaCache(cacheDir, maxAgeMs = 7 * 24 * 60 * 60 * 1000) {
  const mediaDir = path.join(cacheDir, 'media');
  const entries = await fsp.readdir(mediaDir).catch(() => []);
  const now = Date.now();
  for (const name of entries) {
    const file = path.join(mediaDir, name);
    const stat = await fsp.stat(file).catch(() => null);
    if (stat && now - stat.mtimeMs > maxAgeMs) {
      await fsp.rm(file, { force: true }).catch(() => {});
    }
  }
}
