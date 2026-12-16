// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { MAX_TEXT_BYTES, readTextFile } from '../../src/files/text.js';

function tmpDir() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-text-'));
}

function cleanup(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
}

test('readTextFile reads utf-8 text', async () => {
  const dir = tmpDir();
  try {
    const file = path.join(dir, 'note.txt');
    fs.writeFileSync(file, 'สวัสดี TMF\nline2');
    const result = await readTextFile(file);
    assert.equal(result.isBinary, false);
    assert.equal(result.text, 'สวัสดี TMF\nline2');
    assert.equal(result.truncated, false);
    assert.equal(result.encoding, 'utf-8');
    assert.equal(result.lines, 2);
    assert.ok(result.size > 0);
  } finally {
    cleanup(dir);
  }
});

test('readTextFile detects binary and returns hex dump', async () => {
  const dir = tmpDir();
  try {
    const file = path.join(dir, 'blob.bin');
    const buf = Buffer.from([0x00, 0x01, 0x02, 0x03, 0xff, 0xfe, 0x41, 0x42]);
    fs.writeFileSync(file, buf);
    const result = await readTextFile(file);
    assert.equal(result.isBinary, true);
    assert.equal(result.text, null);
    assert.ok(result.hex.includes('00 01 02 03'));
    assert.ok(result.hex.includes('AB'));
  } finally {
    cleanup(dir);
  }
});

test('readTextFile marks truncated for large files', async () => {
  const dir = tmpDir();
  try {
    const file = path.join(dir, 'big.txt');
    // Write just over the current editor cap without allocating the whole fixture at once.
    const handle = await fs.promises.open(file, 'w');
    const chunk = Buffer.alloc(1024 * 1024, 0x61);
    try {
      for (let written = 0; written < MAX_TEXT_BYTES + 1; written += chunk.length)
        await handle.write(chunk, 0, Math.min(chunk.length, MAX_TEXT_BYTES + 1 - written));
    } finally {
      await handle.close();
    }
    const result = await readTextFile(file);
    assert.equal(result.isBinary, false);
    assert.equal(result.truncated, true);
    assert.equal(result.text.length, MAX_TEXT_BYTES);
  } finally {
    cleanup(dir);
  }
});

test('readTextFile on missing file throws', async () => {
  await assert.rejects(() => readTextFile('/no/such/file-xyz'));
});
