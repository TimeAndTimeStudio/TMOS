import fs from 'node:fs';
import fsp from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { AppError } from './errors.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const LSBLK = '/usr/bin/lsblk';
const FINDMNT = '/usr/bin/findmnt';
const SUDO = '/usr/bin/sudo';
const HELPER_WRAPPER = '/usr/libexec/tmos-tmsystem-disk';
const LOCAL_HELPER = path.join(__dirname, 'disk-helper.cjs');

const SYSTEM_MOUNTPOINTS = new Set([
  '/',
  '/boot',
  '/boot/efi',
  '/var',
  '/usr',
  '/etc',
  '[SWAP]',
]);

const VALID_ACTIONS = new Set([
  'mount',
  'unmount',
  'auto-mount-partition',
  'format',
  'rename',
  'create-partition',
  'delete-partition',
  'reset-disk',
]);

function runCmd(cmd, args, { input = null, timeout = 30_000 } = {}) {
  return new Promise((resolve, reject) => {
    const child = spawn(cmd, args, { stdio: ['pipe', 'pipe', 'pipe'] });
    let stdout = '';
    let stderr = '';
    const timer = setTimeout(() => {
      child.kill('SIGKILL');
      reject(new AppError(`Command timed out: ${cmd}`, 504));
    }, timeout);
    child.stdout.on('data', (chunk) => { stdout += chunk.toString('utf8'); });
    child.stderr.on('data', (chunk) => { stderr += chunk.toString('utf8'); });
    child.on('error', (err) => {
      clearTimeout(timer);
      reject(new AppError(`Failed to run ${cmd}: ${err.message}`, 500));
    });
    child.on('close', (code) => {
      clearTimeout(timer);
      if (code === 0) resolve({ stdout, stderr });
      else reject(new AppError((stderr || stdout || `${cmd} exited with code ${code}`).trim(), 400));
    });
    if (input !== null) child.stdin.end(input);
    else child.stdin.end();
  });
}

function flattenDevices(nodes, parentPath = null, out = []) {
  for (const node of nodes || []) {
    out.push({ ...node, parentPath });
    if (Array.isArray(node.children) && node.children.length > 0) {
      flattenDevices(node.children, node.path || parentPath, out);
    }
  }
  return out;
}

function collectSubtree(disk, all) {
  const paths = new Set([disk.path]);
  let changed = true;
  while (changed) {
    changed = false;
    for (const dev of all) {
      if (dev.parentPath && paths.has(dev.parentPath) && !paths.has(dev.path)) {
        paths.add(dev.path);
        changed = true;
      }
    }
  }
  return all.filter((dev) => paths.has(dev.path));
}

function isVirtualOrOptical(device) {
  return !device.path || /^\/dev\/(loop|ram|zram|sr)/.test(device.path);
}

function isSystemDisk(disk, all, systemDiskNames = new Set()) {
  if (systemDiskNames.has(disk.name) || systemDiskNames.has(disk.path)) return true;
  const subtree = collectSubtree(disk, all);
  for (const dev of subtree) {
    if (systemDiskNames.has(dev.name) || systemDiskNames.has(dev.path)) return true;
    const mps = (dev.mountpoints || []).filter(Boolean);
    for (const mp of mps) {
      if (SYSTEM_MOUNTPOINTS.has(mp)) return true;
    }
  }
  return false;
}

async function detectDataDirDiskNames(dataDir) {
  const names = new Set();
  if (!dataDir) return names;
  try {
    const { stdout } = await runCmd(FINDMNT, ['-n', '-o', 'SOURCE', '-T', dataDir], { timeout: 5000 });
    const src = stdout.trim().split('[')[0];
    if (src && src.startsWith('/dev/')) {
      names.add(src);
      try {
        const { stdout: pk } = await runCmd(LSBLK, ['-n', '-o', 'PKNAME', src], { timeout: 5000 });
        const parent = pk.trim().split('\n')[0];
        if (parent) {
          names.add(parent);
          names.add(`/dev/${parent}`);
        }
      } catch {}
    }
  } catch {}
  return names;
}

function cleanDevice(device) {
  return {
    name: device.name || '',
    path: device.path || '',
    type: device.type || '',
    parentPath: device.parentPath || null,
    size: Number(device.size) || 0,
    fsType: device.fstype || '',
    fsVersion: device.fsver || '',
    label: device.label || '',
    uuid: device.uuid || '',
    mountpoints: (device.mountpoints || []).filter(Boolean),
    model: (device.model || '').trim(),
    transport: (device.tran || '').trim(),
    removable: device.rm === true || device.rm === 1,
    readOnly: device.ro === true || device.ro === 1,
    partitionNumber: Number(device.partn) || 0,
  };
}

async function listDisks(dataDir = os.homedir()) {
  const { stdout } = await runCmd(LSBLK, [
    '--json', '--bytes', '--output',
    'NAME,PATH,TYPE,SIZE,FSTYPE,FSVER,LABEL,UUID,MOUNTPOINTS,PKNAME,MODEL,TRAN,RO,RM,PARTN,PTTYPE',
  ]);
  let parsed;
  try { parsed = JSON.parse(stdout); } catch {
    throw new AppError('lsblk returned invalid JSON', 500);
  }
  const all = flattenDevices(parsed.blockdevices);
  const systemNames = await detectDataDirDiskNames(dataDir);
  const fstab = await fsp.readFile('/etc/fstab', 'utf8').catch(() => '');

  const disks = all
    .filter((d) => d.type === 'disk' && !isVirtualOrOptical(d) && !isSystemDisk(d, all, systemNames))
    .map((disk) => {
      const partitionTable = String(disk.pttype || '').toLowerCase();
      const partitions = (disk.children || [])
        .filter((child) => child.type === 'part')
        .map((part) => ({
          ...cleanDevice(part),
          autoMount: Boolean(part.uuid && fstab.includes(`# TMSYSTEM-AUTOMOUNT=${part.uuid}`)),
        }));
      return {
        ...cleanDevice(disk),
        partitionTable,
        partitions,
      };
    });

  return { disks, mountRoot: dataDir };
}

function validateDevicePath(devicePath) {
  if (typeof devicePath !== 'string' || !/^\/dev\/[A-Za-z0-9_./+-]+$/.test(devicePath) || devicePath.includes('..')) {
    throw new AppError('Invalid disk device path', 400);
  }
}

export async function runDiskAction(body, config) {
  if (!body || typeof body !== 'object') {
    throw new AppError('Invalid request body', 400);
  }
  const { action, device } = body;
  if (!VALID_ACTIONS.has(action)) {
    throw new AppError(`Unsupported disk action: ${action}`, 400);
  }
  validateDevicePath(device);

  const dataDir = (config && config.dataDir) || os.homedir();
  const { disks } = await listDisks(dataDir);
  const allowedPaths = new Set();
  for (const d of disks) {
    allowedPaths.add(d.path);
    for (const p of d.partitions) allowedPaths.add(p.path);
  }
  if (!allowedPaths.has(device)) {
    throw new AppError('Target device is a protected system disk or unavailable', 403);
  }

  const userInfo = os.userInfo();
  const payload = JSON.stringify({
    ...body,
    dataDir,
    uid: userInfo.uid,
    gid: userInfo.gid,
  });

  const useWrapper = fs.existsSync(HELPER_WRAPPER);
  const cmd = process.getuid && process.getuid() === 0
    ? process.execPath
    : SUDO;
  const args = process.getuid && process.getuid() === 0
    ? [LOCAL_HELPER]
    : ['-n', useWrapper ? HELPER_WRAPPER : process.execPath, ...(useWrapper ? [] : [LOCAL_HELPER])];

  const { stdout } = await runCmd(cmd, args, { input: payload, timeout: 180_000 });
  try {
    return JSON.parse(stdout);
  } catch {
    return { ok: true, message: stdout.trim() || 'Done' };
  }
}

export {
  isSystemDisk,
  flattenDevices,
  listDisks,
  SYSTEM_MOUNTPOINTS,
  VALID_ACTIONS,
};
