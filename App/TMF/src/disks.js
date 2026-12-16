// Owner: Time And Time Studio

import os from 'node:os';
import path from 'node:path';
import fsp from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { ValidationError } from './core/errors.js';
import { DISK_ACTION_SCRIPTS } from './disk-policy.js';

const LSBLK = '/usr/bin/lsblk';
const PKEXEC = '/usr/bin/pkexec';
const HOME = path.resolve(os.homedir());
const FS_FORMATTERS = {
  ext4: ['/usr/sbin/mkfs.ext4', ['-F'], '-L', 16],
  fat32: ['/usr/sbin/mkfs.vfat', ['-F', '32'], '-n', 11],
};
const AUTO_MOUNT_FILESYSTEMS = new Set(['ext2', 'ext3', 'ext4', 'btrfs', 'xfs', 'f2fs', 'vfat', 'fat', 'exfat', 'ntfs', 'ntfs3']);
const MOUNT_UID_GID_FILESYSTEMS = new Set(['vfat', 'fat', 'exfat', 'ntfs', 'ntfs3']);
const MOUNT_ROOT_OWNERSHIP_FILESYSTEMS = new Set(['ext2', 'ext3', 'ext4', 'btrfs', 'xfs', 'f2fs']);
const LABEL_TOOLS = {
  ext2: ['/usr/sbin/e2label', []], ext3: ['/usr/sbin/e2label', []], ext4: ['/usr/sbin/e2label', []],
  vfat: ['/usr/sbin/fatlabel', []], fat: ['/usr/sbin/fatlabel', []],
  exfat: ['/usr/sbin/exfatlabel', []], ntfs: ['/usr/sbin/ntfslabel', []],
};

function run(command, args, { input = null, timeout = 120_000 } = {}) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { stdio: ['pipe', 'pipe', 'pipe'], timeout, env: { ...process.env, LC_ALL: 'C' } });
    let stdout = '';
    let stderr = '';
    child.stdout.setEncoding('utf8').on('data', (chunk) => { stdout += chunk; });
    child.stderr.setEncoding('utf8').on('data', (chunk) => { stderr += chunk; });
    child.once('error', reject);
    child.once('close', (code, signal) => {
      if (code === 0) resolve({ stdout: stdout.trim(), stderr: stderr.trim() });
      else reject(new ValidationError(stderr.trim() || `${path.basename(command)} failed${signal ? ` (${signal})` : ` (${code})`}`));
    });
    if (input === null) child.stdin.end();
    else child.stdin.end(input);
  });
}

function flatten(devices, parent = null, out = []) {
  for (const device of devices ?? []) {
    out.push({ ...device, parentPath: parent?.path ?? null });
    flatten(device.children, device, out);
  }
  return out;
}

async function blockTree() {
  let output;
  try {
    ({ stdout: output } = await run(LSBLK, [
      '--json', '--bytes', '--output',
      'NAME,PATH,TYPE,SIZE,FSTYPE,FSVER,LABEL,UUID,MOUNTPOINTS,PKNAME,MODEL,TRAN,RO,RM,PARTN,PTTYPE',
    ]));
  } catch (error) {
    throw new ValidationError(`Cannot inspect disks with lsblk: ${error.message}`);
  }
  let parsed;
  try { parsed = JSON.parse(output); } catch { throw new ValidationError('lsblk returned invalid data'); }
  const all = flatten(parsed.blockdevices);
  const disks = all.filter((device) => device.type === 'disk' && device.path && !/^\/(dev)\/(loop|ram|zram)/.test(device.path));
  return { all, disks };
}

function cleanDevice(device) {
  return {
    name: device.name,
    path: device.path,
    type: device.type,
    parentPath: device.parentPath,
    size: Number(device.size) || 0,
    fsType: device.fstype ?? '',
    fsVersion: device.fsver ?? '',
    label: device.label ?? '',
    uuid: device.uuid ?? '',
    mountpoints: (device.mountpoints ?? []).filter(Boolean),
    model: device.model ?? '',
    transport: device.tran ?? '',
    removable: device.rm === true || device.rm === 1,
    readOnly: device.ro === true || device.ro === 1,
    partitionNumber: Number(device.partn) || 0,
  };
}

export async function listDisks() {
  const { disks } = await blockTree();
  const fstab = await fsp.readFile('/etc/fstab', 'utf8').catch(() => '');
  return {
    disks: disks.map((disk) => {
      const partitionTable = String(disk.pttype ?? '').toLowerCase();
      const partitions = (disk.children ?? []).map((partition) => ({
        ...cleanDevice(partition),
        autoMount: Boolean(partition.uuid && fstab.includes(`# TMF-AUTOMOUNT=${partition.uuid}`)),
      }));
      return { ...cleanDevice(disk), partitionTable, partitions };
    }),
  };
}

async function getDevice(devicePath, expectedType = null) {
  if (typeof devicePath !== 'string' || !/^\/dev\/[A-Za-z0-9_./+-]+$/.test(devicePath) || devicePath.includes('..')) {
    throw new ValidationError('Invalid disk device path');
  }
  const { all } = await blockTree();
  const device = all.find((entry) => entry.path === devicePath);
  if (!device || (expectedType && device.type !== expectedType)) throw new ValidationError('Disk device is unavailable or has the wrong type');
  if (device.ro === true || device.ro === 1) throw new ValidationError('This disk is read-only');
  return device;
}

function hasMountedChildren(disk, all) {
  const paths = new Set([disk.path]);
  let changed = true;
  while (changed) {
    changed = false;
    for (const device of all) {
      if (device.parentPath && paths.has(device.parentPath) && !paths.has(device.path)) {
        paths.add(device.path);
        changed = true;
      }
    }
  }
  return all.some((device) => paths.has(device.path) && (device.mountpoints ?? []).filter(Boolean).length > 0);
}

async function pathIsMountpoint(value) {
  try {
    const mounts = await fsp.readFile('/proc/self/mountinfo', 'utf8');
    return mounts.split('\n').some((line) => {
      const fields = line.split(' ');
      return fields.length > 4 && fields[4] === value;
    });
  } catch {
    return false;
  }
}

async function mountDirectory(value, home = HOME) {
  if (typeof value !== 'string' || !path.isAbsolute(value) || value.includes('\0')) throw new ValidationError('Choose an absolute mount folder');
  const absolute = path.resolve(value);
  if (absolute === home || !absolute.startsWith(`${home}${path.sep}`)) throw new ValidationError('Mount folders must be inside your home folder');
  let current = home;
  const homeReal = await fsp.realpath(home).catch((error) => {
    throw new ValidationError(`Cannot resolve the home folder: ${error.message}`);
  });
  if (homeReal !== home) throw new ValidationError('Home folder cannot be a symbolic link for mounting');
  const segments = path.relative(home, absolute).split(path.sep).filter(Boolean);
  for (const segment of segments) {
    current = path.join(current, segment);
    let stat = await fsp.lstat(current).catch((error) => error.code === 'ENOENT' ? null : Promise.reject(error));
    if (!stat) {
      await fsp.mkdir(current);
      stat = await fsp.lstat(current);
    }
    if (stat.isSymbolicLink() || !stat.isDirectory()) throw new ValidationError('Mount folder path cannot contain a symbolic link or file');
    if (await fsp.realpath(current) !== current) throw new ValidationError('Mount folder must resolve inside your home folder');
  }
  const real = current;
  // A path that is still a mountpoint belongs to the previous insertion. The
  // worker detaches it before mounting, so it must not be rejected here as a
  // non-empty folder.
  if (await pathIsMountpoint(real))
    return real;
  let entries;
  try {
    entries = await fsp.readdir(real);
  } catch (error) {
    if (['EIO', 'ESTALE', 'ENOTCONN'].includes(error.code)) {
      throw new ValidationError('The mount folder is stale. Unmount the old disk, reconnect it, and try again.');
    }
    throw new ValidationError(`Cannot inspect the mount folder: ${error.message}`);
  }
  if (entries.length) throw new ValidationError('Mount folder must be empty');
  return real;
}

async function requireUnmounted(device) {
  if ((device.mountpoints ?? []).filter(Boolean).length) throw new ValidationError('Unmount this partition before changing it');
}

async function requireGpt(devicePath, { free = false } = {}) {
  const args = ['--machine', '--script', devicePath, 'unit', 'MiB', 'print'];
  if (free) args.push('free');
  const { stdout } = await run('/usr/sbin/parted', args);
  const diskRecord = stdout.split('\n').find((line) => line.startsWith(`${devicePath}:`));
  if (diskRecord?.split(':')[5] !== 'gpt') throw new ValidationError('This disk does not use GPT; reset it to GPT first');
  return stdout;
}

async function settleDevices() {
  try {
    await run('/usr/bin/udevadm', ['settle', '--timeout=15'], { timeout: 20_000 });
  } catch (error) {
    throw new ValidationError(`The disk was changed, but device discovery did not finish. Refresh the disk list before continuing: ${error.message}`);
  }
}

async function configureAutoMount(partition, enabled, mountPath = '', actor = null) {
  const args = [
    enabled ? 'enable' : 'disable', partition.uuid, partition.fstype, mountPath,
    actor?.home ?? HOME, String(actor?.uid ?? process.getuid()), String(actor?.gid ?? process.getgid()),
  ];
  await run(process.execPath, [fileURLToPath(new URL('./disk-actions/fstab-helper.cjs', import.meta.url)), ...args], { timeout: 60_000 });
}

async function callerIdentity() {
  const uid = process.env.PKEXEC_UID;
  if (!/^\d+$/.test(uid ?? '')) throw new ValidationError('The requesting user could not be identified');
  const passwd = await fsp.readFile('/etc/passwd', 'utf8');
  const fields = passwd.split('\n').map((line) => line.split(':')).find((row) => row[2] === uid);
  if (!fields || !path.isAbsolute(fields[5] ?? '') || !/^\d+$/.test(fields[3])) throw new ValidationError('The requesting user has no valid home folder');
  return { uid: Number(uid), gid: Number(fields[3]), home: path.resolve(fields[5]) };
}

async function authorizeDiskAction(body) {
  const script = Object.hasOwn(DISK_ACTION_SCRIPTS, body.action) ? DISK_ACTION_SCRIPTS[body.action] : null;
  if (!script) throw new ValidationError('Unknown disk action');
  const executable = fileURLToPath(new URL(`./disk-actions/${script}`, import.meta.url));
  const { stdout } = await run(PKEXEC, [executable], { input: JSON.stringify(body), timeout: 600_000 });
  try { return JSON.parse(stdout); }
  catch { throw new ValidationError('The disk worker returned an invalid response'); }
}

async function validatePartitionAction(body) {
  if (!['reset-disk', 'create-partition'].includes(body?.action)) throw new ValidationError('Unknown partition action');
  const disk = await getDevice(body.device, 'disk');
  const { all } = await blockTree();
  if (hasMountedChildren(disk, all)) throw new ValidationError('Unmount every partition on this disk before changing its partitions');
  if (body.action === 'create-partition' && body.sizeGiB !== '' && body.sizeGiB !== undefined) {
    const size = Number(body.sizeGiB);
    if (!Number.isFinite(size) || size <= 0) throw new ValidationError('Partition size must be a positive number of GiB');
  }
  return disk;
}

// Called only by the short-lived authorized worker, never by an HTTP route.
export async function performPartitionAction(body) {
  if (process.getuid() !== 0) throw new ValidationError('Administrator authorization is required');
  const disk = await validatePartitionAction(body);
  const action = body.action;
  const devicePath = body.device;
  if (action === 'reset-disk') {
    const fstab = await fsp.readFile('/etc/fstab', 'utf8').catch(() => '');
    for (const partition of disk.children ?? []) {
      if (partition.uuid && fstab.includes(`# TMF-AUTOMOUNT=${partition.uuid}`)) {
        await configureAutoMount(partition, false);
      }
      await run('/usr/sbin/wipefs', ['--all', '--force', partition.path], { timeout: 60_000 });
    }
    await run('/usr/sbin/wipefs', ['--all', '--force', devicePath], { timeout: 60_000 });
    await run('/usr/sbin/parted', ['--script', '--align', 'optimal', devicePath, 'mklabel', 'gpt'], { timeout: 60_000 });
    await settleDevices();
    return { ok: true, table: 'gpt' };
  }
  if (action === 'create-partition') {
    const stdout = await requireGpt(devicePath, { free: true });
    const diskMiB = Number(disk.size) / (1024 * 1024);
    // parted reports the trailing free area up to the end of the device. Keep
    // one MiB for the backup GPT header so mkpart never runs past the device.
    const usableEndMiB = Math.max(1, Math.floor(diskMiB - 1));
    const freeChunks = [...stdout.matchAll(/^\d+:([\d.]+)MiB:([\d.]+)MiB:[\d.]+MiB:free;/gm)]
      .map((match) => ({
        startMiB: Math.ceil(Number(match[1])),
        endMiB: Math.min(Math.floor(Number(match[2])), usableEndMiB),
      }))
      .filter((chunk) => chunk.endMiB > chunk.startMiB);
    if (freeChunks.length === 0) throw new ValidationError('There is no free space left on this disk');
    // Freed space from a deleted partition can sit between two partitions, so
    // pick the largest gap instead of assuming free space starts after the
    // last partition.
    freeChunks.sort((a, b) => (b.endMiB - b.startMiB) - (a.endMiB - a.startMiB));
    const chunk = freeChunks[0];
    const requestedGiB = body?.sizeGiB === '' || body?.sizeGiB === undefined ? null : Number(body.sizeGiB);
    if (requestedGiB !== null && (!Number.isFinite(requestedGiB) || requestedGiB <= 0)) throw new ValidationError('Partition size must be a positive number of GiB');
    const availableMiB = chunk.endMiB - chunk.startMiB;
    let endMiB = chunk.endMiB;
    if (requestedGiB !== null) {
      const neededMiB = Math.ceil(requestedGiB * 1024);
      if (neededMiB > availableMiB) {
        throw new ValidationError(`There is not enough free space for that partition size; the largest free area is ${(availableMiB / 1024).toFixed(1)} GiB`);
      }
      endMiB = chunk.startMiB + neededMiB;
    }
    await run('/usr/sbin/parted', ['--script', '--align', 'optimal', devicePath, 'unit', 'MiB', 'mkpart', 'primary', `${chunk.startMiB}MiB`, `${endMiB}MiB`], { timeout: 60_000 });
    await settleDevices();
    return { ok: true };
  }
}

export async function performDiskAction(body) {
  return performAction(body, false);
}

export async function performAuthorizedDiskAction(body) {
  if (process.getuid() !== 0) throw new ValidationError('Administrator authorization is required');
  return performAction(body, true);
}

async function performAction(body, authorized) {
  const action = body?.action;
  const devicePath = body?.device;
  if (action === 'reset-disk' || action === 'create-partition') {
    if (authorized) return performPartitionAction(body);
    await validatePartitionAction(body);
    const payload = { action, device: devicePath, sizeGiB: body.sizeGiB };
    return authorizeDiskAction(payload);
  }
  if (action === 'mount') {
    const partition = await getDevice(devicePath, 'part');
    if (!partition.fstype) throw new ValidationError('Format this partition before mounting it');
    if ((partition.mountpoints ?? []).filter(Boolean).length) throw new ValidationError('This partition is already mounted');
    const actor = authorized ? await callerIdentity() : null;
    const target = await mountDirectory(body.mountPath, actor?.home);
    if (!authorized) return authorizeDiskAction({ action, device: devicePath, mountPath: target });
    // Reusing a path from a removed disk can leave a stale mount behind.
    // Detach it before mounting the reinserted filesystem.
    if (await pathIsMountpoint(target)) {
      try {
        await run('/usr/bin/umount', ['-l', '--', target], { timeout: 30_000 });
      } catch {
        // A stale mount may already be unreachable; continue and let mount
        // report the concrete error if the path is still busy.
      }
    }
    const fsType = String(partition.fstype).toLowerCase();
    const mountArgs = MOUNT_UID_GID_FILESYSTEMS.has(fsType)
      ? ['-o', `uid=${actor.uid},gid=${actor.gid},umask=0022`, '--', devicePath, target]
      : ['--', devicePath, target];
    await run('/usr/bin/mount', mountArgs, { timeout: 30_000 });
    if (MOUNT_ROOT_OWNERSHIP_FILESYSTEMS.has(fsType)) {
      try {
        // Linux filesystems store owner IDs on disk. Assign the mounted root
        // directory to the requesting user so they can create files there;
        // preserve ownership of existing files and directories inside it.
        await run('/usr/bin/chown', ['--no-dereference', '--', `${actor.uid}:${actor.gid}`, target], { timeout: 30_000 });
      } catch (error) {
        let cleanup = '';
        try { await run('/usr/bin/umount', ['--', target], { timeout: 30_000 }); }
        catch (unmountError) { cleanup = `; unmount also failed: ${unmountError.message}`; }
        throw new ValidationError(`Mounted the partition, but could not assign its root folder to the user: ${error.message}${cleanup}`);
      }
    }
    return { ok: true, mountPath: target };
  }
  if (action === 'unmount') {
    const partition = await getDevice(devicePath, 'part');
    const mountpoint = (partition.mountpoints ?? []).filter(Boolean)[0];
    if (!mountpoint) throw new ValidationError('This partition is not mounted');
    if (!authorized) return authorizeDiskAction({ action, device: devicePath });
    await run('/usr/bin/umount', ['--', mountpoint], { timeout: 30_000 });
    return { ok: true };
  }
  if (action === 'delete-partition') {
    const partition = await getDevice(devicePath, 'part');
    await requireUnmounted(partition);
    const parent = await getDevice(`/dev/${partition.pkname}`, 'disk');
    const { all } = await blockTree();
    if (hasMountedChildren(parent, all)) throw new ValidationError('Unmount every partition on this disk before changing its partitions');
    if (!authorized) return authorizeDiskAction({ action, device: devicePath });
    await requireGpt(parent.path);
    const fstab = await fsp.readFile('/etc/fstab', 'utf8').catch(() => '');
    if (partition.uuid && fstab.includes(`# TMF-AUTOMOUNT=${partition.uuid}`)) await configureAutoMount(partition, false);
    await run('/usr/sbin/parted', ['--script', parent.path, 'rm', String(partition.partn)], { timeout: 60_000 });
    await settleDevices();
    return { ok: true };
  }
  if (action === 'format') {
    const partition = await getDevice(devicePath, 'part');
    await requireUnmounted(partition);
    const format = Object.hasOwn(FS_FORMATTERS, body?.fsType) ? FS_FORMATTERS[body.fsType] : null;
    if (!format) throw new ValidationError('Unsupported filesystem format');
    if (!authorized) return authorizeDiskAction({ action, device: devicePath, fsType: body.fsType, label: body.label });
    const fstab = await fsp.readFile('/etc/fstab', 'utf8').catch(() => '');
    if (partition.uuid && fstab.includes(`# TMF-AUTOMOUNT=${partition.uuid}`)) await configureAutoMount(partition, false);
    const label = String(body.label ?? '').slice(0, format[3]);
    const labelArgs = label ? [format[2], label] : [];
    await run(format[0], [...format[1], ...labelArgs, devicePath], { timeout: 300_000 });
    return { ok: true };
  }
  if (action === 'rename') {
    const partition = await getDevice(devicePath, 'part');
    await requireUnmounted(partition);
    const tool = LABEL_TOOLS[String(partition.fstype ?? '').toLowerCase()];
    if (!tool) throw new ValidationError(`Renaming the ${partition.fstype || 'unknown'} filesystem is not supported`);
    const label = String(body?.label ?? '').trim();
    if (!label || label.length > 16 || /[\0\n\r]/.test(label)) throw new ValidationError('Disk label must be between 1 and 16 characters');
    if (!authorized) return authorizeDiskAction({ action, device: devicePath, label });
    await run(tool[0], [...tool[1], devicePath, label], { timeout: 60_000 });
    return { ok: true };
  }
  if (action === 'auto-mount-partition') {
    const partition = await getDevice(devicePath, 'part');
    if (!partition.uuid || !partition.fstype) throw new ValidationError('This partition needs a filesystem and UUID before auto-mount can be configured');
    if (!AUTO_MOUNT_FILESYSTEMS.has(String(partition.fstype).toLowerCase())) throw new ValidationError(`Auto mount is not supported for ${partition.fstype}`);
    if ((partition.mountpoints ?? []).some((mountpoint) => mountpoint === '/' || mountpoint === '/boot' || mountpoint === '/boot/efi')) {
      throw new ValidationError('Auto mount cannot be configured for a system partition');
    }
    if (body?.enabled !== true && body?.enabled !== false) throw new ValidationError('enabled must be true or false');
    const actor = authorized ? await callerIdentity() : null;
    const mountPath = body.enabled ? await mountDirectory(body.mountPath, actor?.home) : '';
    if (!authorized) return authorizeDiskAction({ action, device: devicePath, enabled: body.enabled, mountPath });
    await configureAutoMount(partition, body.enabled, mountPath, actor);
    return { ok: true, enabled: body.enabled, mountPath: mountPath || null };
  }
  throw new ValidationError('Unknown disk action');
}
