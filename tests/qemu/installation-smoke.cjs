#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');
const { spawn, spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '../..');
const DATA = process.env.TMOS_DATA_ROOT || path.join(path.dirname(ROOT), 'TMOS-data');
const QEMU_ROOT = process.env.TMOS_QEMU_ROOT || path.join(DATA, 'work/TMOS/qemu-runtime');
const QEMU = process.env.TMOS_QEMU_BIN || path.join(QEMU_ROOT, 'usr/bin/qemu-system-x86_64');
const CODE = process.env.TMOS_OVMF_CODE || path.join(QEMU_ROOT, 'usr/share/edk2/ovmf/OVMF_CODE.fd');
const VARS_TEMPLATE = process.env.TMOS_OVMF_VARS || path.join(QEMU_ROOT, 'usr/share/edk2/ovmf/OVMF_VARS.fd');
const VERSION = fs.readFileSync(path.join(ROOT, 'config/release.conf'), 'utf8').match(/^DISTRO_VERSION="([0-9]+(?:\.[0-9]+){1,2})"$/m)?.[1];
if (!VERSION) throw new Error('DISTRO_VERSION is missing or invalid in config/release.conf');
const DEFAULT_IMAGE = path.join(DATA, `output/TMOS/usb/tmos-${VERSION}-x86_64.img`);
const DEFAULT_TEST_IMAGE = path.join(DATA, 'output/TMOS/usb/tmos-qemu-install-test.img');
const DEFAULT_VARS = path.join(DATA, 'output/TMOS/iso/OVMF_VARS-install-test.fd');
const DEFAULT_DISK = path.join(DATA, 'output/TMOS/iso/qemu-install-disk.raw');
const DEFAULT_LOG = path.join(DATA, 'log/TMOS/qemu/installation-smoke.log');
let activeLogPath = DEFAULT_LOG;

function stripTerminalControls(value) {
  return value.replace(/\x1b\[[0-?]*[ -/]*[@-~]/g, '')
    .replace(/\x1b\][^\x07]*(?:\x07|\x1b\\)/g, '')
    .replace(/\x1bP[^\x1b]*\x1b\\/g, '');
}

function requiredFile(file) { if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile()) throw new Error(`Required QEMU test file is missing: ${file}`); }
function parseArgs(argv) {
  const options = { profile: 'desktop', gpu: 'amd', tmgit: 'on', accel: 'kvm', cores: 8, memoryMiB: 8192,
    testImage: DEFAULT_TEST_IMAGE, diskSizeGiB: 24,
    diskPath: DEFAULT_DISK, varsPath: DEFAULT_VARS, logPath: DEFAULT_LOG };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    if (arg === '--inject-rpm-failure') options.injectRpmFailure = true;
    else if (arg === '--reuse-image') options.reuseImage = true;
    else if (arg === '--keep-image') options.keepImage = true;
    else if (arg === '--keep-disk') options.keepDisk = true;
    else if (arg === '--install-timeout-minutes') options.installTimeoutMinutes = Number(argv[++i]);
    else if (arg === '--accel') options.accel = argv[++i];
    else if (arg === '--profile') options.profile = argv[++i];
    else if (arg === '--gpu') options.gpu = argv[++i];
    else if (arg === '--tmgit') options.tmgit = argv[++i];
    else if (arg === '--cores') options.cores = Number(argv[++i]);
    else if (arg === '--memory') options.memoryMiB = Number(argv[++i]);
    else if (arg === '--test-image') options.testImage = argv[++i];
    else if (arg === '--disk-size-gib') options.diskSizeGiB = Number(argv[++i]);
    else if (arg === '--disk-path') options.diskPath = argv[++i];
    else if (arg === '--vars-path') options.varsPath = argv[++i];
    else if (arg === '--log-path') options.logPath = argv[++i];
    else throw new Error(`Unknown option: ${arg}`);
  }
  if (!['minimal', 'desktop', 'server'].includes(options.profile)) throw new Error('--profile must be minimal, desktop, or server');
  if (!['amd', 'intel', 'vm'].includes(options.gpu)) throw new Error('--gpu must be amd, intel, or vm');
  if (!['on', 'off'].includes(options.tmgit)) throw new Error('--tmgit must be on or off');
  if (!Number.isInteger(options.cores) || options.cores < 1 || options.cores > 64) throw new Error('--cores must be an integer from 1 to 64');
  if (!Number.isInteger(options.memoryMiB) || options.memoryMiB < 2048 || options.memoryMiB > 65536) throw new Error('--memory must be an integer from 2048 to 65536 MiB');
  if (options.accel !== 'kvm') throw new Error('QEMU installation tests require KVM; TCG is not an accepted fallback');
  if (!Number.isInteger(options.diskSizeGiB) || options.diskSizeGiB < 8) throw new Error('--disk-size-gib must be an integer of at least 8');
  if (options.installTimeoutMinutes !== undefined &&
      (!Number.isInteger(options.installTimeoutMinutes) || options.installTimeoutMinutes < 1 || options.installTimeoutMinutes > 180)) {
    throw new Error('--install-timeout-minutes must be an integer from 1 to 180');
  }
  if (options.installTimeoutMinutes === undefined) options.installTimeoutMinutes = options.profile === 'gnome' ? 90 : 20;
  if (options.injectRpmFailure && options.reuseImage) throw new Error('--inject-rpm-failure requires a freshly built image');
  return options;
}
function run(command, args, options = {}) {
  const result = spawnSync(command, args, { encoding: 'utf8', stdio: 'inherit', ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${command} exited with status ${result.status}`);
}
function buildTestImage(imagePath, manifestPath) {
  const env = { ...process.env, TT_SERIAL_CONSOLE: '1', USB_IMAGE_OUTPUT: imagePath,
    // The three image assembly scripts run rootless. Do not make their
    // headless QEMU smoke test wait for an unrelated sudo credential check.
    TMOS_CLI_MODE: 'plain', TMOS_CLI_SUDO_POLICY: 'none',
    // A full build has already staged the matching FFmpeg payload. Reusing it
    // avoids rebuilding the codec stack just to exercise installer boot flow.
    TMOS_SKIP_FFMPEG_BUILD: '1' };
  if (manifestPath) env.INSTALLED_MANIFEST = manifestPath;
  for (const script of ['build/build-initramfs.sh', 'build/build-live-root.sh', 'build/build-usb.sh'])
    run('bash', [path.join(ROOT, script)], { cwd: ROOT, env });
}

class PtyProcess {
  constructor(args, env, logPath) {
    this.transcript = '';
    this.log = fs.createWriteStream(logPath);
    // QEMU's -nographic serial console works over pipes; depending on util-linux
    // `script` here needlessly prevents the smoke test from running on minimal hosts.
    this.confirmsHandled = 0;
    this.installHandled = 0;
    this.child = spawn(args[0], args.slice(1), {
      env, stdio: ['pipe', 'pipe', 'pipe'],
    });
    for (const stream of [this.child.stdout, this.child.stderr]) stream.on('data', (chunk) => {
      this.log.write(chunk);
      this.transcript = (this.transcript + chunk.toString('utf8')).slice(-16 * 1024 * 1024);
    });
  }
  write(text) { this.child.stdin.write(text); }
  waitFor(pattern, timeoutMs, fromIndex = 0) {
    if (this.transcript.indexOf(pattern, fromIndex) >= 0) return Promise.resolve();
    return new Promise((resolve, reject) => {
      let failureEnterSent = false;
      let completionEnterSent = false;
      // Every wizard step ends with a "[Y] next  [r] re-enter" confirmation;
      // accept it whenever one appears while waiting for the next prompt.
      const onData = () => {
        const installNow = (this.transcript.match(/\[Y\] install/g) || []).length;
        if (installNow > this.installHandled) {
          // The final review accepts only an explicit "y".
          this.installHandled = installNow;
          this.write('y\n');
        }
        const confirmsNow = (this.transcript.match(/\[Y\] next/g) || []).length;
        if (confirmsNow > this.confirmsHandled) {
          this.confirmsHandled = confirmsNow;
          this.write('\n');
        }
        if (this.transcript.indexOf(pattern, fromIndex) >= 0) { cleanup(); resolve(); }
        else if (!failureEnterSent && /Installation failed\. Press Enter to (?:close this screen|shut down)/.test(this.transcript)) {
          // Dismiss the result screen; this must not request guest shutdown.
          failureEnterSent = true;
          this.write('\n');
        }
        else if (!completionEnterSent && this.transcript.includes('Installation complete. Remove USB, then press Enter to reboot')) {
          // The fresh Enter after the completion screen requests guest reboot.
          completionEnterSent = true;
          this.write('\n');
        }
        else if (/Installation failed with status/.test(this.transcript) ||
                 (/Installation failed during/.test(this.transcript) &&
                  this.transcript.includes('Live install log:'))) {
          const details = stripTerminalControls(this.transcript).slice(-3000).trim();
          cleanup(); reject(new Error(`Installer reported a failure; QEMU transcript tail:\n${details}`));
        }
      };
      const onClose = (code, signal) => { cleanup(); reject(new Error(`QEMU PTY exited before ${JSON.stringify(pattern)} (${signal || code})`)); };
      const timer = setTimeout(() => { cleanup(); reject(new Error(`Timed out waiting for ${JSON.stringify(pattern)}`)); }, timeoutMs);
      const cleanup = () => {
        clearTimeout(timer);
        this.child.stdout.off('data', onData);
        this.child.stderr.off('data', onData);
        this.child.off('close', onClose);
      };
      this.child.stdout.on('data', onData);
      this.child.stderr.on('data', onData);
      this.child.once('close', onClose);
      onData();
    });
  }
  async stop() {
    if (this.child.exitCode === null) {
      this.child.kill('SIGTERM');
      await Promise.race([new Promise((resolve) => this.child.once('close', resolve)), new Promise((resolve) => setTimeout(resolve, 10_000))]);
      if (this.child.exitCode === null) this.child.kill('SIGKILL');
    }
    this.child.stdin.end();
    await new Promise((resolve) => this.log.end(resolve));
  }
  async waitForExit(timeoutMs) {
    if (this.child.exitCode !== null || this.child.signalCode !== null) return;
    await Promise.race([
      new Promise((resolve) => this.child.once('close', resolve)),
      new Promise((_, reject) => setTimeout(() => reject(new Error('QEMU did not exit after the guest reboot request')), timeoutMs)),
    ]);
  }
}

async function main() {
  const options = parseArgs(process.argv.slice(2));
  try { fs.accessSync('/dev/kvm', fs.constants.R_OK | fs.constants.W_OK); }
  catch { throw new Error('KVM is unavailable to this user; refusing to run the installation test with TCG'); }
  const imagePath = path.resolve(options.testImage);
  const diskPath = path.resolve(options.diskPath);
  const varsPath = path.resolve(options.varsPath);
  const logPath = path.resolve(options.logPath);
  activeLogPath = logPath;
  const failureManifest = path.join(DATA, 'output/TMOS/iso/qemu-failure-manifest.txt');
  for (const file of [QEMU, CODE, VARS_TEMPLATE]) requiredFile(file);
  if (options.reuseImage) requiredFile(imagePath);
  else {
    fs.mkdirSync(path.dirname(imagePath), { recursive: true });
    if (options.injectRpmFailure) {
      fs.mkdirSync(path.dirname(failureManifest), { recursive: true });
      fs.writeFileSync(failureManifest, 'this-package-does-not-exist-tmos-test\n');
    }
    buildTestImage(imagePath, options.injectRpmFailure ? failureManifest : null);
  }
  fs.mkdirSync(path.dirname(diskPath), { recursive: true });
  fs.mkdirSync(path.dirname(varsPath), { recursive: true });
  fs.mkdirSync(path.dirname(logPath), { recursive: true });
  fs.copyFileSync(VARS_TEMPLATE, varsPath);
  const fd = fs.openSync(diskPath, 'w');
  fs.ftruncateSync(fd, options.diskSizeGiB * 1024 ** 3);
  fs.closeSync(fd);
  const env = { ...process.env };
  if (!process.env.TMOS_QEMU_BIN) env.LD_LIBRARY_PATH = [path.join(QEMU_ROOT, 'usr/lib64'), path.join(QEMU_ROOT, 'lib64'), path.join(QEMU_ROOT, 'usr/lib')].join(':');
  const pty = new PtyProcess([
    QEMU, '-machine', `q35,accel=${options.accel}`, '-smp', String(options.cores), '-m', String(options.memoryMiB), '-no-reboot', '-nographic', '-monitor', 'none',
    '-drive', `if=pflash,format=raw,readonly=on,file=${CODE}`, '-drive', `if=pflash,format=raw,file=${varsPath}`,
    '-drive', `if=virtio,format=raw,file=${diskPath}`, '-device', 'qemu-xhci,id=usb',
    '-drive', `if=none,id=installer,format=raw,readonly=on,file=${imagePath}`,
    '-device', 'usb-storage,bus=usb.0,drive=installer,bootindex=1', '-nic', 'user,model=e1000',
  ], env, logPath);
  const typeLine = async (value) => { pty.write(`${value}\n`); await new Promise((resolve) => setTimeout(resolve, 400)); };
  try {
    await pty.waitFor('Disk number (', 180_000);
    await new Promise((resolve) => setTimeout(resolve, 1000));
    await typeLine('1');
    await pty.waitFor('Installation type [1]:', 30_000);
    await typeLine(options.profile === 'desktop' ? '2' : options.profile === 'server' ? '3' : '1');
    if (options.profile === 'server') {
      await pty.waitFor('Install TMGit (local Git web UI)? [y/N]:', 30_000);
      await typeLine(options.tmgit === 'off' ? 'n' : 'y');
    }
    if (options.profile === 'desktop') {
      await pty.waitFor('Graphics driver target', 30_000);
      await typeLine(options.gpu === 'intel' ? '2' : options.gpu === 'vm' ? '3' : '1');
      if (options.gpu === 'intel') {
        await pty.waitFor('Enable Wi-Fi support?', 30_000);
        await typeLine('n');
        await pty.waitFor('Enable Intel Bluetooth support?', 30_000);
        await typeLine('n');
      }
    }
    await pty.waitFor('Name (display name):', 30_000);
    await typeLine('QEMU Test');
    await pty.waitFor('Username:', 30_000);
    await typeLine('tttest');
    await pty.waitFor('Hostname [tttest]:', 30_000);
    await typeLine('');
    await pty.waitFor('Password (8+ characters):', 30_000);
    await typeLine('TMOSQemu2026');
    await pty.waitFor('Confirm password:', 30_000);
    await typeLine('TMOSQemu2026');
    // Accepting the last confirmation enters the progress screen; give the
    // installer time to repaint before checking the hand-off.
    await pty.waitFor('TMOS INSTALLER', 60_000);
    const confirmationIndex = pty.transcript.lastIndexOf('Confirm password:');
    const clearAfterFormIndex = pty.transcript.indexOf('\x1b[H\x1b[2J', confirmationIndex);
    const progressUiIndex = pty.transcript.indexOf('TMOS INSTALLER', confirmationIndex);
    if (confirmationIndex < 0 || clearAfterFormIndex < confirmationIndex ||
        progressUiIndex < clearAfterFormIndex) {
      throw new Error('Installer did not clear the completed form before showing the progress UI');
    }
    if (options.injectRpmFailure) {
      await pty.waitFor('Installation failed with status', 300_000);
      if (!/No match for argument|does not exist/.test(pty.transcript)) throw new Error('RPM transaction failed without the missing-package diagnostic');
      if (!pty.transcript.includes('Installation failed (exit')) throw new Error('Installer failure was not persisted in its log');
      process.stdout.write(`UEFI QEMU injected RPM failure was reported and logged. Log: ${logPath}\n`);
    } else {
      await pty.waitFor('Installation complete. Remove USB, then press Enter to reboot', options.installTimeoutMinutes * 60_000);
      const resultScreenIndex = pty.transcript.indexOf('Installation complete. Remove USB, then press Enter to reboot');
      pty.write('\n');
      // The guest may power off immediately; the alternate-screen reset is
      // optional, but the QEMU exit is not.
      await pty.waitFor('\x1b[?1049l', 30_000, resultScreenIndex).catch(() => {});
      await pty.waitForExit(30_000);
      process.stdout.write(`UEFI QEMU ${options.profile} installation completed; Enter requested reboot. Log: ${logPath}\n`);
    }
  } finally {
    await pty.stop();
    if (!options.keepDisk) fs.rmSync(diskPath, { force: true });
    fs.rmSync(failureManifest, { force: true });
    // A caller-supplied image in --reuse-image mode is an input artifact;
    // never delete it during test cleanup.
    if (!options.reuseImage && !options.keepImage) {
      fs.rmSync(imagePath, { force: true });
      fs.rmSync(`${imagePath}.sha256`, { force: true });
    }
  }
}

main().catch((error) => {
  console.error(`installation-smoke: ${error.message}; QEMU log: ${activeLogPath}`);
  process.exitCode = 1;
});
