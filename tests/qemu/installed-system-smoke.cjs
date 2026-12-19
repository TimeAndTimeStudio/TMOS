#!/usr/bin/env node
// Boot an installed TMOS disk in QEMU and report the running system.
//
// The installer writes the target's /etc/default/grub cmdline into the ESP
// menu; add a serial console so this test can log in and inspect the system
// without a display server. Everything else boots exactly as installed.
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '../..');
const DATA = process.env.TMOS_DATA_ROOT || path.join(path.dirname(ROOT), 'TMOS-data');
const QEMU_ROOT = process.env.TMOS_QEMU_ROOT || path.join(DATA, 'work/TMOS/qemu-runtime');
const QEMU = process.env.TMOS_QEMU_BIN || '/usr/bin/qemu-system-x86_64';
const CODE = process.env.TMOS_OVMF_CODE || path.join(QEMU_ROOT, 'usr/share/edk2/ovmf/OVMF_CODE.fd');
const VARS = process.env.TMOS_OVMF_VARS || path.join(DATA, 'output/TMOS/iso/OVMF_VARS-install-test.fd');
const DISK = process.env.QEMU_INSTALLED_DISK || path.join(DATA, 'output/TMOS/iso/qemu-install-disk.raw');
const LOG = process.env.QEMU_INSTALLED_LOG || path.join(DATA, 'log/TMOS/qemu/installed-system-smoke.log');

function strip(value) {
  return value.replace(/\x1b\[[0-?]*[ -/]*[@-~]/g, '').replace(/\x1b\][^\x07]*(?:\x07|\x1b\\)/g, '');
}

function espOffset(disk) {
  const out = spawnSync('sfdisk', ['-J', disk], { encoding: 'utf8' });
  if (out.status !== 0) throw new Error(`sfdisk failed: ${out.stderr}`);
  const parts = JSON.parse(out.stdout).partitiontable.partitions;
  const esp = parts.find((p) => p.type === 'C12A7328-F81F-11D2-BA4B-00A0C93EC93B') || parts[0];
  return Number(esp.start) * 512;
}

function patchGrub(disk) {
  const offset = espOffset(disk);
  const image = `${disk}@@${offset}`;
  for (const cfg of ['EFI/fedora/grub.cfg', 'EFI/BOOT/grub.cfg']) {
    const local = path.join(DATA, 'output/TMOS/iso', path.basename(cfg));
    const get = spawnSync('mcopy', ['-o', '-i', image, `::/${cfg}`, local], { encoding: 'utf8' });
    if (get.status !== 0) throw new Error(`mcopy read ${cfg}: ${get.stderr}`);
    let text = fs.readFileSync(local, 'utf8');
    if (!text.includes('console=ttyS0')) {
      text = text.replace(/^(\s*linux\s+.*)$/m, '$1 console=ttyS0,115200n8');
      fs.writeFileSync(local, text);
    }
    const put = spawnSync('mcopy', ['-o', '-i', image, local, `::/${cfg}`], { encoding: 'utf8' });
    if (put.status !== 0) throw new Error(`mcopy write ${cfg}: ${put.stderr}`);
  }
  return offset;
}

class Serial {
  constructor(args, logPath) {
    this.transcript = '';
    this.log = fs.createWriteStream(logPath);
    this.child = spawn(args[0], args.slice(1), { stdio: ['pipe', 'pipe', 'pipe'] });
    for (const stream of [this.child.stdout, this.child.stderr]) {
      stream.on('data', (chunk) => {
        this.log.write(chunk);
        this.transcript = (this.transcript + chunk.toString('utf8')).slice(-8 * 1024 * 1024);
      });
    }
  }
  write(text) { this.child.stdin.write(text); }
  waitFor(re, timeoutMs, from = 0) {
    const matches = (text) => (re instanceof RegExp ? re.test(text) : text.includes(re));
    if (matches(this.transcript.slice(from))) return Promise.resolve();
    return new Promise((resolve, reject) => {
      const check = () => {
        if (matches(this.transcript.slice(from))) { cleanup(); resolve(); }
      };
      const timer = setTimeout(() => {
        cleanup();
        reject(new Error(`timed out waiting for ${re}; tail:\n${strip(this.transcript).slice(-2000)}`));
      }, timeoutMs);
      const exit = (code, signal) => { cleanup(); reject(new Error(`QEMU exited (${signal || code}) before ${re}`)); };
      const cleanup = () => {
        clearTimeout(timer);
        this.child.stdout.off('data', check);
        this.child.stderr.off('data', check);
        this.child.off('close', exit);
      };
      this.child.stdout.on('data', check);
      this.child.stderr.on('data', check);
      this.child.on('close', exit);
      check();
    });
  }
  async stop() {
    if (this.child.exitCode === null) this.child.kill('SIGTERM');
    await new Promise((resolve) => setTimeout(resolve, 2000));
    if (this.child.exitCode === null) this.child.kill('SIGKILL');
    this.child.stdin.end();
    await new Promise((resolve) => this.log.end(resolve));
  }
}

const CHECKS = [
  'echo "CHECK-START-$((1000))"',
  '. /etc/os-release; echo "OS $PRETTY_NAME"',
  'echo "KERNEL $(uname -r)"',
  'echo "SYSTEM $(systemctl is-system-running 2>&1)"',
  'echo "FAILED-UNITS"; systemctl --failed --no-legend 2>&1',
  'echo "GRAPHICAL $(systemctl is-active graphical.target 2>&1)"',
  'echo "SESSIONS"; loginctl list-sessions --no-legend 2>&1',
  'echo "TD-PROCESSES"; ps -eo comm= | grep -E "^(td-|tmc$|tmf$|tms$|tml$|tmt$|tmv$|tmc-server|tmf-server)" | sort -u',
  'echo "LISTEN"; ss -ltn 2>&1',
  'echo "HEALTH"; for p in 8251 8252 8253 8254 8255 8256 8257 8650; do printf "%s " "$p"; curl -sS -m 3 -o /tmp/tmos-health -w "%{http_code}" "http://127.0.0.1:$p/api/health" 2>/dev/null || printf ERR; printf " "; head -c 80 /tmp/tmos-health 2>/dev/null; printf "\\n"; done',
  'echo "LOGIND"; echo TMOSQemu2026 | sudo -S journalctl -b -u systemd-logind -n 10 --no-pager 2>&1 | tail -10',
  'echo "AUDITD"; echo TMOSQemu2026 | sudo -S journalctl -b -u auditd -n 8 --no-pager 2>&1 | tail -8',
  'echo "FIRSTBOOT"; echo TMOSQemu2026 | sudo -S journalctl -b -u tmos-first-boot-test -n 12 --no-pager 2>&1 | tail -12',
  'echo "STEAMFILES"; ls -l /opt/tmos/steam32-gl/lib/libGLX_mesa.so.0 /opt/tmos/steam/bin/Xwayland /usr/bin/steam 2>&1',
  'echo "STEAMLDD"; LD_LIBRARY_PATH=/opt/tmos/steam/lib64 ldd /opt/tmos/steam/bin/Xwayland 2>&1 | grep "not found"',
  'echo "BANNED"; rpm -q xorg-x11-server-Xwayland 2>&1 | head -1; rpm -q mesa-dri-drivers.i686 2>&1 | head -1',
  'echo "WEBVIEW"; LD_LIBRARY_PATH=/opt/tmos/lib /opt/tmos/bin/td-web-view --run --dump /tmp/tmc.ppm --title TMC /opt/tmos/apps/tmc/web/index.html && test -s /tmp/tmc.ppm && echo WEBVIEW-OK',
  'echo "TMG-ABSENT"; test ! -e /opt/tmos/apps/tmg && test ! -e /opt/tmos/apps/TMG && ! systemctl list-unit-files 2>/dev/null | grep -q tmos-tmg-server && ! ss -ltn 2>/dev/null | grep -q 8258 && echo TMG-REMOVED',
  'echo "CHECK-END-$((1000))"',
];

async function main() {
  try { fs.accessSync('/dev/kvm', fs.constants.R_OK | fs.constants.W_OK); }
  catch { throw new Error('KVM is unavailable'); }
  for (const file of [QEMU, CODE, VARS, DISK]) {
    if (!fs.statSync(file, { throwIfNoEntry: false })?.isFile()) throw new Error(`missing ${file}`);
  }
  fs.mkdirSync(path.dirname(LOG), { recursive: true });
  patchGrub(DISK);

  const serial = new Serial([
    QEMU, '-machine', 'q35,accel=kvm', '-cpu', 'max', '-smp', '4', '-m', '4096',
    '-display', 'none', '-nographic',
    '-drive', `if=pflash,format=raw,readonly=on,file=${CODE}`,
    '-drive', `if=pflash,format=raw,file=${VARS}`,
    '-drive', `if=virtio,format=raw,file=${DISK}`,
    '-nic', 'user,model=e1000', '-no-reboot',
  ], LOG);

  try {
    await serial.waitFor(/login:/, 240_000);
    serial.write('tttest\n');
    await serial.waitFor(/Password:/, 30_000);
    serial.write('TMOSQemu2026\n');
    await serial.waitFor(/[$#] /, 60_000);
    const start = serial.transcript.length;
    serial.write('echo __T0__\n');
    for (const check of CHECKS) serial.write(`${check}\n`);
    serial.write('echo __T1__\n');
    await serial.waitFor('CHECK-END-1000', 180_000, start);
    const raw = strip(serial.transcript.slice(start));
    const body = raw.slice(raw.indexOf('CHECK-START-1000') + 'CHECK-START-1000'.length,
      raw.lastIndexOf('CHECK-END-1000'));
    console.log(body.trim());
    const failed = /FAILED-UNITS\s*\n\s*\S/.test(body);
    if (failed) {
      console.error('installed-system-smoke: systemd reports failed units');
      process.exitCode = 1;
    }
  } finally {
    await serial.stop();
  }
}

main().catch((error) => {
  console.error(`installed-system-smoke: ${error.message}; log: ${LOG}`);
  process.exitCode = 1;
});