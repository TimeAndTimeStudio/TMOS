// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import fsp from 'node:fs/promises';
import path from 'node:path';
import { NotFoundError } from '../core/errors.js';

// Keep text editing bounded while allowing large source and log files to open fully.
export const MAX_TEXT_BYTES = 32 * 1024 * 1024;

// ตรวจ binary: ถ้าเจอ NUL byte ใน 8 KB แรก = binary
function looksBinary(buffer) {
  const probe = buffer.subarray(0, 8192);
  return probe.includes(0);
}

function decodeText(buffer) {
  // utf8 แบบ fatal = ถ้าไม่ใช่ utf8 จริง ๆ จะ throw → ลอง latin1
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(buffer);
  } catch {
    return new TextDecoder('latin1').decode(buffer);
  }
}

// อ่านไฟล์เป็น UTF-8 text — คืน { text, truncated, encoding }
// ไฟล์ใหญ่กว่า cap อ่านแค่ส่วนต้นและตั้ง truncated=true เพื่อห้ามบันทึกทับด้วยข้อมูลไม่ครบ
// binary → คืน isBinary=true พร้อม hex dump ของ 4 KB แรก
export async function readTextFile(filePath) {
  const resolved = path.resolve(filePath);
  let stat;
  try {
    stat = await fsp.stat(resolved);
  } catch (err) {
    if (err?.code === 'ENOENT' || err?.code === 'ENOTDIR') {
      throw new NotFoundError(`File not found: ${resolved}`);
    }
    // Permission, symlink-loop and I/O errors must keep their errno so the
    // shared mapper can answer 403/400 instead of a generic 404.
    throw err;
  }

  const truncated = stat.size > MAX_TEXT_BYTES;
  let buffer;
  if (truncated) {
    // Read only the allowed prefix when a file exceeds the editable size limit.
    const handle = await fsp.open(resolved, 'r');
    try {
      buffer = Buffer.allocUnsafe(MAX_TEXT_BYTES);
      let bytesRead = 0;
      while (bytesRead < MAX_TEXT_BYTES) {
        const result = await handle.read(buffer, bytesRead, MAX_TEXT_BYTES - bytesRead, bytesRead);
        if (result.bytesRead === 0) break;
        bytesRead += result.bytesRead;
      }
      buffer = buffer.subarray(0, bytesRead);
    } finally {
      await handle.close();
    }
  } else {
    buffer = await fsp.readFile(resolved);
  }

  if (looksBinary(buffer)) {
    const head = buffer.subarray(0, 4096);
    const hex = [];
    for (let i = 0; i < head.length; i += 16) {
      const slice = head.subarray(i, i + 16);
      const hexPart = [...slice].map((b) => b.toString(16).padStart(2, '0')).join(' ');
      const ascii = [...slice]
        .map((b) => (b >= 32 && b < 127 ? String.fromCharCode(b) : '.'))
        .join('');
      hex.push(`${i.toString(16).padStart(8, '0')}  ${hexPart.padEnd(48, ' ')}  ${ascii}`);
    }
    return {
      path: resolved,
      isBinary: true,
      size: stat.size,
      sizeText: `${stat.size} bytes`,
      truncated: false,
      text: null,
      hex: hex.join('\n'),
      lines: null,
      encoding: null,
    };
  }

  const text = decodeText(buffer);
  let lines = 1;
  for (let index = 0; index < text.length; index += 1) {
    if (text.charCodeAt(index) === 10) lines += 1;
  }
  return {
    path: resolved,
    isBinary: false,
    size: stat.size,
    sizeText: `${stat.size} bytes`,
    truncated,
    text,
    hex: null,
    lines,
    encoding: 'utf-8',
  };
}
