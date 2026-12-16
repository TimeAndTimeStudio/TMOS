// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import fsp from 'node:fs/promises';
import path from 'node:path';
import crypto from 'node:crypto';
import { ValidationError } from './errors.js';

export async function pathExists(target) {
  try {
    await fsp.access(target);
    return true;
  } catch {
    return false;
  }
}

export async function ensureDir(dir) {
  await fsp.mkdir(dir, { recursive: true });
  return dir;
}

export async function ensureDirForFile(file) {
  await ensureDir(path.dirname(file));
  return file;
}

function wrapFsError(err, file) {
  if (err && typeof err === 'object' && err.code === 'ENOENT') {
    return new ValidationError(`File not found: ${file}`, {
      code: 'FILE_NOT_FOUND',
      cause: err,
      details: { file },
    });
  }
  return err;
}

export async function writeFileAtomic(file, data, { encoding = 'utf8' } = {}) {
  await ensureDirForFile(file);
  const tmp = `${file}.${process.pid}.${crypto.randomBytes(6).toString('hex')}.tmp`;
  try {
    await fsp.writeFile(tmp, data, encoding);
    await fsp.rename(tmp, file);
  } catch (err) {
    await fsp.rm(tmp, { force: true }).catch(() => {});
    throw wrapFsError(err, file);
  }
  return file;
}

export function resolveWithin(base, target) {
  const baseResolved = path.resolve(base);
  const targetResolved = path.resolve(baseResolved, String(target));
  const relative = path.relative(baseResolved, targetResolved);

  const escapes = relative === '..' || relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative);
  if (escapes) {
    throw new ValidationError(`Path escapes its base directory: ${target}`, {
      code: 'PATH_ESCAPE',
      details: { base: baseResolved, target: String(target) },
    });
  }
  return targetResolved;
}
