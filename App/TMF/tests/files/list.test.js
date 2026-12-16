// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { listDirectory, searchDirectory, statEntry, fileKind } from '../../src/files/list.js';

function tmpDir() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-list-'));
}

function cleanup(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
}

test('fileKind detects image, video, audio, text and other', () => {
  assert.equal(fileKind('a.png', false), 'image');
  assert.equal(fileKind('a.JPEG', false), 'image');
  assert.equal(fileKind('a.mp4', false), 'video');
  assert.equal(fileKind('a.webm', false), 'video');
  assert.equal(fileKind('a.mp3', false), 'audio');
  assert.equal(fileKind('a.flac', false), 'audio');
  assert.equal(fileKind('a.wav', false), 'audio');
  assert.equal(fileKind('a.txt', false), 'text');
  assert.equal(fileKind('a.json', false), 'text');
  assert.equal(fileKind('a.sh', false), 'text');
  assert.equal(fileKind('a.bin', false), 'other');
  assert.equal(fileKind('anything', false), 'other');
  assert.equal(fileKind('folder', true), 'dir');
});

test('listDirectory returns entries sorted dirs first, then names', async () => {
  const dir = tmpDir();
  try {
    fs.mkdirSync(path.join(dir, 'zeta'));
    fs.mkdirSync(path.join(dir, 'alpha'));
    fs.writeFileSync(path.join(dir, 'b.txt'), 'hello');
    fs.writeFileSync(path.join(dir, 'a.png'), 'x');
    fs.writeFileSync(path.join(dir, 'c.bin'), 'x');

    const result = await listDirectory(dir);
    assert.equal(result.path, path.resolve(dir));
    assert.equal(result.parent, path.dirname(path.resolve(dir)));
    assert.equal(result.isDir, true);
    assert.equal(result.count, 5);

    const names = result.entries.map((e) => e.name);
    assert.deepEqual(names, ['alpha', 'zeta', 'a.png', 'b.txt', 'c.bin']);

    const alpha = result.entries.find((e) => e.name === 'alpha');
    assert.equal(alpha.isDir, true);
    assert.equal(alpha.kind, 'dir');
    assert.equal(alpha.owned, true);

    const png = result.entries.find((e) => e.name === 'a.png');
    assert.equal(png.kind, 'image');
    assert.equal(png.size, 1);
    assert.ok(png.sizeText.includes('B'));

    const bin = result.entries.find((e) => e.name === 'c.bin');
    assert.equal(bin.kind, 'other');
  } finally {
    cleanup(dir);
  }
});

test('listDirectory includes home path', async () => {
  const dir = tmpDir();
  try {
    const result = await listDirectory(dir);
    assert.equal(result.home, os.homedir());
  } finally {
    cleanup(dir);
  }
});

test('searchDirectory finds files in descendants by filename or relative path', async () => {
  const dir = tmpDir();
  try {
    fs.mkdirSync(path.join(dir, 'nested', 'deeper'), { recursive: true });
    fs.writeFileSync(path.join(dir, 'nested', 'deeper', 'needle.txt'), 'found');
    fs.writeFileSync(path.join(dir, 'other.txt'), 'other');
    const byName = await searchDirectory(dir, 'needle');
    assert.equal(byName.entries.length, 1);
    assert.equal(byName.entries[0].relativePath, path.join('nested', 'deeper', 'needle.txt'));
    const byFolder = await searchDirectory(dir, 'deeper');
    assert.ok(byFolder.entries.some((entry) => entry.relativePath.endsWith(path.join('deeper', 'needle.txt'))));
  } finally {
    cleanup(dir);
  }
});

test('statEntry describes a single file', async () => {
  const dir = tmpDir();
  try {
    const file = path.join(dir, 'note.md');
    fs.writeFileSync(file, '# hi');

    const entry = await statEntry(file);
    assert.equal(entry.name, 'note.md');
    assert.equal(entry.kind, 'text');
    assert.equal(entry.isDir, false);
    assert.equal(entry.size, 4);
    assert.equal(entry.owned, true);
    assert.ok(entry.mtime);
  } finally {
    cleanup(dir);
  }
});

test('statEntry on missing file throws', async () => {
  await assert.rejects(() => statEntry('/definitely/not/a/real/file-xyz'), /File not found|ENOENT|Not found/);
});

test('statEntry follows symlinks to files and reports the target size', async () => {
  const dir = tmpDir();
  try {
    const target = path.join(dir, 'photo.png');
    fs.writeFileSync(target, 'png-data');
    const link = path.join(dir, 'link');
    fs.symlinkSync(target, link);

    const entry = await statEntry(link);
    assert.equal(entry.isSymlink, true);
    assert.equal(entry.broken, false);
    assert.equal(entry.isDir, false);
    assert.equal(entry.kind, 'image');
    assert.equal(entry.size, 8);
    assert.equal(entry.linkTarget, fs.realpathSync(target));
  } finally {
    cleanup(dir);
  }
});

test('statEntry follows symlinks to directories', async () => {
  const dir = tmpDir();
  try {
    const target = path.join(dir, 'folder');
    fs.mkdirSync(target);
    const link = path.join(dir, 'folder-link');
    fs.symlinkSync(target, link);

    const entry = await statEntry(link);
    assert.equal(entry.isSymlink, true);
    assert.equal(entry.isDir, true);
    assert.equal(entry.kind, 'dir');
    assert.equal(entry.linkTarget, fs.realpathSync(target));

    const listing = await listDirectory(link);
    assert.equal(listing.isDir, true);
  } finally {
    cleanup(dir);
  }
});

test('listDirectory reports symlinked folders as folders and keeps broken links listable', async () => {
  const dir = tmpDir();
  try {
    const target = path.join(dir, 'target');
    fs.mkdirSync(target);
    fs.symlinkSync(target, path.join(dir, 'dir-link'));
    fs.symlinkSync(path.join(dir, 'missing'), path.join(dir, 'broken-link'));

    const result = await listDirectory(dir);
    const dirLink = result.entries.find((entry) => entry.name === 'dir-link');
    assert.equal(dirLink.isDir, true);
    assert.equal(dirLink.kind, 'dir');
    assert.equal(dirLink.isSymlink, true);
    assert.equal(dirLink.broken, false);

    const broken = result.entries.find((entry) => entry.name === 'broken-link');
    assert.equal(broken.isDir, false);
    assert.equal(broken.kind, 'other');
    assert.equal(broken.broken, true);
  } finally {
    cleanup(dir);
  }
});

test('searchDirectory does not traverse symlinked folders', async () => {
  const dir = tmpDir();
  try {
    const outside = tmpDir();
    try {
      fs.writeFileSync(path.join(outside, 'outside-needle.txt'), 'x');
      fs.symlinkSync(outside, path.join(dir, 'outside-link'));
      const result = await searchDirectory(dir, 'outside-needle');
      assert.equal(result.entries.length, 0);
    } finally {
      cleanup(outside);
    }
  } finally {
    cleanup(dir);
  }
});
