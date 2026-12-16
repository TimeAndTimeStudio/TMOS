#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');

const [srcRoot, dstRoot] = process.argv.slice(2).map((value) => path.resolve(value));
if (!srcRoot || !dstRoot) {
  console.error('Usage: merge-rpm-tree.cjs SOURCE_TREE DESTINATION_TREE');
  process.exit(2);
}

function merge(srcDir, dstDir) {
  const sourceDirectoryMode = fs.statSync(srcDir).mode & 0o777;
  fs.mkdirSync(dstDir, { recursive: true, mode: 0o700 });
  const directoryStat = fs.statSync(dstDir);
  fs.chmodSync(dstDir, (directoryStat.mode & 0o777) | 0o700);
  for (const entry of fs.readdirSync(srcDir, { withFileTypes: true })) {
    const src = path.join(srcDir, entry.name);
    const dst = path.join(dstDir, entry.name);
    const info = fs.lstatSync(src);
    if (info.isDirectory()) {
      try {
        if (fs.lstatSync(dst).isSymbolicLink()) {
          const target = fs.realpathSync(dst);
          fs.mkdirSync(target, { recursive: true });
          merge(src, target);
          continue;
        }
      } catch (error) { if (error.code !== 'ENOENT') throw error; }
      fs.mkdirSync(dst, { recursive: true, mode: 0o700 });
      const mode = fs.statSync(dst).mode & 0o777;
      fs.chmodSync(dst, mode | 0o700);
      merge(src, dst);
      continue;
    }
    fs.mkdirSync(path.dirname(dst), { recursive: true, mode: 0o700 });
    const realDestination = path.join(fs.realpathSync(path.dirname(dst)), entry.name);
    try {
      const existing = fs.lstatSync(realDestination);
      if (existing.isDirectory() && !existing.isSymbolicLink()) fs.rmSync(realDestination, { recursive: true, force: true });
      else fs.unlinkSync(realDestination);
    } catch (error) { if (error.code !== 'ENOENT') throw error; }
    if (info.isSymbolicLink()) fs.symlinkSync(fs.readlinkSync(src), realDestination);
    else if (info.isFile()) {
      fs.copyFileSync(src, realDestination);
      fs.chmodSync(realDestination, info.mode & 0o777);
      fs.utimesSync(realDestination, info.atime, info.mtime);
    }
    // RPM device nodes and sockets are intentionally omitted from the live root.
  }
  // Keep the destination writable while merging children, then restore the
  // directory permissions carried by the RPM. Leaving the temporary 0700
  // bits in place makes programs under paths such as /usr/bin inaccessible
  // to services that drop privileges (including dbus-broker).
  fs.chmodSync(dstDir, sourceDirectoryMode);
}

try { merge(srcRoot, dstRoot); }
catch (error) { console.error(`merge-rpm-tree: ${error.message}`); process.exit(1); }
