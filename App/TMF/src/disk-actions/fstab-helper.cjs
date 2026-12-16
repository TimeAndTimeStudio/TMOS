#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const [action, uuid, fsType, mountpoint, home, uidText, gidText] = process.argv.slice(2);
function fail(message) { console.error(message); process.exit(1); }

try {
  if (!/^[A-Fa-f0-9-]{8,64}$/.test(uuid ?? '')) throw new Error('Invalid filesystem UUID');
  if (!/^[A-Za-z0-9_-]{1,32}$/.test(fsType ?? '')) throw new Error('Invalid filesystem type');
  const fstab = '/etc/fstab';
  if (fs.lstatSync(fstab).isSymbolicLink()) throw new Error('/etc/fstab must not be a symbolic link');
  const original = fs.statSync(fstab);
  let lines = fs.readFileSync(fstab, 'utf8').split(/(?<=\n)/);
  const marker = `# TMF-AUTOMOUNT=${uuid}`;
  if (action === 'enable' && lines.some((line) => line.trimStart().startsWith(`UUID=${uuid}`) && !line.includes(marker))) {
    throw new Error('This UUID already has a system mount entry');
  }
  lines = lines.filter((line) => !line.includes(marker));
  if (action === 'enable') {
    const homeReal = fs.realpathSync(home);
    const mountReal = fs.realpathSync(mountpoint);
    if (!mountReal.startsWith(`${homeReal.replace(/\/$/, '')}/`) || !fs.statSync(mountReal).isDirectory()) {
      throw new Error('Mount folder must exist inside the user home folder');
    }
    const escape = (value) => value.replaceAll('\\', '\\134').replaceAll(' ', '\\040').replaceAll('\t', '\\011');
    const options = ['defaults', 'nofail', 'x-systemd.device-timeout=10s'];
    if (['vfat', 'fat', 'exfat', 'ntfs', 'ntfs3'].includes(fsType)) options.push(`uid=${uidText}`, `gid=${gidText}`, 'umask=0022');
    lines.push(`UUID=${uuid} ${escape(mountReal)} auto ${options.join(',')} 0 0 ${marker}\n`);
  } else if (action !== 'disable') throw new Error('Invalid action');

  const temporary = fs.mkdtempSync('/etc/.tmf-fstab-');
  const tempFile = path.join(temporary, 'fstab');
  try {
    const fd = fs.openSync(tempFile, 'wx', original.mode & 0o7777);
    try { fs.writeFileSync(fd, lines.join('')); fs.fsyncSync(fd); }
    finally { fs.closeSync(fd); }
    fs.chmodSync(tempFile, original.mode & 0o7777);
    fs.chownSync(tempFile, original.uid, original.gid);
    fs.renameSync(tempFile, fstab);
  } finally { fs.rmSync(temporary, { recursive: true, force: true }); }
  const reload = spawnSync('/usr/bin/systemctl', ['daemon-reload'], { encoding: 'utf8', stdio: ['ignore', 'ignore', 'pipe'], timeout: 60_000 });
  if (reload.error) throw reload.error;
  if (reload.status !== 0) throw new Error(reload.stderr.trim() || 'systemctl daemon-reload failed');
} catch (error) { fail(error.message); }
