#!/usr/bin/env node
'use strict';

// Intel i5 gen 3 (Ivy Bridge) is supported by the console-only Server profile.
// The live/installer console uses tty + simpledrm/efifb, and the installed
// system loads the kernel i915 module from /usr/lib/modules after root. The
// Server profile must not force i915 into the initramfs or install a desktop
// graphics stack.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const installer = fs.readFileSync(
  path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'),
  'utf8');
const intelStatus = fs.readFileSync(
  path.join(ROOT, 'docs/intel-support-status.md'), 'utf8');

test('Server profile stays console-only', () => {
  assert.match(installer,
    /Minimal and server profiles do not install a graphics stack; use --gpu=none/);
  assert.match(installer,
    /if \[\[ \$graphics_enabled == on \]\]; then[\s\S]*?gpu_firmware_policy=\$install_gpu/);
});

test('Server does not force a GPU driver into its initramfs', () => {
  assert.doesNotMatch(installer,
    /elif \[\[ \$install_profile == server \]\]; then[\s\S]*?forced_boot_drivers\+=\(["']i915["']\)/);
  assert.doesNotMatch(installer,
    /Including i915 in the server initramfs/);
});

test('i5 Ivy Bridge console support is documented', () => {
  assert.match(intelStatus, /i5 gen 3|Ivy Bridge/);
  assert.match(intelStatus, /server/i);
  assert.match(intelStatus, /i915/);
});

test('server app data root is traversable by the service user', () => {
  assert.match(installer,
    /install -d -m 0755 "\$target\/var\/lib\/tmos"/);
});
