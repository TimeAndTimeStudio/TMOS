#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const LSBLK = '/usr/bin/lsblk';
const PARTED = '/usr/sbin/parted';
const WIPEFS = '/usr/sbin/wipefs';
const UDEVADM = '/usr/bin/udevadm';
const MOUNT = '/usr/bin/mount';
const UMOUNT = '/usr/bin/umount';
const SYSTEMCTL = '/usr/bin/systemctl';

const SYSTEM_MOUNTPOINTS = new Set([
  '/',
  '/boot',
  '/boot/efi',
  '/var',
  '/usr',
  '/etc',
  '[SWAP]',
]);

const FS_FORMATTERS = {
  ext4: ['/usr/sbin/mkfs.ext4', ['-F'], '-L', 16],
  fat32: ['/usr/sbin/mkfs.vfat', ['-F', '32'], '-n', 11],
  exfat: ['/usr/sbin/mkfs.exfat', [], '-L', 15],
};

const LABEL_TOOLS = {
  ext2: ['/usr/sbin/e2label', []],
  ext3: ['/usr/sbin/e2label', []],
  ext4: ['/usr/sbin/e2label', []],
  vfat: ['/usr/sbin/fatlabel', []],
  fat: ['/usr/sbin/fatlabel', []],
  exfat: ['/usr/sbin/exfatlabel', []],
};

const MOUNT_UID_GID_FS = new Set(['vfat', 'fat', 'exfat', 'ntfs', 'ntfs3']);
const MOUNT_CHOWN_FS = new Set(['ext2', 'ext3', 'ext4', 'btrfs', 'xfs', 'f2fs']);

function fail(msg) {
  process.stderr.write(`${msg}\n`);
  process.exit(1);
}

function execOrFail(cmd, args, timeout = 120_000) {
  const r = spawnSync(cmd, args, { encoding: 'utf8', timeout });
  if (r.error) fail(`${cmd}: ${r.error.message}`);
  if (r.status !== 0) fail((r.stderr || r.stdout || `${cmd} exited ${r.status}`).trim());
  return r.stdout;
}

function flatten(nodes, parentPath = null, out = []) {
  for (const n of nodes || []) {
    out.push({ ...n, parentPath });
    if (Array.isArray(n.children)) flatten(n.children, n.path || parentPath, out);
  }
  return out;
}

function getBlockTree() {
  const out = execOrFail(LSBLK, [
    '--json', '--bytes', '--output',
    'NAME,PATH,TYPE,SIZE,FSTYPE,LABEL,UUID,MOUNTPOINTS,PKNAME,RO,PARTN,PTTYPE',
  ]);
  const parsed = JSON.parse(out);
  return flatten(parsed.blockdevices);
}

function getRootDisk(dev, all) {
  let cur = dev;
  while (cur && cur.parentPath) {
    const parent = all.find((d) => d.path === cur.parentPath);
    if (!parent) break;
    cur = parent;
  }
  return cur;
}

function assertNotSystemDisk(devicePath, all) {
  const dev = all.find((d) => d.path === devicePath);
  if (!dev) fail(`Device not found: ${devicePath}`);
  if (dev.ro === true || dev.ro === 1) fail('Device is read-only');
  const rootDisk = getRootDisk(dev, all);
  if (!rootDisk || /^\/dev\/(loop|ram|zram|sr)/.test(rootDisk.path)) {
    fail('Unsupported virtual or optical device');
  }
  const paths = new Set([rootDisk.path]);
  let changed = true;
  while (changed) {
    changed = false;
    for (const d of all) {
      if (d.parentPath && paths.has(d.parentPath) && !paths.has(d.path)) {
        paths.add(d.path);
        changed = true;
      }
    }
  }
  for (const d of all) {
    if (!paths.has(d.path)) continue;
    for (const mp of (d.mountpoints || []).filter(Boolean)) {
      if (SYSTEM_MOUNTPOINTS.has(mp)) {
        fail('Refusing to modify system disk');
      }
    }
  }
  return { dev, rootDisk, subtree: all.filter((d) => paths.has(d.path)) };
}

function updateFstab(action, uuid, fsType, mountpoint, uid, gid, dataDir) {
  if (!/^[A-Fa-f0-9-]{8,64}$/.test(uuid || '')) fail('Invalid filesystem UUID');
  const fstab = '/etc/fstab';
  if (fs.lstatSync(fstab).isSymbolicLink()) fail('/etc/fstab must not be a symlink');
  const original = fs.statSync(fstab);
  let lines = fs.readFileSync(fstab, 'utf8').split(/(?<=\n)/);
  const marker = `# TMSYSTEM-AUTOMOUNT=${uuid}`;
  if (action === 'enable' && lines.some((l) => l.trimStart().startsWith(`UUID=${uuid}`) && !l.includes(marker))) {
    fail('This UUID already has a system mount entry in /etc/fstab');
  }
  lines = lines.filter((l) => !l.includes(marker));
  if (action === 'enable') {
    const baseReal = fs.realpathSync(dataDir);
    const mpReal = fs.realpathSync(mountpoint);
    if (!mpReal.startsWith(`${baseReal.replace(/\/$/, '')}/`) || !fs.statSync(mpReal).isDirectory()) {
      fail('Mount folder must be a directory inside TMSystem data directory');
    }
    const escape = (v) => v.replaceAll('\\', '\\134').replaceAll(' ', '\\040').replaceAll('\t', '\\011');
    const opts = ['defaults', 'nofail', 'x-systemd.device-timeout=10s'];
    if (MOUNT_UID_GID_FS.has(fsType)) opts.push(`uid=${uid}`, `gid=${gid}`, 'umask=0022');
    lines.push(`UUID=${uuid} ${escape(mpReal)} auto ${opts.join(',')} 0 0 ${marker}\n`);
  }
  const tmpDir = fs.mkdtempSync('/etc/.tmsystem-fstab-');
  const tmpFile = path.join(tmpDir, 'fstab');
  try {
    const fd = fs.openSync(tmpFile, 'wx', original.mode & 0o7777);
    try { fs.writeFileSync(fd, lines.join('')); fs.fsyncSync(fd); }
    finally { fs.closeSync(fd); }
    fs.chmodSync(tmpFile, original.mode & 0o7777);
    fs.chownSync(tmpFile, original.uid, original.gid);
    fs.renameSync(tmpFile, fstab);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
  execOrFail(SYSTEMCTL, ['daemon-reload'], 30_000);
}

function validateMountPath(mountPath, dataDir, createDir = true) {
  if (typeof mountPath !== 'string' || !path.isAbsolute(mountPath) || mountPath.includes('\0')) {
    fail('Mount path must be an absolute path');
  }
  const baseReal = fs.realpathSync(dataDir);
  const resolved = path.resolve(mountPath);
  if (!resolved.startsWith(`${baseReal.replace(/\/$/, '')}/`)) {
    fail(`Mount path must be inside ${baseReal}`);
  }
  if (!fs.existsSync(resolved)) {
    if (!createDir) fail('Mount directory does not exist');
    fs.mkdirSync(resolved, { recursive: true });
  }
  if (!fs.statSync(resolved).isDirectory()) fail('Mount path is not a directory');
  return fs.realpathSync(resolved);
}

function sanitizeLabel(label, maxLen) {
  if (!label) return '';
  const clean = String(label).trim().replace(/[^A-Za-z0-9._ -]/g, '');
  return clean.slice(0, maxLen);
}

function main() {
  const raw = fs.readFileSync(0, 'utf8');
  let req;
  try { req = JSON.parse(raw); } catch { fail('Invalid JSON input'); }

  const { action, device, dataDir, uid, gid } = req;
  if (!/^\/dev\/[A-Za-z0-9_./+-]+$/.test(device || '') || device.includes('..')) {
    fail('Invalid device path');
  }

  const all = getBlockTree();
  const { dev, rootDisk, subtree } = assertNotSystemDisk(device, all);

  if (action === 'mount') {
    if (dev.type !== 'part') fail('Select a partition to mount');
    if (!dev.fstype) fail('Format this partition before mounting');
    if ((dev.mountpoints || []).filter(Boolean).length > 0) fail('Partition is already mounted');
    const target = validateMountPath(req.mountPath, dataDir, true);
    const args = [];
    if (MOUNT_UID_GID_FS.has(dev.fstype)) {
      args.push('-o', `uid=${uid},gid=${gid},umask=0022`);
    }
    args.push(dev.path, target);
    execOrFail(MOUNT, args, 30_000);
    if (MOUNT_CHOWN_FS.has(dev.fstype)) {
      try { fs.chownSync(target, Number(uid), Number(gid)); } catch {}
    }
    process.stdout.write(JSON.stringify({ ok: true, message: `Mounted ${dev.path} at ${target}`, mountpoint: target }));
    return;
  }

  if (action === 'unmount') {
    if (dev.type !== 'part') fail('Select a partition to unmount');
    const mps = (dev.mountpoints || []).filter(Boolean);
    if (mps.length === 0) fail('Partition is not mounted');
    for (const mp of mps) execOrFail(UMOUNT, [mp], 30_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Unmounted ${dev.path}` }));
    return;
  }

  if (action === 'auto-mount-partition') {
    if (dev.type !== 'part') fail('Select a partition');
    if (!dev.uuid || !dev.fstype) fail('Partition must be formatted and have a UUID');
    const enabled = Boolean(req.enabled);
    if (enabled) {
      const mps = (dev.mountpoints || []).filter(Boolean);
      const target = mps[0] || validateMountPath(req.mountPath, dataDir, true);
      updateFstab('enable', dev.uuid, dev.fstype, target, uid, gid, dataDir);
      process.stdout.write(JSON.stringify({ ok: true, message: `Enabled auto-mount for ${dev.path} at ${target}` }));
    } else {
      updateFstab('disable', dev.uuid, dev.fstype, '', uid, gid, dataDir);
      process.stdout.write(JSON.stringify({ ok: true, message: `Disabled auto-mount for ${dev.path}` }));
    }
    return;
  }

  if (action === 'format') {
    if (dev.type !== 'part') fail('Select a partition to format');
    if ((dev.mountpoints || []).filter(Boolean).length > 0) fail('Unmount partition before formatting');
    const fsType = String(req.fsType || 'ext4').toLowerCase();
    const spec = FS_FORMATTERS[fsType];
    if (!spec) fail(`Unsupported filesystem: ${fsType}`);
    if (dev.uuid) {
      try { updateFstab('disable', dev.uuid, dev.fstype || fsType, '', uid, gid, dataDir); } catch {}
    }
    const [tool, baseArgs, labelFlag, maxLen] = spec;
    const label = sanitizeLabel(req.label, maxLen);
    const args = [...baseArgs, ...(label ? [labelFlag, label] : []), dev.path];
    execOrFail(tool, args, 180_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Formatted ${dev.path} as ${fsType}` }));
    return;
  }

  if (action === 'rename') {
    if (dev.type !== 'part') fail('Select a partition to rename');
    if ((dev.mountpoints || []).filter(Boolean).length > 0) fail('Unmount partition before renaming');
    const toolSpec = LABEL_TOOLS[dev.fstype];
    if (!toolSpec) fail(`Rename is not supported for filesystem: ${dev.fstype || 'unknown'}`);
    const label = sanitizeLabel(req.label, dev.fstype === 'vfat' || dev.fstype === 'fat' ? 11 : 16);
    execOrFail(toolSpec[0], [...toolSpec[1], dev.path, label], 30_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Renamed ${dev.path} to "${label}"` }));
    return;
  }

  if (action === 'delete-partition') {
    if (dev.type !== 'part') fail('Select a partition to delete');
    if ((dev.mountpoints || []).filter(Boolean).length > 0) fail('Unmount partition before deleting');
    const partNum = Number(dev.partn);
    if (!Number.isInteger(partNum) || partNum < 1) fail('Invalid partition number');
    if (dev.uuid) {
      try { updateFstab('disable', dev.uuid, dev.fstype || 'ext4', '', uid, gid, dataDir); } catch {}
    }
    execOrFail(PARTED, ['-s', rootDisk.path, 'rm', String(partNum)], 30_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Deleted partition ${dev.path}` }));
    return;
  }

  if (action === 'reset-disk') {
    if (dev.type !== 'disk') fail('Select a whole disk to reset');
    for (const d of subtree) {
      if ((d.mountpoints || []).filter(Boolean).length > 0) fail('Unmount all partitions before resetting disk');
    }
    for (const d of subtree) {
      if (d.uuid) {
        try { updateFstab('disable', d.uuid, d.fstype || 'ext4', '', uid, gid, dataDir); } catch {}
      }
    }
    execOrFail(WIPEFS, ['-a', dev.path], 30_000);
    execOrFail(PARTED, ['-s', dev.path, 'mklabel', 'gpt'], 30_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Reset ${dev.path} with GPT partition table` }));
    return;
  }

  if (action === 'create-partition') {
    if (dev.type !== 'disk') fail('Select a disk to create a partition');
    const beforeParts = new Set(subtree.filter((d) => d.type === 'part').map((d) => d.path));
    if (!dev.pttype) {
      execOrFail(PARTED, ['-s', dev.path, 'mklabel', 'gpt'], 30_000);
    }
    const fsType = String(req.fsType || 'ext4').toLowerCase();
    const spec = FS_FORMATTERS[fsType];
    if (!spec) fail(`Unsupported filesystem: ${fsType}`);
    const partedFs = fsType === 'fat32' ? 'fat32' : 'ext4';
    execOrFail(PARTED, ['-s', '-a', 'optimal', dev.path, 'mkpart', 'primary', partedFs, '0%', '100%'], 30_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    const afterAll = getBlockTree();
    const newPart = afterAll.find((d) => d.type === 'part' && d.parentPath === dev.path && !beforeParts.has(d.path));
    if (!newPart) fail('Partition created but device node did not appear');
    const [tool, baseArgs, labelFlag, maxLen] = spec;
    const label = sanitizeLabel(req.label, maxLen);
    execOrFail(tool, [...baseArgs, ...(label ? [labelFlag, label] : []), newPart.path], 180_000);
    execOrFail(UDEVADM, ['settle', '--timeout=10'], 15_000);
    process.stdout.write(JSON.stringify({ ok: true, message: `Created and formatted ${newPart.path} (${fsType})`, partition: newPart.path }));
    return;
  }

  fail(`Unknown action: ${action}`);
}

main();
