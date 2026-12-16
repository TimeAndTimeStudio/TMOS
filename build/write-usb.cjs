#!/usr/bin/env node
'use strict';

const crypto = require('node:crypto');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');

const ROOT = path.resolve(__dirname, '..');
const STEPS = [
  'Check installer image', 'Recheck confirmed USB', 'Unmount USB partitions',
  'Write TMOS installer', 'Flush USB cache', 'Verify written image', 'Refresh USB partitions',
];
let currentStep = null;

function uiEvent(event) {
  const file = process.env.TMOS_CLI_EVENT_FILE;
  if (process.env.TMOS_CLI_SESSION !== '1' || !file) return;
  fs.appendFileSync(file, `${JSON.stringify(event)}\n`);
}
function stageState(state, reason = '') {
  if (currentStep !== null) uiEvent({ kind: 'stage', id: `usb-${currentStep}`, label: STEPS[currentStep], state, parent: process.env.TMOS_CLI_PARENT_STAGE || '', reason });
}
function log(message) {
  const file = process.env.TMOS_CLI_LOG_FILE;
  if (process.env.TMOS_CLI_SESSION === '1' && file) fs.appendFileSync(file, `${String(message).replace(/[\r\n]+$/g, '')}\n`);
  else process.stdout.write(`${message}\n`);
}
function progressPhase(id, label, completed = 0, total = 1, unit = 'items', source = 'counter', weight = 1) {
  if (currentStep === null) return;
  const stageId = `usb-${currentStep}`;
  uiEvent({ kind: 'phase', stage_id: stageId, phase_id: id, label, weight });
  uiEvent({ kind: 'progress', stage_id: stageId, phase_id: id, completed: Number(completed), total: Math.max(1, Number(total)), unit, source });
}
function step(title) {
  if (process.env.TMOS_CLI_SESSION === '1' && STEPS.includes(title)) {
    currentStep = STEPS.indexOf(title);
    stageState('RUN');
    log(`USB writer: ${title}`);
  } else {
    const width = Math.max(39, (process.stdout.columns || 80) - 1);
    process.stdout.write(`${'-'.repeat(width)}\n  ${title}\n${'-'.repeat(width)}\n`);
  }
}
function field(label, value) {
  if (process.env.TMOS_CLI_SESSION === '1') log(`${label}: ${value}`);
  else process.stdout.write(`  ${label.padEnd(14)} ${value}\n`);
}
function command(program, args, options = {}) {
  const result = spawnSync(program, args, { encoding: 'utf8', ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) {
    const details = `${result.stderr || ''}${result.stdout || ''}`.trim();
    throw new Error(details || `${program} exited with status ${result.status}`);
  }
  return result.stdout || '';
}
function requiredTools(names) {
  for (const name of names) {
    const result = spawnSync('bash', ['-c', 'command -v "$1" >/dev/null 2>&1', 'check', name]);
    if (result.status !== 0) throw new Error(`Missing required command: ${name}`);
  }
}
function descendants(node, out = []) {
  out.push(node);
  for (const child of node.children || []) descendants(child, out);
  return out;
}
function mounts(node) {
  return descendants(node).flatMap((item) => (item.mountpoints || []).filter(Boolean));
}
function inside(file, directory) {
  const relative = path.relative(directory, file);
  return relative === '' || (!relative.startsWith(`..${path.sep}`) && relative !== '..' && !path.isAbsolute(relative));
}
function classifyDisks(devices, image, projectRoot = ROOT) {
  const eligible = [];
  const excluded = [];
  const imageInfo = fs.statSync(image);
  for (const node of devices) {
    if (node.type !== 'disk' || node.tran !== 'usb') continue;
    const diskMounts = mounts(node);
    let reason = '';
    if (node.ro) reason = 'read-only';
    else if (Number(node.size || 0) < imageInfo.size) reason = 'smaller than the USB image';
    else if (descendants(node).some((child) => !['disk', 'part'].includes(child.type))) reason = 'active encrypted/RAID/LVM mapping';
    else if (diskMounts.some((mount) => mount === '[SWAP]' || (!mount.startsWith('/run/media/') && !mount.startsWith('/media/')))) reason = 'system or non-removable mount in use';
    else if (diskMounts.some((mount) => inside(image, path.resolve(mount)) || inside(projectRoot, path.resolve(mount)))) reason = 'contains the USB image or this script';
    (reason ? excluded : eligible).push(reason ? { disk: node, reason } : node);
  }
  eligible.sort((a, b) => a.name.localeCompare(b.name));
  return { eligible, excluded };
}
function scan(image) {
  const output = command('lsblk', ['--json', '--bytes', '--paths', '--output', 'NAME,TYPE,SIZE,MODEL,TRAN,RM,RO,SERIAL,WWN,MOUNTPOINTS']);
  const data = JSON.parse(output);
  return classifyDisks(data.blockdevices || [], image);
}
function sizeText(value) { return `${(Number(value) / 1024 ** 3).toFixed(2)} GiB`; }
function showDisks(image) {
  const { eligible, excluded } = scan(image);
  process.stdout.write('Select USB disk:\n');
  eligible.forEach((disk, index) => {
    process.stdout.write(`  [${index + 1}] ${disk.name}  ${sizeText(disk.size)}  ${(disk.model || 'USB disk').trim()}\n`);
    if (disk.serial) field('serial', disk.serial.trim());
    for (const mount of mounts(disk)) field('mounted', mount);
  });
  if (!eligible.length) process.stdout.write('  No eligible USB disks detected.\n');
  for (const item of excluded) field('unavailable', `${item.disk.name}: ${item.reason}`);
  return eligible;
}
function repaintPicker() { process.stdout.write('\x1b[H\x1b[2J'); }
function readLine(prompt) {
  if (!process.stdin.isTTY || typeof process.stdin.setRawMode !== 'function') {
    process.stdout.write(prompt);
    return new Promise((resolve, reject) => {
      const input = (data) => {
        cleanup();
        resolve(String(data).trim());
      };
      const close = () => { cleanup(); reject(new Error('Input ended before confirmation.')); };
      function cleanup() {
        process.stdin.off('data', input);
        process.stdin.off('end', close);
        process.stdin.pause();
      }
      process.stdin.once('data', input);
      process.stdin.once('end', close);
    });
  }
  process.stdout.write(prompt);
  process.stdin.setRawMode(true);
  process.stdin.resume();
  return new Promise((resolve, reject) => {
    let answer = '';
    const onData = (chunk) => {
      for (const char of chunk.toString('utf8')) {
        if (char === '\u0003') { cleanup(); reject(Object.assign(new Error('Cancelled.'), { cancelled: true })); return; }
        if (char === '\r' || char === '\n') { cleanup(); process.stdout.write('\r\n'); resolve(answer.trim()); return; }
        if (char === '\u007f' || char === '\b') { if (answer) { answer = answer.slice(0, -1); process.stdout.write('\b \b'); } continue; }
        if (char >= ' ' && char <= '~') { answer += char; process.stdout.write(char); }
      }
    };
    function cleanup() {
      process.stdin.off('data', onData);
      process.stdin.setRawMode(false);
      // This process later launches tmos-cli, which reads the same terminal
      // directly. Leaving stdin in flowing mode can consume its Enter key and
      // keep the writer alive after the renderer returns.
      process.stdin.pause();
    }
    process.stdin.on('data', onData);
  });
}
function deviceIdentity(disk) {
  const stat = fs.statSync(disk.name);
  if (!stat.isBlockDevice()) throw new Error('The selected path is not a block device.');
  return { name: disk.name, size: Number(disk.size), serial: disk.serial || '', wwn: disk.wwn || '', model: disk.model || '', rdev: stat.rdev, ino: stat.ino };
}
function recheck(image, identity) {
  const disk = scan(image).eligible.find((candidate) => candidate.name === identity.name);
  if (!disk || JSON.stringify(deviceIdentity(disk)) !== JSON.stringify(identity)) throw new Error('The selected USB changed or is now in use. Run the writer again.');
  return disk;
}
function imageIdentity(image) {
  const stat = fs.statSync(image);
  return { dev: stat.dev, ino: stat.ino, size: stat.size, mtimeMs: stat.mtimeMs };
}
function verifyImage(image) {
  const sidecar = `${image}.sha256`;
  if (!fs.statSync(sidecar, { throwIfNoEntry: false })) throw new Error(`Missing USB image checksum: ${sidecar}. Run build/verify-usb.sh or rebuild the USB image.`);
  const expected = fs.readFileSync(sidecar, 'utf8').trim().split(/\s+/)[0];
  if (!/^[a-f\d]{64}$/i.test(expected || '')) throw new Error('Invalid USB image checksum sidecar.');
  const total = fs.statSync(image).size;
  progressPhase('checksum', 'Verify image checksum', 0, total, 'bytes', 'sha256');
  const hash = crypto.createHash('sha256');
  const input = fs.createReadStream(image, { highWaterMark: 8 * 1024 * 1024 });
  return new Promise((resolve, reject) => {
    let verified = 0;
    input.on('data', (chunk) => { hash.update(chunk); verified += chunk.length; progressPhase('checksum', 'Verify image checksum', verified, total, 'bytes', 'sha256'); });
    input.once('error', reject);
    input.once('end', () => {
      if (hash.digest('hex') !== expected.toLowerCase()) reject(new Error('USB image checksum mismatch. Nothing has been written.'));
      else { field('SHA-256', 'verified'); resolve(); }
    });
  });
}
function rootCommand(program, args) { return process.getuid?.() === 0 ? [program, args] : ['sudo', ['-n', '--', program, ...args]]; }
function privileged(program, args, { allowFailure = false } = {}) {
  const [bin, argv] = rootCommand(program, args);
  const result = spawnSync(bin, argv, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], timeout: 120_000 });
  if (result.error) throw result.error;
  if (result.status !== 0 && !allowFailure) throw new Error((result.stderr || result.stdout || `${program} exited with status ${result.status}`).trim());
  if (result.stdout) log(result.stdout);
  if (result.stderr) log(result.stderr);
  return result;
}
async function runTransfer(action, image, device) {
  const total = fs.statSync(image).size;
  const [bin, args] = rootCommand(process.execPath, [path.join(ROOT, 'build/usb-transfer.cjs'), action, image, device]);
  const phase = action === 'write' ? 'writing' : 'verifying';
  let copied = 0;
  let currentPhase = phase;
  let lineBuffer = '';
  let errorBuffer = '';
  const started = Date.now();
  // Clearing old signatures is a small preflight. The byte counter should
  // dominate this step, otherwise finishing wipefs makes the UI jump to 50%.
  const transferWeight = action === 'write' ? 99 : 1;
  progressPhase(action, 'Transfer image bytes', 0, total, 'bytes', 'usb-transfer', transferWeight);
  log(`USB ${action}: 0 / ${total} bytes`);
  const child = spawn(bin, args, { stdio: ['ignore', 'pipe', 'pipe'] });
  child.stdout.setEncoding('utf8');
  child.stderr.setEncoding('utf8');
  child.stderr.on('data', (chunk) => { errorBuffer += chunk; });
  child.stdout.on('data', (chunk) => {
    lineBuffer += chunk;
    const lines = lineBuffer.split('\n');
    lineBuffer = lines.pop();
    for (const line of lines) {
      if (!line.trim()) continue;
      let event;
      try { event = JSON.parse(line); } catch { errorBuffer += `Invalid transfer status: ${line}\n`; continue; }
      if (event.total !== total || !Number.isSafeInteger(event.copied) || event.copied < copied || event.copied > total || !['writing', 'verifying', 'flushing', 'done'].includes(event.phase)) {
        errorBuffer += 'Invalid USB transfer status or byte count.\n';
        continue;
      }
      copied = event.copied;
      currentPhase = event.phase;
      progressPhase(action, 'Transfer image bytes', copied, total, 'bytes', 'usb-transfer', transferWeight);
      if (Date.now() - started > 900 && (copied === total || copied % (64 * 1024 * 1024) < 1024 * 1024)) {
        log(`USB ${action}: ${copied} / ${total} bytes (${currentPhase})`);
      }
    }
  });
  await new Promise((resolve, reject) => {
    child.once('error', reject);
    child.once('close', (code, signal) => {
      if (lineBuffer.trim()) {
        try {
          const event = JSON.parse(lineBuffer);
          copied = event.copied;
          currentPhase = event.phase;
        } catch { errorBuffer += `Invalid transfer status: ${lineBuffer}\n`; }
      }
      if (code !== 0) reject(new Error(errorBuffer.trim() || `USB ${action} failed (${signal || code}).`));
      else if (errorBuffer || copied !== total || currentPhase !== 'done') reject(new Error(errorBuffer.trim() || 'USB transfer ended without confirmation.'));
      else resolve();
    });
  });
  progressPhase(action, 'Transfer image bytes', total, total, 'bytes', 'usb-transfer', transferWeight);
  log(`USB ${action} complete: ${total} bytes`);
}
function writeImage(image, device) { return runTransfer('write', image, device); }
function verifyWrittenImage(image, device) { return runTransfer('verify', image, device); }
function parseArgs(argv) {
  const out = { image: '', defaultImage: '', list: false, plan: '' };
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--default-image') out.defaultImage = argv[++i] || '';
    else if (argv[i] === '--list') out.list = true;
    else if (argv[i] === '--confirmed-plan') out.plan = argv[++i] || '';
    else if (argv[i] === '--help' || argv[i] === '-h') out.help = true;
    else if (!argv[i].startsWith('-') && !out.image) out.image = argv[i];
    else throw new Error(`Unsupported argument: ${argv[i]}`);
  }
  if (!out.defaultImage) throw new Error('Missing required --default-image path.');
  return out;
}
async function main(argv = process.argv.slice(2)) {
  const args = parseArgs(argv);
  if (args.help) {
    process.stdout.write('Usage: write-usb.cjs --default-image IMAGE [--list] [IMAGE]\n');
    return 0;
  }
  const image = path.resolve(args.image || args.defaultImage);
  if (!fs.statSync(image, { throwIfNoEntry: false })?.isFile() || fs.statSync(image).size === 0) throw new Error(`USB image missing or empty: ${image}`);
  requiredTools(args.list ? ['lsblk'] : ['lsblk', 'umount', 'wipefs', 'blockdev', 'udevadm']);
  if (args.plan) return executePlan(image, args.plan);
  process.stdout.write(`\nTMOS USB writer\nImage: ${image} (${sizeText(fs.statSync(image).size)})\n`);
  if (args.list) { showDisks(image); return 0; }
  if (!process.stdin.isTTY) throw new Error('Use an interactive terminal to choose and confirm the USB disk.');
  const initialImage = imageIdentity(image);
  let selected;
  let identity;
  while (true) {
    repaintPicker();
    const candidates = showDisks(image);
    process.stdout.write('  [R] Refresh    [0] Cancel\n');
    const answer = (await readLine('  Select disk number: ')).toLowerCase();
    if (answer === 'r' || answer === '') continue;
    if (answer === '0') { process.stdout.write('Cancelled. Nothing was written.\n'); return 0; }
    if (!/^\d+$/.test(answer) || Number(answer) < 1 || Number(answer) > candidates.length) continue;
    selected = candidates[Number(answer) - 1];
    identity = deviceIdentity(selected);
    break;
  }
  repaintPicker();
  process.stdout.write(`Selected: ${selected.name} — ${(selected.model || 'USB disk').trim()} (${sizeText(selected.size)})\nAll data on this USB disk will be erased.\n`);
  const confirmation = await readLine(`  Type ${selected.name} to continue (Enter cancels): `);
  if (confirmation !== selected.name) { process.stdout.write('Cancelled. Nothing was written.\n'); return 0; }
  const planDirectory = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-usb-confirmed-'));
  try {
    const plan = path.join(planDirectory, 'plan.json');
    fs.writeFileSync(plan, JSON.stringify({ image, deviceIdentity: identity, imageIdentity: initialImage }), { mode: 0o600 });
    const result = spawnSync(path.join(ROOT, 'build/with-cli-box.sh'), [
      '--title', 'TMOS USB WRITE', '--root', ROOT, '--sudo=required', '--', process.execPath,
      path.join(ROOT, 'build/write-usb.cjs'), '--default-image', image, '--confirmed-plan', plan,
    ], { stdio: 'inherit', env: process.env });
    if (result.error) throw result.error;
    return result.status ?? 1;
  } finally { fs.rmSync(planDirectory, { recursive: true, force: true }); }
}
async function executePlan(image, planPath) {
  if (process.env.TMOS_CLI_SESSION !== '1') throw new Error('Confirmed USB work must run through the CLI job runner.');
  const info = fs.statSync(planPath);
  if (!info.isFile() || info.uid !== process.getuid() || (info.mode & 0o077) !== 0) throw new Error('Invalid confirmed USB plan permissions.');
  const plan = JSON.parse(fs.readFileSync(planPath, 'utf8'));
  if (plan.image !== image) throw new Error('The confirmed image does not match this invocation.');
  for (let index = 0; index < STEPS.length; index++) uiEvent({ kind: 'plan_stage', id: `usb-${index}`, label: STEPS[index], parent: process.env.TMOS_CLI_PARENT_STAGE || '' });
  uiEvent({ kind: 'plan_lock' });
  step('Check installer image');
  if (JSON.stringify(imageIdentity(image)) !== JSON.stringify(plan.imageIdentity)) throw new Error('The USB image changed after confirmation. Nothing was written.');
  await verifyImage(image);
  stageState('DONE');
  step('Recheck confirmed USB');
  let selected = recheck(image, plan.deviceIdentity);
  if (JSON.stringify(imageIdentity(image)) !== JSON.stringify(plan.imageIdentity)) throw new Error('The USB image changed after verification. Run the writer again.');
  progressPhase('recheck', 'Verify confirmed device', 1, 1, 'checks', 'device-check');
  stageState('DONE');
  step('Unmount USB partitions');
  const mountList = [...new Set(mounts(selected))].sort((a, b) => b.split('/').length - a.split('/').length || b.length - a.length);
  const totalMounts = Math.max(1, mountList.length);
  progressPhase('unmount', 'Unmount USB partitions', 0, totalMounts, 'mounts', 'mount-list');
  for (const [index, mount] of mountList.entries()) {
    privileged('umount', ['--', mount]);
    progressPhase('unmount', 'Unmount USB partitions', index + 1, totalMounts, 'mounts', 'mount-list');
  }
  if (!mountList.length) progressPhase('unmount', 'Unmount USB partitions', 1, 1, 'mounts', 'mount-list');
  selected = recheck(image, plan.deviceIdentity);
  if (mounts(selected).length) throw new Error('A USB partition is still mounted. Nothing has been overwritten.');
  stageState('DONE');
  step('Write TMOS installer');
  progressPhase('wipe-signatures', 'Clear stale disk signatures');
  privileged('wipefs', ['--all', '--', selected.name]);
  progressPhase('wipe-signatures', 'Clear stale disk signatures', 1, 1, 'commands', 'wipefs');
  field('partitions', 'cleared');
  await writeImage(image, selected.name);
  stageState('DONE');
  step('Flush USB cache');
  progressPhase('flush', 'Flush USB cache');
  privileged('blockdev', ['--flushbufs', selected.name]);
  progressPhase('flush', 'Flush USB cache', 1, 1, 'commands', 'blockdev');
  stageState('DONE');
  step('Verify written image');
  await verifyWrittenImage(image, selected.name);
  stageState('DONE');
  step('Refresh USB partitions');
  progressPhase('refresh', 'Refresh partition table', 0, 2, 'commands', 'blockdev');
  const result = privileged('blockdev', ['--rereadpt', selected.name], { allowFailure: true });
  progressPhase('refresh', 'Refresh partition table', 1, 2, 'commands', 'blockdev');
  if (result.status !== 0) log('Written data verified; reconnect the USB to refresh its partition list.');
  privileged('udevadm', ['settle']);
  progressPhase('refresh', 'Refresh partition table', 2, 2, 'commands', 'udevadm');
  field('result', 'complete; written data matches the USB image');
  field('USB', selected.name);
  log('Safely eject the USB before unplugging it.');
  stageState('DONE');
  return 0;
}

if (require.main === module) {
  process.on('SIGINT', () => { stageState('FAIL', 'Cancelled (exit 130)'); process.exit(130); });
  main().then((status) => { process.exitCode = status; }, (error) => {
    const cancelled = error.cancelled === true;
    stageState('FAIL', cancelled ? 'Cancelled (exit 130)' : error.message);
    console.error(`write-usb: ${error.message}`);
    process.exitCode = cancelled ? 130 : 1;
  });
}

module.exports = { classifyDisks, descendants, mounts, sizeText, imageIdentity, readLine };
