// TMSystem — Path Jail & File Operations
// Date: 2026-11-16

import fs from 'node:fs/promises';
import path from 'node:path';
import { AppError } from './errors.js';

export function validateRelativePath(userPath, rootDir = '/') {
  if (typeof userPath !== 'string') {
    throw new AppError(400, 'INVALID_PATH', 'Path must be a string');
  }

  // Reject NUL and control characters (ASCII 0-31)
  if (/[\x00-\x1F]/.test(userPath)) {
    throw new AppError(400, 'INVALID_PATH', 'Path contains invalid characters');
  }

  // Reject backslashes
  if (userPath.includes('\\')) {
    throw new AppError(400, 'INVALID_PATH', 'Backslashes are not permitted in paths');
  }

  let cleaned = userPath;
  if (rootDir !== '/' && (path.isAbsolute(userPath) || userPath.startsWith('/'))) {
    if (userPath.startsWith(rootDir)) {
      cleaned = userPath.slice(rootDir.length);
    } else {
      throw new AppError(400, 'INVALID_PATH', 'Absolute paths are not permitted');
    }
  }

  // Check total length
  if (userPath.length > 1024) {
    throw new AppError(400, 'INVALID_PATH', 'Path exceeds maximum length of 1024 characters');
  }

  const segments = cleaned.split('/').filter(Boolean);
  for (const seg of segments) {
    if (seg === '.' || seg === '..') {
      throw new AppError(400, 'INVALID_PATH', 'Path traversal tokens are not permitted');
    }
    if (seg.length > 255) {
      throw new AppError(400, 'INVALID_PATH', 'Path segment exceeds maximum length of 255 characters');
    }
    if (seg === '.tmsystem-tmp') {
      throw new AppError(400, 'INVALID_PATH', 'Access to reserved staging directory is denied');
    }
  }

  return segments.join('/');
}

export async function resolveSafe(rootDir, userPath, options = {}) {
  const { forbidSymlinkedParent = false, doNotFollowTarget = false } = options;
  const realRoot = await fs.realpath(rootDir);
  const cleanRel = validateRelativePath(userPath || '', realRoot);

  const absTarget = path.join(realRoot, cleanRel);

  // For rename/delete: do not resolve the target entry itself (so symlinks can be renamed/deleted as links)
  if (doNotFollowTarget && cleanRel !== '') {
    const parentTarget = path.dirname(absTarget);
    let cur = parentTarget;
    let deepestExisting = null;

    while (cur.length >= realRoot.length) {
      try {
        await fs.lstat(cur);
        deepestExisting = cur;
        break;
      } catch (err) {
        if (err.code !== 'ENOENT') throw err;
        const parent = path.dirname(cur);
        if (parent === cur) break;
        cur = parent;
      }
    }

    if (!deepestExisting) {
      throw new AppError(400, 'INVALID_PATH', 'Path resolution failed');
    }

    const realDeepest = await fs.realpath(deepestExisting);
    const rootPrefix = realRoot === '/' ? '/' : realRoot + path.sep;
    if (realDeepest !== realRoot && !realDeepest.startsWith(rootPrefix)) {
      throw new AppError(400, 'INVALID_PATH', 'Path escapes root directory');
    }

    return {
      realRoot,
      relPath: cleanRel,
      absPath: absTarget,
    };
  }

  // Find deepest existing ancestor
  let cur = absTarget;
  let deepestExisting = null;

  while (cur.length >= realRoot.length) {
    try {
      const st = await fs.lstat(cur);
      deepestExisting = cur;

      if (forbidSymlinkedParent && st.isSymbolicLink() && cur !== absTarget) {
        throw new AppError(400, 'INVALID_PATH', 'Parent directory cannot be a symbolic link');
      }
      break;
    } catch (err) {
      if (err.code !== 'ENOENT') throw err;
      const parent = path.dirname(cur);
      if (parent === cur) break;
      cur = parent;
    }
  }

  if (!deepestExisting) {
    throw new AppError(400, 'INVALID_PATH', 'Path resolution failed');
  }

  // Realpath the deepest existing ancestor and assert it stays inside realRoot
  const realDeepest = await fs.realpath(deepestExisting);
  const rootPrefix = realRoot === '/' ? '/' : realRoot + path.sep;
  if (realDeepest !== realRoot && !realDeepest.startsWith(rootPrefix)) {
    throw new AppError(400, 'INVALID_PATH', 'Path escapes root directory');
  }

  return {
    realRoot,
    relPath: cleanRel,
    absPath: absTarget,
  };
}

export async function listDir(rootDir, userPath = '') {
  const { absPath, relPath } = await resolveSafe(rootDir, userPath);

  let stat;
  try {
    stat = await fs.stat(absPath);
  } catch (err) {
    if (err.code === 'ENOENT') {
      throw new AppError(404, 'NOT_FOUND', `Directory '${userPath}' not found`);
    }
    if (err.code === 'EACCES') {
      throw new AppError(403, 'PERMISSION_DENIED', `Permission denied accessing '${userPath}'`);
    }
    throw err;
  }

  if (!stat.isDirectory()) {
    throw new AppError(400, 'NOT_A_DIRECTORY', `Path '${userPath}' is not a directory`);
  }

  let dirents;
  try {
    dirents = await fs.readdir(absPath, { withFileTypes: true });
  } catch (err) {
    if (err.code === 'EACCES') {
      throw new AppError(403, 'PERMISSION_DENIED', `Permission denied reading directory '${userPath}'`);
    }
    throw err;
  }
  const rawEntries = [];

  for (const dirent of dirents) {
    if (dirent.name === '.tmsystem-tmp') continue;

    let type = 'other';
    let isSymlink = false;
    if (dirent.isDirectory()) type = 'dir';
    else if (dirent.isFile()) type = 'file';
    else if (dirent.isSymbolicLink()) {
      isSymlink = true;
      type = 'symlink';
    }

    const entryAbs = path.join(absPath, dirent.name);
    let size = null;
    let mtime = null;

    try {
      const entryStat = await fs.lstat(entryAbs);
      mtime = entryStat.mtime.toISOString();

      if (isSymlink) {
        try {
          const targetStat = await fs.stat(entryAbs);
          if (targetStat.isDirectory()) {
            type = 'dir';
          } else if (targetStat.isFile()) {
            type = 'file';
            size = targetStat.size;
          }
        } catch {
          // If broken or unresolvable, keep type as 'symlink'
        }
      } else if (type === 'file') {
        size = entryStat.size;
      }
    } catch {
      // If inaccessible, keep defaults
    }

    rawEntries.push({
      name: dirent.name,
      type,
      isSymlink,
      size,
      mtime,
    });
  }

  // Sort folders first, then natural order
  rawEntries.sort((a, b) => {
    if (a.type === 'dir' && b.type !== 'dir') return -1;
    if (a.type !== 'dir' && b.type === 'dir') return 1;
    return a.name.localeCompare(b.name, undefined, { numeric: true, sensitivity: 'base' });
  });

  const limit = 5000;
  const truncated = rawEntries.length > limit;
  const entries = truncated ? rawEntries.slice(0, limit) : rawEntries;

  let parent = null;
  if (relPath) {
    const parentDir = path.dirname(relPath).replace(/\\/g, '/');
    parent = parentDir === '.' ? '' : parentDir;
  }

  return {
    path: relPath,
    parent,
    entries,
    truncated,
  };
}

export function validateEntryName(name) {
  if (typeof name !== 'string' || name.length === 0 || name.length > 255) {
    throw new AppError(400, 'INVALID_NAME', 'Entry name must be between 1 and 255 characters');
  }

  if (/[\x00-\x1F]/.test(name)) {
    throw new AppError(400, 'INVALID_NAME', 'Entry name contains invalid control characters');
  }

  if (name.includes('/') || name.includes('\\')) {
    throw new AppError(400, 'INVALID_NAME', 'Entry name cannot contain path separators');
  }

  if (name === '.' || name === '..') {
    throw new AppError(400, 'INVALID_NAME', 'Entry name cannot be "." or ".."');
  }

  if (name === '.tmsystem-tmp') {
    throw new AppError(400, 'INVALID_NAME', 'Entry name cannot use the reserved staging name');
  }

  return name;
}

export async function renameEntry(rootDir, userPath, newName, audit = null, ip = '') {
  if (!userPath || userPath.trim() === '') {
    throw new AppError(400, 'INVALID_PATH', 'Cannot rename root directory');
  }

  const cleanNewName = validateEntryName(newName);
  const { absPath, relPath } = await resolveSafe(rootDir, userPath, { doNotFollowTarget: true });

  try {
    await fs.lstat(absPath);
  } catch (err) {
    if (err.code === 'ENOENT') {
      throw new AppError(404, 'NOT_FOUND', `Entry '${userPath}' not found`);
    }
    throw err;
  }

  const parentDirAbs = path.dirname(absPath);
  const targetAbs = path.join(parentDirAbs, cleanNewName);

  // Target must not exist
  try {
    await fs.lstat(targetAbs);
    throw new AppError(409, 'EXISTS', `Target '${cleanNewName}' already exists`);
  } catch (err) {
    if (err instanceof AppError) throw err;
    if (err.code !== 'ENOENT') throw err;
  }

  await fs.rename(absPath, targetAbs);

  const parentRel = path.dirname(relPath).replace(/\\/g, '/');
  const targetRel = parentRel === '.' ? cleanNewName : `${parentRel}/${cleanNewName}`;

  if (audit) {
    audit.log({
      ip,
      action: 'rename',
      target: relPath,
      result: 'ok',
      extra: { newPath: targetRel },
    });
  }

  return { path: targetRel };
}

export async function deleteEntry(rootDir, userPath, audit = null, ip = '') {
  if (!userPath || userPath.trim() === '') {
    throw new AppError(400, 'INVALID_PATH', 'Cannot delete root directory');
  }

  const { absPath, relPath } = await resolveSafe(rootDir, userPath, { doNotFollowTarget: true });

  try {
    await fs.lstat(absPath);
  } catch (err) {
    if (err.code === 'ENOENT') {
      throw new AppError(404, 'NOT_FOUND', `Entry '${userPath}' not found`);
    }
    throw err;
  }

  // lstat ensures we do not follow symlink itself; deleting a symlink removes only the link
  await fs.rm(absPath, { recursive: true, force: false });

  if (audit) {
    audit.log({
      ip,
      action: 'delete',
      target: relPath,
      result: 'ok',
    });
  }

  return { deleted: true };
}

export async function createFile(rootDir, userPath, content = '', audit = null, ip = '') {
  const { absPath, relPath } = await resolveSafe(rootDir, userPath);

  try {
    await fs.lstat(absPath);
    throw new AppError(409, 'EXISTS', `File '${userPath}' already exists`);
  } catch (err) {
    if (err instanceof AppError) throw err;
    if (err.code !== 'ENOENT') throw err;
  }

  await fs.mkdir(path.dirname(absPath), { recursive: true });
  await fs.writeFile(absPath, content, 'utf8');

  if (audit) {
    audit.log({
      ip,
      action: 'create_file',
      target: relPath,
      result: 'ok',
    });
  }

  return { path: relPath };
}

export async function createDirectory(rootDir, userPath, audit = null, ip = '') {
  const { absPath, relPath } = await resolveSafe(rootDir, userPath);

  try {
    await fs.lstat(absPath);
    throw new AppError(409, 'EXISTS', `Directory '${userPath}' already exists`);
  } catch (err) {
    if (err instanceof AppError) throw err;
    if (err.code !== 'ENOENT') throw err;
  }

  await fs.mkdir(absPath, { recursive: true });

  if (audit) {
    audit.log({
      ip,
      action: 'create_dir',
      target: relPath,
      result: 'ok',
    });
  }

  return { path: relPath };
}

export async function getFileContent(rootDir, userPath) {
  const { absPath, relPath } = await resolveSafe(rootDir, userPath);

  const st = await fs.stat(absPath).catch((err) => {
    if (err.code === 'ENOENT') throw new AppError(404, 'NOT_FOUND', `File '${userPath}' not found`);
    if (err.code === 'EACCES') throw new AppError(403, 'PERMISSION_DENIED', `Permission denied accessing '${userPath}'`);
    throw err;
  });

  if (st.isDirectory()) {
    throw new AppError(400, 'INVALID_REQUEST', `Path '${userPath}' is a directory`);
  }

  const content = await fs.readFile(absPath, 'utf8');
  return {
    path: relPath,
    content,
    size: st.size,
    mtime: st.mtime.toISOString(),
  };
}

export async function saveFileContent(rootDir, userPath, content, audit = null, ip = '') {
  const { absPath, relPath } = await resolveSafe(rootDir, userPath);

  await fs.writeFile(absPath, content, 'utf8');

  if (audit) {
    audit.log({
      ip,
      action: 'save_file',
      target: relPath,
      result: 'ok',
    });
  }

  return { path: relPath, saved: true };
}
