import test from 'node:test';
import assert from 'node:assert/strict';
import os from 'node:os';
import path from 'node:path';
import fsp from 'node:fs/promises';
import { execFileSync } from 'node:child_process';

import { statEntry } from '../../src/files/list.js';
import { isRawImage, getHighResImageSource, getImageThumbnailSource } from '../../src/files/media.js';

// Build a minimal TIFF/NEF container with a SubIFD pointing to an embedded JPEG.
function buildSyntheticNef(jpegBuf, littleEndian = true) {
  const headerSize = 8;
  // IFD0 at offset 8: 1 entry (SubIFDs 0x014A -> offset 26), nextIFD = 0
  const ifd0Offset = headerSize;
  const ifd0Size = 2 + 12 + 4; // 18 bytes -> ends at 26
  // SubIFD at offset 26: 2 entries (JpegInterchangeFormat 0x0201, Length 0x0202), nextIFD = 0
  const subIfdOffset = ifd0Offset + ifd0Size;
  const subIfdSize = 2 + 24 + 4; // 30 bytes -> ends at 56
  const jpegOffset = subIfdOffset + subIfdSize;

  const out = Buffer.alloc(jpegOffset + jpegBuf.length);
  const w16 = (off, v) => (littleEndian ? out.writeUInt16LE(v, off) : out.writeUInt16BE(v, off));
  const w32 = (off, v) => (littleEndian ? out.writeUInt32LE(v, off) : out.writeUInt32BE(v, off));

  out.write(littleEndian ? 'II' : 'MM', 0, 'ascii');
  w16(2, 42);
  w32(4, ifd0Offset);

  // IFD0
  w16(ifd0Offset, 1);
  w16(ifd0Offset + 2, 0x014a); // SubIFDs
  w16(ifd0Offset + 4, 4);      // LONG
  w32(ifd0Offset + 6, 1);      // count = 1 (inline)
  w32(ifd0Offset + 10, subIfdOffset);
  w32(ifd0Offset + 14, 0);

  // SubIFD
  w16(subIfdOffset, 2);
  w16(subIfdOffset + 2, 0x0201); // JpegInterchangeFormat
  w16(subIfdOffset + 4, 4);
  w32(subIfdOffset + 6, 1);
  w32(subIfdOffset + 10, jpegOffset);

  w16(subIfdOffset + 14, 0x0202); // JpegInterchangeFormatLength
  w16(subIfdOffset + 16, 4);
  w32(subIfdOffset + 18, 1);
  w32(subIfdOffset + 22, jpegBuf.length);
  w32(subIfdOffset + 26, 0);

  jpegBuf.copy(out, jpegOffset);
  return out;
}

test('NEF RAW images are classified as image and support full-res view + <=1MP thumbnail', async () => {
  assert.equal(isRawImage('/tmp/DSC_0001.NEF'), true);
  assert.equal(isRawImage('/tmp/photo.nef'), true);
  assert.equal(isRawImage('/tmp/photo.jpg'), false);

  const tmpDir = await fsp.mkdtemp(path.join(os.tmpdir(), 'tmf-nef-test-'));
  const cacheDir = path.join(tmpDir, 'cache');
  const sampleJpg = path.join(tmpDir, 'sample.jpg');
  const nefLePath = path.join(tmpDir, 'DSC_0001.NEF');
  const nefBePath = path.join(tmpDir, 'DSC_0002.nef');

  try {
    // Create a 1600x1200 (1.92MP) JPEG using ffmpeg so thumbnail downscaling is exercised.
    execFileSync('ffmpeg', [
      '-y', '-hide_banner', '-loglevel', 'error',
      '-f', 'lavfi', '-i', 'color=c=blue:s=1600x1200',
      '-frames:v', '1',
      '-c:v', 'mjpeg', '-q:v', '3',
      sampleJpg,
    ]);
    const jpegBuf = await fsp.readFile(sampleJpg);
    await fsp.writeFile(nefLePath, buildSyntheticNef(jpegBuf, true));
    await fsp.writeFile(nefBePath, buildSyntheticNef(jpegBuf, false));

    const entry = await statEntry(nefLePath);
    assert.equal(entry.kind, 'image');

    const fullLe = await getHighResImageSource(nefLePath, cacheDir);
    const fullLe2 = await getHighResImageSource(nefLePath, cacheDir);
    assert.equal(fullLe, fullLe2);
    const fullStat = await fsp.stat(fullLe);
    assert.ok(fullStat.size > 0);

    const fullBe = await getHighResImageSource(nefBePath, cacheDir);
    assert.ok((await fsp.stat(fullBe)).size > 0);

    const thumb = await getImageThumbnailSource(nefLePath, cacheDir);
    assert.ok(thumb.endsWith('.thumb.jpg'));
    const probeJson = JSON.parse(execFileSync('ffprobe', [
      '-v', 'error', '-select_streams', 'v:0',
      '-show_entries', 'stream=width,height', '-of', 'json', thumb,
    ]).toString());
    const { width, height } = probeJson.streams[0];
    assert.ok(width * height <= 1_000_000, `expected <= 1MP thumbnail, got ${width}x${height}`);
  } finally {
    await fsp.rm(tmpDir, { recursive: true, force: true });
  }
});
