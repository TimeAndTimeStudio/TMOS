// Owner: Time And Time Studio
// Date: 2026-10-11 21:00 +0700

import { spawn } from 'node:child_process';
import path from 'node:path';
import crypto from 'node:crypto';
import fsp from 'node:fs/promises';

// TMA Chromium ปิด media pipeline ทั้งหมด — <video>/<audio> ใช้ไม่ได้
// แก้โดยให้ ffmpeg decode ฝั่ง server แล้ว stream ให้ client เล่นเอง:
//   video → raw RGB24 frames → canvas.putImageData
//   audio → raw PCM s16le → Web Audio API (AudioBuffer)

const DEFAULT_W = 640;
const DEFAULT_FPS = 24;
const MAX_IMAGE_THUMBNAIL_PIXELS = 1_000_000;
const RAW_IMAGE_EXT = new Set(['.nef']);
const imageThumbnailJobs = new Map();
const rawImageJobs = new Map();

export function isRawImage(filePath) {
  return RAW_IMAGE_EXT.has(path.extname(String(filePath || '')).toLowerCase());
}

async function readExact(handle, offset, length) {
  const buf = Buffer.allocUnsafe(length);
  let readTotal = 0;
  while (readTotal < length) {
    const { bytesRead } = await handle.read(buf, readTotal, length - readTotal, offset + readTotal);
    if (bytesRead <= 0) break;
    readTotal += bytesRead;
  }
  return readTotal === length ? buf : buf.subarray(0, readTotal);
}

// Parse TIFF/EXIF IFD + SubIFDs in a Nikon .nef file and extract the largest
// embedded JPEG preview without loading the entire RAW file into memory.
async function extractNefEmbeddedJpeg(filePath, outFile) {
  const handle = await fsp.open(filePath, 'r');
  try {
    const stat = await handle.stat();
    const fileSize = stat.size;
    if (fileSize < 16) throw new Error('NEF file is too small');

    const header = await readExact(handle, 0, 8);
    if (header.length < 8) throw new Error('Invalid TIFF header');
    const byteOrder = header.toString('ascii', 0, 2);
    if (byteOrder !== 'II' && byteOrder !== 'MM') throw new Error('Not a TIFF-based NEF file');
    const le = byteOrder === 'II';
    const u16 = (buf, off) => (le ? buf.readUInt16LE(off) : buf.readUInt16BE(off));
    const u32 = (buf, off) => (le ? buf.readUInt32LE(off) : buf.readUInt32BE(off));

    if (u16(header, 2) !== 42) throw new Error('Invalid TIFF magic');

    const visited = new Set();
    const queue = [u32(header, 4)];
    let best = null;

    while (queue.length > 0 && visited.size < 64) {
      const ifdOffset = queue.shift();
      if (!ifdOffset || ifdOffset + 2 > fileSize || visited.has(ifdOffset)) continue;
      visited.add(ifdOffset);

      const countBuf = await readExact(handle, ifdOffset, 2);
      if (countBuf.length < 2) continue;
      const count = u16(countBuf, 0);
      if (count === 0 || count > 2048) continue;

      const tableLen = count * 12 + 4;
      const table = await readExact(handle, ifdOffset + 2, Math.min(tableLen, fileSize - (ifdOffset + 2)));
      if (table.length < count * 12) continue;

      let jpegOffset = 0;
      let jpegLength = 0;

      for (let i = 0; i < count; i += 1) {
        const base = i * 12;
        const tag = u16(table, base);
        const type = u16(table, base + 2);
        const valCount = u32(table, base + 4);
        const valRaw = u32(table, base + 8);

        if (tag === 0x0201) {
          jpegOffset = valRaw;
        } else if (tag === 0x0202) {
          jpegLength = valRaw;
        } else if (tag === 0x014a && valCount > 0 && valCount <= 32) {
          // SubIFDs: either inline single u32 or pointer to array of u32 offsets
          if (valCount === 1) {
            queue.push(valRaw);
          } else if ((type === 4 || type === 13) && valRaw + valCount * 4 <= fileSize) {
            const subBuf = await readExact(handle, valRaw, valCount * 4);
            for (let s = 0; s < valCount && (s + 1) * 4 <= subBuf.length; s += 1) {
              queue.push(u32(subBuf, s * 4));
            }
          }
        }
      }

      if (jpegOffset > 0 && jpegLength > 256 && jpegOffset + jpegLength <= fileSize) {
        const sig = await readExact(handle, jpegOffset, 2);
        if (sig.length === 2 && sig[0] === 0xff && sig[1] === 0xd8) {
          if (!best || jpegLength > best.length) {
            best = { offset: jpegOffset, length: jpegLength };
          }
        }
      }

      if (table.length >= count * 12 + 4) {
        const nextIfd = u32(table, count * 12);
        if (nextIfd > 0 && nextIfd < fileSize) queue.push(nextIfd);
      }
    }

    if (!best) throw new Error('No embedded JPEG preview found in NEF');

    await fsp.mkdir(path.dirname(outFile), { recursive: true });
    const tempFile = `${outFile}.${process.pid}.tmp`;
    const jpegBuf = await readExact(handle, best.offset, best.length);
    try {
      await fsp.writeFile(tempFile, jpegBuf);
      await fsp.rename(tempFile, outFile);
    } catch (err) {
      await fsp.rm(tempFile, { force: true }).catch(() => {});
      throw err;
    }
    return outFile;
  } finally {
    await handle.close();
  }
}

// Demosaic full native sensor resolution RAW via dcraw_emu and encode as lossless PNG.
async function demosaicRawToPng(filePath, outFile) {
  await fsp.mkdir(path.dirname(outFile), { recursive: true });
  const tempFile = `${outFile}.${process.pid}.tmp.png`;

  try {
    await new Promise((resolve, reject) => {
      const dcraw = spawn('dcraw_emu', [
        '-w', '-H', '0', '-o', '1', '-q', '3', '-T', '-Z', '-', filePath,
      ], { stdio: ['ignore', 'pipe', 'pipe'] });
      const ff = spawn('ffmpeg', [
        '-y', '-hide_banner', '-loglevel', 'error',
        '-i', 'pipe:0',
        '-frames:v', '1',
        '-c:v', 'png', '-compression_level', '1',
        tempFile,
      ], { stdio: ['pipe', 'ignore', 'pipe'] });

      let settled = false;
      let dcrawErr = '';
      let ffErr = '';
      const fail = (err) => {
        if (settled) return;
        settled = true;
        clearTimeout(timer);
        try { dcraw.kill('SIGKILL'); } catch { /* ignore */ }
        try { ff.kill('SIGKILL'); } catch { /* ignore */ }
        reject(err);
      };

      const timer = setTimeout(() => fail(new Error('RAW decode timed out')), 120_000);

      dcraw.stderr.on('data', (c) => { if (dcrawErr.length < 2048) dcrawErr += c.toString(); });
      ff.stderr.on('data', (c) => { if (ffErr.length < 2048) ffErr += c.toString(); });

      dcraw.stdout.pipe(ff.stdin);
      ff.stdin.on('error', () => { /* ignore EPIPE if ffmpeg exits early */ });

      dcraw.on('error', (err) => fail(err));
      ff.on('error', (err) => fail(err));

      let dcrawDone = false;
      let dcrawCode = 0;
      let ffDone = false;
      let ffCode = 0;
      const checkDone = () => {
        if (!dcrawDone || !ffDone || settled) return;
        settled = true;
        clearTimeout(timer);
        if (dcrawCode === 0 && ffCode === 0) resolve();
        else reject(new Error(`RAW decode failed (dcraw=${dcrawCode}, ffmpeg=${ffCode}): ${dcrawErr || ffErr}`));
      };

      dcraw.on('exit', (code) => { dcrawDone = true; dcrawCode = code ?? 1; checkDone(); });
      ff.on('exit', (code) => { ffDone = true; ffCode = code ?? 1; checkDone(); });
    });
    await fsp.rename(tempFile, outFile);
    return outFile;
  } catch (err) {
    await fsp.rm(tempFile, { force: true }).catch(() => {});
    throw err;
  }
}

// Return a browser-displayable full native resolution source for an image.
// Normal images are served directly; RAW (.nef) images are decoded at 100%
// native sensor resolution into lossless PNG (or embedded JPEG fallback if
// dcraw_emu is unavailable) and cached on disk.
export async function getHighResImageSource(filePath, cacheDir) {
  const resolved = path.resolve(filePath);
  if (!isRawImage(resolved)) return resolved;

  const stat = await fsp.stat(resolved).catch(() => null);
  if (!stat?.isFile()) return resolved;

  const key = crypto.createHash('sha1')
    .update(`${resolved}:${stat.size}:${stat.mtimeMs}:raw-full-v1`)
    .digest('hex').slice(0, 20);
  const outPng = path.join(cacheDir, 'media', `${key}.full.png`);
  const outJpg = path.join(cacheDir, 'media', `${key}.full.jpg`);

  const cachedPng = await fsp.stat(outPng).catch(() => null);
  if (cachedPng?.isFile() && cachedPng.size > 0) return outPng;

  if (!rawImageJobs.has(key)) {
    rawImageJobs.set(key, (async () => {
      try {
        return await demosaicRawToPng(resolved, outPng);
      } catch {
        const cachedJpg = await fsp.stat(outJpg).catch(() => null);
        if (cachedJpg?.isFile() && cachedJpg.size > 0) return outJpg;
        return await extractNefEmbeddedJpeg(resolved, outJpg);
      }
    })());
  }

  try {
    return await rawImageJobs.get(key);
  } finally {
    rawImageJobs.delete(key);
  }
}

function runFfmpegStream(args, { onStdout, onStderr, timeoutMs = 300000 } = {}) {
  return new Promise((resolve, reject) => {
    const proc = spawn('ffmpeg', args, { stdio: ['ignore', 'pipe', 'pipe'] });
    let stderr = '';
    const timer = setTimeout(() => {
      proc.kill('SIGKILL');
      reject(new Error('ffmpeg timed out'));
    }, timeoutMs);

    proc.stdout.on('data', onStdout);
    proc.stderr.on('data', (chunk) => { stderr += chunk; });

    proc.on('error', (err) => {
      clearTimeout(timer);
      reject(err);
    });
    proc.on('exit', (code, signal) => {
      clearTimeout(timer);
      if (code === 0 || signal === 'SIGTERM' || signal === 'SIGKILL') resolve();
      else reject(new Error(`ffmpeg exited ${code}: ${stderr.slice(-800)}`));
    });

    return proc;
  });
}

// probe ข้อมูลวิดีโอด้วย ffprobe (JSON)
export function probeMedia(filePath) {
  return new Promise((resolve, reject) => {
    const proc = spawn('ffprobe', [
      '-v', 'quiet',
      '-print_format', 'json',
      '-show_format',
      '-show_streams',
      path.resolve(filePath),
    ], { stdio: ['ignore', 'pipe', 'ignore'] });
    let out = '';
    proc.stdout.on('data', (c) => { out += c; });
    proc.on('error', reject);
    proc.on('exit', (code) => {
      if (code !== 0) return reject(new Error(`ffprobe exited ${code}`));
      try { resolve(JSON.parse(out)); } catch (e) { reject(e); }
    });
  });
}

function probeImage(filePath) {
  return new Promise((resolve, reject) => {
    const proc = spawn('ffprobe', [
      '-v', 'error',
      '-select_streams', 'v:0',
      '-show_entries', 'stream=width,height,nb_frames',
      '-of', 'json',
      path.resolve(filePath),
    ], { stdio: ['ignore', 'pipe', 'ignore'] });
    let output = '';
    const timer = setTimeout(() => {
      proc.kill('SIGKILL');
      reject(new Error('ffprobe image preview timed out'));
    }, 10_000);
    proc.stdout.on('data', (chunk) => {
      if (output.length < 64 * 1024) output += chunk.toString();
    });
    proc.on('error', (error) => {
      clearTimeout(timer);
      reject(error);
    });
    proc.on('exit', (code) => {
      clearTimeout(timer);
      if (code !== 0) return reject(new Error(`ffprobe exited ${code}`));
      try {
        const stream = JSON.parse(output).streams?.[0];
        if (!stream?.width || !stream?.height) return reject(new Error('Image dimensions unavailable'));
        resolve({
          width: Number(stream.width),
          height: Number(stream.height),
          frames: Number(stream.nb_frames) || 0,
        });
      } catch (error) {
        reject(error);
      }
    });
  });
}

// Grid icons never load a raster source larger than one megapixel. Generate
// and cache a downscaled icon thumbnail only when the original exceeds that.
export async function getImageThumbnailSource(filePath, cacheDir) {
  const resolved = path.resolve(filePath);
  const ext = path.extname(resolved).toLowerCase();
  if (!['.jpg', '.jpeg', '.png', '.bmp', '.gif', '.webp', '.avif', '.ico', '.nef'].includes(ext)) return resolved;

  const stat = await fsp.stat(resolved).catch(() => null);
  if (!stat?.isFile()) return resolved;

  const key = crypto.createHash('sha1')
    .update(`${resolved}:${stat.size}:${stat.mtimeMs}:${MAX_IMAGE_THUMBNAIL_PIXELS}`)
    .digest('hex').slice(0, 20);
  const isRaw = isRawImage(resolved);
  const outExt = (ext === '.jpg' || ext === '.jpeg' || isRaw) ? '.jpg' : '.png';
  const outFile = path.join(cacheDir, 'media', `${key}.thumb${outExt}`);
  const cached = await fsp.stat(outFile).catch(() => null);
  if (cached?.isFile() && cached.size > 0) return outFile;

  // For RAW (.nef), extract the fast embedded JPEG preview first (or fall back
  // to full RAW decode) so ffprobe/ffmpeg can scale it to <= 1MP.
  let sourcePath = resolved;
  let tempRawPreview = null;
  if (isRaw) {
    const rawPreviewFile = path.join(cacheDir, 'media', `${key}.rawpreview.${process.pid}.jpg`);
    try {
      sourcePath = await extractNefEmbeddedJpeg(resolved, rawPreviewFile);
      tempRawPreview = rawPreviewFile;
    } catch {
      sourcePath = await getHighResImageSource(resolved, cacheDir);
    }
  }

  let info;
  try {
    info = await probeImage(sourcePath);
  } catch (error) {
    if (tempRawPreview) await fsp.rm(tempRawPreview, { force: true }).catch(() => {});
    // Fail closed: if dimensions are unknown, do not send the full raster to
    // the grid and risk decoding an arbitrarily large source in Chromium.
    throw new Error(`Could not read image dimensions for thumbnail: ${error.message}`);
  }
  if (info.width * info.height <= MAX_IMAGE_THUMBNAIL_PIXELS) {
    if (tempRawPreview) {
      await fsp.rename(tempRawPreview, outFile).catch(() => {});
      return outFile;
    }
    return sourcePath;
  }
  const scale = Math.sqrt(MAX_IMAGE_THUMBNAIL_PIXELS / (info.width * info.height));
  const width = Math.max(1, Math.floor(info.width * scale));
  const height = Math.max(1, Math.floor(info.height * scale));

  if (!imageThumbnailJobs.has(key)) {
    imageThumbnailJobs.set(key, (async () => {
      await fsp.mkdir(path.dirname(outFile), { recursive: true });
      const tempFile = path.join(path.dirname(outFile), `${key}.${process.pid}.tmp${outExt}`);
      const args = [
        '-y', '-hide_banner', '-loglevel', 'error',
        '-i', sourcePath,
        '-frames:v', '1',
        '-vf', `scale=${width}:${height}`,
        '-an', '-sn', '-dn',
      ];
      if (outExt === '.jpg') args.push('-c:v', 'mjpeg', '-q:v', '4');
      else args.push('-c:v', 'png', '-compression_level', '1');
      args.push(tempFile);

      try {
        await new Promise((resolve, reject) => {
          const proc = spawn('ffmpeg', args, { stdio: 'ignore' });
          const timer = setTimeout(() => {
            proc.kill('SIGKILL');
            reject(new Error('ffmpeg image preview timed out'));
          }, 30_000);
          proc.on('error', (error) => {
            clearTimeout(timer);
            reject(error);
          });
          proc.on('exit', (code) => {
            clearTimeout(timer);
            if (code === 0) resolve();
            else reject(new Error(`ffmpeg exited ${code}`));
          });
        });
        await fsp.rename(tempFile, outFile);
      } catch (error) {
        await fsp.rm(tempFile, { force: true }).catch(() => {});
        throw error;
      } finally {
        if (tempRawPreview) await fsp.rm(tempRawPreview, { force: true }).catch(() => {});
      }
      return outFile;
    })());
  } else if (tempRawPreview) {
    await fsp.rm(tempRawPreview, { force: true }).catch(() => {});
  }

  try {
    return await imageThumbnailJobs.get(key);
  } catch {
    return sourcePath;
  } finally {
    imageThumbnailJobs.delete(key);
  }
}

// stream วิดีโอเป็น raw RGB24 frames
// opts: { width, fps, start, duration }
// onMeta({ width, height, fps, duration }) เรียกก่อนส่ง frame
// ส่ง frame = Buffer ขนาด width*height*3 ต่อเฟรม
export async function streamVideoFrames(filePath, opts, res) {
  const maxWidth = Math.max(16, Math.min(1280, opts.width || DEFAULT_W));
  let width = maxWidth;
  const fps = Math.max(1, Math.min(60, opts.fps || DEFAULT_FPS));
  const start = Math.max(0, opts.start || 0);
  const duration = opts.duration > 0 ? opts.duration : null;

  // probe aspect ratio
  let height = Math.round((width * 9) / 16); // default 16:9
  let totalDuration = 0;
  try {
    const info = await probeMedia(filePath);
    const vStream = info.streams?.find((s) => s.codec_type === 'video');
    if (vStream?.width && vStream?.height) {
      // Fit both bounds while preserving the source aspect ratio. Clamping
      // only height made portrait video (for example 9:16) stretch sideways.
      const scale = Math.min(maxWidth / vStream.width, 720 / vStream.height);
      width = Math.max(16, Math.round(vStream.width * scale));
      height = Math.max(16, Math.round(vStream.height * scale));
    }
    totalDuration = Number(info.format?.duration) || 0;
  } catch {
    // probe ไม่ได้ — ใช้ default
  }

  const dur = duration ?? (totalDuration > start ? totalDuration - start : 30);

  if (typeof opts.onMeta === 'function') {
    opts.onMeta({ width, height, fps, duration: dur, totalDuration });
  }

  const args = [
    '-hide_banner',
    '-ss', String(start),
    '-i', path.resolve(filePath),
    '-t', String(dur),
    '-vf', `scale=${width}:${height}:flags=bilinear`,
    '-r', String(fps),
    '-f', 'rawvideo',
    '-pix_fmt', 'rgb24',
    '-an', '-sn', '-dn',
    'pipe:1',
  ];

  const frameSize = width * height * 3;
  let buffer = Buffer.alloc(0);
  let framesSent = 0;
  let stopped = false;

  res.setHeader('Content-Type', 'application/octet-stream');
  res.setHeader('Cache-Control', 'no-store');
  res.setHeader('X-Video-Width', String(width));
  res.setHeader('X-Video-Height', String(height));
  res.setHeader('X-Video-Fps', String(fps));
  res.setHeader('X-Video-Duration', (totalDuration || dur).toFixed(3));

  res.on('close', () => { stopped = true; });

  await runFfmpegStream(args, {
    onStdout: (chunk) => {
      if (stopped) return;
      buffer = Buffer.concat([buffer, chunk]);
      while (buffer.length >= frameSize) {
        const frame = buffer.subarray(0, frameSize);
        buffer = buffer.subarray(frameSize);
        if (!res.write(frame)) {
          // backpressure — รอ drain
          res.once('drain', () => {});
          return;
        }
        framesSent += 1;
      }
    },
  }).catch(() => {
    // ffmpeg error ระหว่าง stream — ปิด connection
  });

  if (!res.writableEnded) res.end();
  return framesSent;
}

// stream เสียงเป็น raw PCM s16le — client เล่นด้วย Web Audio API
export async function streamAudioPcm(filePath, opts, res) {
  const rate = Math.max(8000, Math.min(96000, opts.rate || 44100));
  const channels = opts.channels === 1 ? 1 : 2;
  const start = Math.max(0, opts.start || 0);

  let totalDuration = 0;
  try {
    const info = await probeMedia(filePath);
    totalDuration = Number(info.format?.duration) || 0;
  } catch { /* ignore */ }

  const dur = opts.duration > 0 ? opts.duration : (totalDuration > start ? totalDuration - start : null);

  if (typeof opts.onMeta === 'function') {
    opts.onMeta({ rate, channels, duration: dur ?? totalDuration, totalDuration });
  }

  const args = [
    '-hide_banner',
    '-ss', String(start),
    '-i', path.resolve(filePath),
  ];
  if (dur) args.push('-t', String(dur));
  args.push(
    '-f', 's16le',
    '-acodec', 'pcm_s16le',
    '-ac', String(channels),
    '-ar', String(rate),
    '-vn', '-sn', '-dn',
    'pipe:1',
  );

  let stopped = false;
  res.setHeader('Content-Type', 'application/octet-stream');
  res.setHeader('Cache-Control', 'no-store');
  res.setHeader('X-Audio-Rate', String(rate));
  res.setHeader('X-Audio-Channels', String(channels));
  res.setHeader('X-Audio-Duration', String(totalDuration || dur || 0));

  res.on('close', () => { stopped = true; });

  await runFfmpegStream(args, {
    onStdout: (chunk) => {
      if (stopped) return;
      res.write(chunk);
    },
  }).catch(() => { /* ignore */ });

  if (!res.writableEnded) res.end();
}
