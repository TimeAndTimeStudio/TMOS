// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import fsp from 'node:fs/promises';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';

const MY_UID = process.getuid?.() ?? -1;

// แปลง uid → username — อ่าน /etc/passwd ครั้งเดียวแล้ว cache
let uidNameMap = null;
function loadUidNames() {
  if (uidNameMap) return uidNameMap;
  uidNameMap = new Map();
  try {
    const content = fs.readFileSync('/etc/passwd', 'utf8');
    for (const line of content.split('\n')) {
      const parts = line.split(':');
      if (parts.length >= 3) {
        uidNameMap.set(Number(parts[2]), parts[0]);
      }
    }
  } catch { /* ignore */ }
  return uidNameMap;
}

function uidToName(uid) {
  if (uid == null) return null;
  if (uid === MY_UID) return os.userInfo().username;
  return loadUidNames().get(uid) ?? String(uid);
}

// ตรวจ ownership — ถ้าเป็น symlink ให้ follow ไปดู target ด้วย
async function checkOwned(fullPath, lstat) {
  if (lstat?.uid === MY_UID) return true;
  if (lstat?.isSymbolicLink()) {
    try {
      const real = await fsp.stat(fullPath);
      if (real.uid === MY_UID) return true;
    } catch { /* broken symlink */ }
  }
  return false;
}

const IMAGE_EXT = new Set([
  '.png', '.jpg', '.jpeg', '.gif', '.webp', '.bmp', '.svg', '.avif', '.ico', '.nef',
]);

const VIDEO_EXT = new Set([
  '.mp4', '.webm', '.mkv', '.mov', '.avi', '.m4v', '.ogv', '.ts', '.mts', '.m2ts',
]);

const AUDIO_EXT = new Set([
  '.mp3', '.ogg', '.wav', '.flac', '.m4a', '.aac', '.opus', '.wma', '.aiff', '.mid', '.midi',
]);

const TEXT_EXT = new Set([
  '.txt', '.md', '.markdown', '.json', '.js', '.mjs', '.cjs', '.ts', '.tsx', '.jsx',
  '.css', '.scss', '.less', '.html', '.htm', '.xml', '.yml', '.yaml', '.toml',
  '.ini', '.conf', '.cfg', '.env', '.sh', '.bash', '.zsh', '.fish', '.py',
  '.rb', '.go', '.rs', '.java', '.kt', '.c', '.h', '.cpp', '.hpp', '.cc',
  '.cs', '.php', '.pl', '.lua', '.r', '.sql', '.log', '.csv', '.tsv',
  '.properties', '.gitignore', '.gitattributes', '.editorconfig', '.dockerfile',
  '.vim', '.el', '.clj', '.hs', '.ml', '.swift', '.scala', '.dart', '.ex',
  '.exs', '.erl', '.hrl', '.zig', '.nim', '.v', '.tex', '.rst', '.adoc',
  '.org', '.nix', '.makefile', '.cmake', '.gradle', '.bat', '.ps1', '.diff',
  '.patch', '.lock', '.svg',
]);

export function fileKind(name, isDirectory) {
  if (isDirectory) return 'dir';
  const ext = path.extname(name).toLowerCase();
  if (IMAGE_EXT.has(ext)) return 'image';
  if (VIDEO_EXT.has(ext)) return 'video';
  if (AUDIO_EXT.has(ext)) return 'audio';
  if (TEXT_EXT.has(ext)) return 'text';
  return 'other';
}

function formatSize(bytes) {
  if (bytes == null) return null;
  if (bytes < 1024) return `${bytes} B`;
  const units = ['KB', 'MB', 'GB', 'TB'];
  let value = bytes;
  let unit = -1;
  do {
    value /= 1024;
    unit += 1;
  } while (value >= 1024 && unit < units.length - 1);
  return `${value >= 100 ? Math.round(value) : value.toFixed(1)} ${units[unit]}`;
}

// list โฟลเดอร์ — คืน entries เรียง dir ก่อน แล้วตามชื่อ (case-insensitive)
// entry ที่ stat ไม่ได้ (permission/broken symlink) จะข้าม ไม่ทำให้ทั้ง list พัง
export async function listDirectory(dirPath) {
  const resolved = path.resolve(dirPath);
  const dirents = await fsp.readdir(resolved, { withFileTypes: true });
  const entries = [];

  // Bound the number of concurrent metadata calls while avoiding a serial
  // lstat/stat round-trip for every item in large folders.
  for (let offset = 0; offset < dirents.length; offset += 64) {
    const batch = await Promise.all(dirents.slice(offset, offset + 64).map(async (dirent) => {
      const full = path.join(resolved, dirent.name);
      let stat = null;
      try {
        stat = await fsp.lstat(full);
      } catch {
        // ข้าม entry ที่ stat ไม่ได้
      }

      // Symlinks are described by their target so that links to folders open
      // as folders and links to files report the real size/kind. Broken links
      // keep the lstat data and stay listable instead of failing the whole
      // listing.
      const isSymlink = dirent.isSymbolicLink();
      let targetStat = null;
      let linkTarget = null;
      let broken = false;
      if (isSymlink) {
        try {
          targetStat = await fsp.stat(full);
          linkTarget = await fsp.realpath(full);
        } catch {
          broken = true;
        }
      }
      const effectiveStat = targetStat ?? stat;
      const isDir = effectiveStat?.isDirectory() ?? false;
      const kindName = isSymlink && linkTarget && !broken
        ? path.basename(linkTarget)
        : dirent.name;
      const kind = fileKind(kindName, isDir);
      const isScript = !isDir && !isSymlink && /\.sh$/i.test(dirent.name);
      const isExecutable = !isDir && !isSymlink && Boolean(stat?.isFile() && (stat.mode & 0o111));
      const uid = stat?.uid ?? null;
      const owned = await checkOwned(full, stat);
      const owner = uidToName(uid);
      const birthtimeMs = effectiveStat
        ? (effectiveStat.birthtimeMs > 0 ? effectiveStat.birthtimeMs : (effectiveStat.ctimeMs || effectiveStat.mtimeMs))
        : null;

      return {
        name: dirent.name,
        path: full,
        kind,
        isDir,
        isSymlink,
        linkTarget,
        broken,
        isScript,
        isExecutable,
        canRun: isScript || isExecutable,
        mode: stat?.mode ?? null,
        size: effectiveStat && !isDir ? effectiveStat.size : null,
        sizeText: effectiveStat && !isDir ? formatSize(effectiveStat.size) : null,
        birthtimeMs,
        birthtime: birthtimeMs == null ? null : new Date(birthtimeMs).toISOString(),
        mtimeMs: effectiveStat?.mtimeMs ?? null,
        mtime: effectiveStat ? new Date(effectiveStat.mtimeMs).toISOString() : null,
        uid,
        owner,
        owned,
      };
    }));
    entries.push(...batch);
  }

  entries.sort((a, b) => {
    if (a.isDir !== b.isDir) return a.isDir ? -1 : 1;
    return a.name.localeCompare(b.name, undefined, { sensitivity: 'base', numeric: true });
  });

  const rootStat = await fsp.stat(resolved).catch(() => null);
  return {
    path: resolved,
    parent: path.dirname(resolved) === resolved ? null : path.dirname(resolved),
    isDir: rootStat?.isDirectory() ?? true,
    entries,
    home: os.homedir(),
    count: entries.length,
  };
}

// Recursive, name/path search scoped to the selected directory. Symlinks are
// returned as matches but are never traversed, preventing loops outside root.
export async function searchDirectory(dirPath, query, { limit = 3000, maxDepth = 64 } = {}) {
  const root = path.resolve(dirPath);
  const needle = String(query ?? '').trim().toLocaleLowerCase();
  if (!needle) return { path: root, entries: [], truncated: false };
  const pending = [{ path: root, depth: 0 }];
  const matches = [];
  while (pending.length && matches.length < limit) {
    const current = pending.pop();
    let listing;
    try { listing = await listDirectory(current.path); }
    catch { continue; }
    for (const entry of listing.entries) {
      const relativePath = path.relative(root, entry.path);
      if (`${entry.name}\n${relativePath}`.toLocaleLowerCase().includes(needle)) {
        matches.push({ ...entry, relativePath });
        if (matches.length >= limit) break;
      }
      if (entry.isDir && !entry.isSymlink && current.depth < maxDepth) {
        pending.push({ path: entry.path, depth: current.depth + 1 });
      }
    }
  }
  return { path: root, entries: matches, truncated: pending.length > 0 || matches.length >= limit };
}

export async function measureDirectorySize(dirPath) {
  const root = path.resolve(dirPath);
  const rootStat = await fsp.stat(root);
  if (!rootStat.isDirectory()) throw new TypeError(`Not a directory: ${root}`);
  let total = 0;
  let fileCount = 0;
  let complete = true;
  const pending = [root];
  while (pending.length) {
    const batch = pending.splice(0, 4);
    const discovered = await Promise.all(batch.map(async (directory) => {
      let dirents;
      try { dirents = await fsp.readdir(directory, { withFileTypes: true }); }
      catch { complete = false; return []; }
      const subdirectories = [];
      const files = [];
      for (const item of dirents) {
        const full = path.join(directory, item.name);
        if (item.isDirectory()) subdirectories.push(full);
        else if (item.isFile() || item.isSymbolicLink()) files.push(full);
      }
      // Stat in bounded parallel batches instead of one file at a time.
      for (let offset = 0; offset < files.length; offset += 64) {
        const stats = await Promise.all(files.slice(offset, offset + 64).map(async (file) => {
          try { return await fsp.stat(file); }
          catch { complete = false; return null; }
        }));
        for (const stat of stats) {
          if (stat?.isFile()) {
            total += stat.size;
            fileCount += 1;
          }
        }
      }
      return subdirectories;
    }));
    pending.push(...discovered.flat());
  }
  return { path: root, size: total, fileCount, complete };
}

// ใช้ตอนเปิด viewer — คืน kind + metadata ของไฟล์เดียว
export async function statEntry(filePath) {
  const resolved = path.resolve(filePath);
  const lstat = await fsp.lstat(resolved);
  const isSymlink = lstat.isSymbolicLink();
  let stat = lstat;
  let linkTarget = null;
  let broken = false;
  if (isSymlink) {
    try {
      stat = await fsp.stat(resolved);
      linkTarget = await fsp.realpath(resolved);
    } catch {
      // broken symlink: keep the link's own metadata
      broken = true;
    }
  }
  const isDir = stat.isDirectory();
  const kindName = isSymlink && linkTarget && !broken
    ? path.basename(linkTarget)
    : path.basename(resolved);
  const owned = await checkOwned(resolved, lstat);
  const birthtimeMs = stat.birthtimeMs > 0 ? stat.birthtimeMs : (stat.ctimeMs || stat.mtimeMs);
  return {
    path: resolved,
    name: path.basename(resolved),
    kind: fileKind(kindName, isDir),
    isDir,
    isSymlink,
    linkTarget,
    broken,
    size: stat.size,
    sizeText: formatSize(stat.size),
    birthtimeMs,
    birthtime: new Date(birthtimeMs).toISOString(),
    mtimeMs: stat.mtimeMs,
    mtime: new Date(stat.mtimeMs).toISOString(),
    uid: lstat.uid,
    owner: uidToName(lstat.uid),
    owned,
  };
}
