// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import fs from 'node:fs';
import fsp from 'node:fs/promises';
import path from 'node:path';
import { NotFoundError, ValidationError } from '../core/errors.js';

const CONTENT_TYPES = new Map(
  Object.entries({
    // image
    '.png': 'image/png',
    '.jpg': 'image/jpeg',
    '.jpeg': 'image/jpeg',
    '.gif': 'image/gif',
    '.webp': 'image/webp',
    '.bmp': 'image/bmp',
    '.svg': 'image/svg+xml',
    '.avif': 'image/avif',
    '.ico': 'image/x-icon',
    '.nef': 'image/x-nikon-nef',
    // video
    '.mp4': 'video/mp4',
    '.webm': 'video/webm',
    '.mkv': 'video/x-matroska',
    '.mov': 'video/quicktime',
    '.avi': 'video/x-msvideo',
    '.m4v': 'video/mp4',
    '.ogv': 'video/ogg',
    '.ts': 'video/mp2t',
    '.mts': 'video/mp2t',
    '.m2ts': 'video/mp2t',
    // audio (เผื่อ preview เพิ่ม)
    '.mp3': 'audio/mpeg',
    '.ogg': 'audio/ogg',
    '.wav': 'audio/wav',
    '.flac': 'audio/flac',
    '.m4a': 'audio/mp4',
    '.aac': 'audio/aac',
    '.opus': 'audio/opus',
    // text
    '.txt': 'text/plain; charset=utf-8',
    '.md': 'text/markdown; charset=utf-8',
    '.json': 'application/json; charset=utf-8',
    '.js': 'text/javascript; charset=utf-8',
    '.mjs': 'text/javascript; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.html': 'text/html; charset=utf-8',
    '.htm': 'text/html; charset=utf-8',
    '.xml': 'application/xml; charset=utf-8',
    '.csv': 'text/csv; charset=utf-8',
    '.log': 'text/plain; charset=utf-8',
    '.svgz': 'application/gzip',
  })
);

export function contentTypeFor(file) {
  return CONTENT_TYPES.get(path.extname(file).toLowerCase()) ?? 'application/octet-stream';
}

// parse Range header รูปแบบ "bytes=start-end" (支援 suffix bytes=-N)
// คืน null เมื่อไม่มี/ไม่ valid → caller ส่ง full body
function parseRange(header, size) {
  if (!header || typeof header !== 'string') return null;
  const match = /^bytes=(\d*)-(\d*)$/.exec(header.trim());
  if (!match) return null;
  const [, startStr, endStr] = match;
  if (startStr === '' && endStr === '') return null;

  let start;
  let end;
  if (startStr === '') {
    // suffix: bytes=-N = N bytes สุดท้าย
    const suffix = Number(endStr);
    if (!Number.isFinite(suffix) || suffix <= 0) return null;
    start = Math.max(0, size - suffix);
    end = size - 1;
  } else {
    start = Number(startStr);
    end = endStr === '' ? size - 1 : Number(endStr);
    if (!Number.isFinite(start) || !Number.isFinite(end)) return null;
    if (start >= size) return null;
    end = Math.min(end, size - 1);
    if (start > end) return null;
  }
  return { start, end };
}

// stream ไฟล์จากดิสก์ — รองรับ Range (วิดีโอ seek ได้) + HEAD
// ใช้ path ที่ resolve แล้วตรง ๆ ไม่มี restriction
export async function serveFile(req, res, filePath) {
  const resolved = path.resolve(filePath);
  let stat;
  try {
    stat = await fsp.stat(resolved);
  } catch {
    throw new NotFoundError(`File not found: ${resolved}`);
  }
  if (!stat.isFile()) {
    throw new ValidationError(`Not a regular file: ${resolved}`, { code: 'NOT_A_FILE' });
  }

  const contentType = contentTypeFor(resolved);
  const size = stat.size;
  const rangeHeader = req.headers.range;
  const range = parseRange(rangeHeader, size);

  res.setHeader('Accept-Ranges', 'bytes');
  res.setHeader('Content-Type', contentType);
  res.setHeader('Cache-Control', 'no-store');

  if (range) {
    const { start, end } = range;
    const chunkSize = end - start + 1;
    res.statusCode = 206;
    res.setHeader('Content-Range', `bytes ${start}-${end}/${size}`);
    res.setHeader('Content-Length', chunkSize);
    if (req.method === 'HEAD') return void res.end();

    await new Promise((resolve, reject) => {
      const stream = fs.createReadStream(resolved, { start, end });
      stream.on('error', reject);
      res.on('close', () => stream.destroy());
      stream.on('end', resolve);
      stream.pipe(res);
    });
    return;
  }

  res.statusCode = 200;
  res.setHeader('Content-Length', size);
  if (req.method === 'HEAD') return void res.end();

  await new Promise((resolve, reject) => {
    const stream = fs.createReadStream(resolved);
    stream.on('error', reject);
    res.on('close', () => stream.destroy());
    stream.on('end', resolve);
    stream.pipe(res);
  });
}
