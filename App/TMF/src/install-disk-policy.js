// Owner: Time And Time Studio

import fsp from 'node:fs/promises';
import { constants } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { randomUUID } from 'node:crypto';
import { createDiskPolicy, diskPolicyActions, DISK_ACTION_SCRIPTS } from './disk-policy.js';

const target = '/usr/share/polkit-1/actions/studio.timeandtime.tmf.disks.policy';

async function verifiedRoots(requested) {
  if (!requested.length || requested.some((root) => !path.isAbsolute(root))) throw new Error('Specify the absolute TMF bundle folder');
  const roots = await Promise.all(requested.map((root) => fsp.realpath(root)));
  for (const root of roots) {
    for (const name of Object.values(DISK_ACTION_SCRIPTS)) {
      const file = path.join(root, 'src', 'disk-actions', name);
      if (!(await fsp.lstat(file)).isFile()) throw new Error(`Missing disk action: ${name}`);
      await fsp.access(file, constants.X_OK);
    }
  }
  return roots;
}

async function readPolicy() {
  const info = await fsp.lstat(target).catch((error) => error.code === 'ENOENT' ? null : Promise.reject(error));
  if (!info) return '';
  if (!info.isFile()) throw new Error('The disk policy target must be a regular file');
  return fsp.readFile(target, 'utf8');
}

export async function hasDiskPolicy(requested) {
  const roots = await verifiedRoots(requested);
  const installed = await readPolicy();
  return diskPolicyActions(roots).every((action) => installed.includes(action));
}

export async function ensureDiskPolicy(requested) {
  if (process.getuid() !== 0) throw new Error('Administrator authorization is required to install the disk policy');
  const roots = await verifiedRoots(requested);
  const installed = await readPolicy();
  if (diskPolicyActions(roots).every((action) => installed.includes(action))) return false;
  const temporary = `${target}.${randomUUID()}.tmp`;
  try {
    const handle = await fsp.open(temporary, 'wx', 0o644);
    try {
      await handle.writeFile(createDiskPolicy(roots, installed), 'utf8');
      await handle.chmod(0o644);
      await handle.chown(0, 0);
      await handle.sync();
    } finally { await handle.close(); }
    await fsp.rename(temporary, target);
  } finally { await fsp.unlink(temporary).catch((error) => { if (error.code !== 'ENOENT') throw error; }); }
  return true;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try {
    const check = process.argv[2] === '--check';
    const roots = process.argv.slice(check ? 3 : 2);
    if (check) process.exitCode = await hasDiskPolicy(roots) ? 0 : 1;
    else {
      await ensureDiskPolicy(roots);
      console.log('TMF disk authorization messages installed.');
    }
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
}
