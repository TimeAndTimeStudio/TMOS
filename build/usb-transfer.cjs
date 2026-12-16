#!/usr/bin/env node
'use strict';

const fs = require('node:fs');

const CHUNK = 1024 * 1024;
const [action, image, device] = process.argv.slice(2);
function fail(message) { console.error(`usb-transfer: ${message}`); process.exit(1); }
function emit(phase, copied, total) { process.stdout.write(`${JSON.stringify({ phase, copied, total })}\n`); }

try {
  if (!['write', 'verify'].includes(action) || !image || !device) throw new Error('Usage: usb-transfer.cjs write|verify IMAGE BLOCK_DEVICE');
  const imageInfo = fs.statSync(image);
  if (!imageInfo.isFile() || imageInfo.size <= 0) throw new Error('The source image must be a nonempty regular file.');
  if (fs.realpathSync(image) === fs.realpathSync(device)) throw new Error('Source and target must be different.');
  const target = fs.statSync(device);
  if (!target.isBlockDevice()) throw new Error('The USB target must be a block device.');
  const phase = action === 'write' ? 'writing' : 'verifying';
  let copied = 0;
  const total = imageInfo.size;
  emit(phase, copied, total);
  const flags = action === 'write' ? fs.constants.O_WRONLY | fs.constants.O_SYNC : fs.constants.O_RDONLY;
  const targetFd = fs.openSync(device, flags | (fs.constants.O_CLOEXEC || 0));
  const sourceFd = fs.openSync(image, fs.constants.O_RDONLY);
  try {
    const opened = fs.fstatSync(targetFd);
    if (opened.dev !== target.dev || opened.ino !== target.ino || opened.rdev !== target.rdev) throw new Error('USB device changed while opening it.');
    const input = Buffer.allocUnsafe(CHUNK);
    while (true) {
      const length = fs.readSync(sourceFd, input, 0, input.length, null);
      if (length === 0) break;
      if (action === 'write') {
        let offset = 0;
        while (offset < length) {
          const written = fs.writeSync(targetFd, input, offset, length - offset, null);
          if (written <= 0) throw new Error('USB write made no progress.');
          offset += written;
          copied += written;
          emit(phase, copied, total);
        }
      } else {
        const actual = Buffer.allocUnsafe(length);
        let offset = 0;
        while (offset < length) {
          const count = fs.readSync(targetFd, actual, offset, length - offset, null);
          if (!count) throw new Error(`USB ended before image byte ${copied + offset}.`);
          offset += count;
        }
        const expected = input.subarray(0, length);
        if (!actual.equals(expected)) {
          let mismatch = 0;
          while (mismatch < length && actual[mismatch] === expected[mismatch]) mismatch++;
          throw new Error(`USB verification mismatch at byte ${copied + mismatch}.`);
        }
        copied += length;
        emit(phase, copied, total);
      }
    }
    const after = fs.fstatSync(sourceFd);
    if (after.size !== imageInfo.size || after.mtimeMs !== imageInfo.mtimeMs || copied !== total) throw new Error('Source image changed during transfer.');
    if (action === 'write') { emit('flushing', copied, total); fs.fsyncSync(targetFd); }
    emit('done', copied, total);
  } finally {
    fs.closeSync(sourceFd);
    fs.closeSync(targetFd);
  }
} catch (error) { fail(error.message); }
