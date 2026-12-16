#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn } = require('node:child_process');

const ROOT = path.resolve(__dirname, '../..');
const DATA = process.env.TMOS_DATA_ROOT || path.join(path.dirname(ROOT), 'TMOS-data');
const QEMU_ROOT = process.env.TMOS_QEMU_ROOT || path.join(DATA, 'work/TMOS/qemu-runtime');
const QEMU = process.env.TMOS_QEMU_BIN || path.join(QEMU_ROOT, 'usr/bin/qemu-system-x86_64');
const CODE = process.env.TMOS_OVMF_CODE || path.join(QEMU_ROOT, 'usr/share/edk2/ovmf/OVMF_CODE.fd');
const VARS_TEMPLATE = process.env.TMOS_OVMF_VARS || path.join(QEMU_ROOT, 'usr/share/edk2/ovmf/OVMF_VARS.fd');
const IMAGE = process.env.QEMU_BOOT_IMAGE || path.join(DATA, 'output/TMOS/usb/tmos-qemu-boot-test.img');
const LOG = process.env.QEMU_BOOT_LOG || path.join(DATA, 'log/TMOS/qemu/boot-smoke.log');
const ACCEL = process.env.QEMU_BOOT_ACCEL || 'kvm';

function mustExist(file) { if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile()) throw new Error(`Required QEMU boot-test file is missing: ${file}`); }
function waitFor(child, match, transcript, timeoutMs) {
  if (transcript.text.includes(match)) return Promise.resolve();
  return new Promise((resolve, reject) => {
    const timeout = setTimeout(() => { cleanup(); reject(new Error(`Timed out waiting for ${JSON.stringify(match)}`)); }, timeoutMs);
    const data = () => { if (transcript.text.includes(match)) { cleanup(); resolve(); } };
    const close = (code, signal) => { cleanup(); reject(new Error(`QEMU exited before ${JSON.stringify(match)} (${signal || code})`)); };
    function cleanup() { clearTimeout(timeout); child.stdout.off('data', data); child.stderr.off('data', data); child.off('close', close); }
    child.stdout.on('data', data); child.stderr.on('data', data); child.on('close', close);
  });
}
function feed(child, text) { child.stdin.write(text); }

async function main() {
  if (ACCEL !== 'kvm') throw new Error('QEMU boot tests require KVM; TCG is not an accepted fallback');
  try { fs.accessSync('/dev/kvm', fs.constants.R_OK | fs.constants.W_OK); }
  catch { throw new Error('KVM is unavailable to this user'); }
  for (const file of [QEMU, CODE, VARS_TEMPLATE, IMAGE]) mustExist(file);
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-qemu-boot-'));
  const vars = path.join(temp, 'OVMF_VARS.fd');
  const disk = path.join(temp, 'disk.raw');
  const small = path.join(temp, 'small.raw');
  let child;
  try {
    fs.copyFileSync(VARS_TEMPLATE, vars);
    for (const [file, size] of [[disk, 8 * 1024 ** 3],[small, 64 * 1024 ** 2]]) {
      const fd = fs.openSync(file, 'w'); fs.ftruncateSync(fd, size); fs.closeSync(fd);
    }
    fs.mkdirSync(path.dirname(LOG), { recursive: true });
    const log = fs.createWriteStream(LOG);
    const transcript = { text: '' };
    const env = { ...process.env };
    if (!process.env.TMOS_QEMU_BIN) env.LD_LIBRARY_PATH = [path.join(QEMU_ROOT,'usr/lib64'),path.join(QEMU_ROOT,'lib64'),path.join(QEMU_ROOT,'usr/lib')].join(':');
    child = spawn(QEMU, [
      '-machine',`q35,accel=${ACCEL}`,'-smp','4','-m','3072','-no-reboot','-nographic','-monitor','none',
      '-drive',`if=pflash,format=raw,readonly=on,file=${CODE}`,'-drive',`if=pflash,format=raw,file=${vars}`,
      '-drive',`if=virtio,format=raw,file=${disk}`,'-drive',`if=virtio,format=raw,file=${small}`,
      '-device','qemu-xhci,id=usb','-drive',`if=none,id=installer,format=raw,readonly=on,file=${IMAGE}`,
      '-device','usb-storage,bus=usb.0,drive=installer,bootindex=1','-netdev','user,id=net0','-device','e1000,netdev=net0',
    ], { env, stdio: ['pipe','pipe','pipe'] });
    for (const stream of [child.stdout,child.stderr]) stream.on('data', (chunk) => {
      log.write(chunk);
      transcript.text = (transcript.text + chunk.toString('utf8')).slice(-8 * 1024 * 1024);
    });
    await waitFor(child,'Disk number (Enter cancels):',transcript,180_000);
    const promptStart = transcript.text.lastIndexOf('Configure installation');
    const promptEnd = transcript.text.lastIndexOf('Disk number (Enter cancels):');
    const diskList = transcript.text.slice(promptStart,promptEnd);
    for (const required of ['TMOS Installer','/dev/vda','Fedora 45 Everything + updates (offline)']) {
      if (!transcript.text.includes(required)) throw new Error(`Installer preflight omitted ${JSON.stringify(required)}`);
    }
    if (diskList.includes('/dev/vdb')) throw new Error('The 64 MiB disk was offered as an install target');
    if (/Wired network|nmcli|ethernet/i.test(transcript.text)) throw new Error('Installer still contains a network check');
    feed(child,'99\n');
    await waitFor(child,'Enter a number from 1 to 1, or press Enter to cancel.',transcript,15_000);
    feed(child,'\n');
    await waitFor(child,'Disk selection cancelled; no disk was changed.',transcript,15_000);
    process.stdout.write(`UEFI QEMU boot reached installer; disk filtering and invalid/cancel selection passed. Log: ${LOG}\n`);
  } finally {
    if (child && child.exitCode === null) {
      child.kill('SIGTERM');
      await Promise.race([new Promise((resolve) => child.once('close',resolve)),new Promise((resolve) => setTimeout(resolve,10_000))]);
      if (child.exitCode === null) child.kill('SIGKILL');
    }
    fs.rmSync(temp,{recursive:true,force:true});
  }
}

main().catch((error) => { console.error(`boot-smoke: ${error.message}`); process.exitCode = 1; });
