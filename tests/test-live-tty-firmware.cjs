#!/usr/bin/env node
'use strict';

// The live installer is TTY-only. It must not carry GPU firmware or load GPU
// drivers; the installer detects the target GPU from PCI IDs instead.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const read = file => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('live initramfs and live root carry no GPU firmware', () => {
  const initrd = read('build/build-initramfs.sh');
  const live = read('build/build-live-root.sh');
  assert.match(initrd, /prune-firmware[.]sh" "\$FIRMWARE_STAGE" off none off/);
  assert.match(initrd, /--omit-drivers "zram snd snd_hda_intel snd_usb_audio r8169 e1000 e1000e virtio_net amdgpu i915 /);
  assert.match(live, /prune-firmware[.]sh" "\$ROOTFS\/usr\/lib\/firmware" off none off/);
});

test('live media has no audio drivers and no network check', () => {
  const live = read('build/build-live-root.sh');
  const initrd = read('build/build-initramfs.sh');
  const installer = read('installer/src/main.c');
  const service = read('runtime/config/live-root/etc/systemd/system/tt-installer.service');
  assert.match(live, /kernel\/sound/);
  assert.match(live, /drivers\/soundwire/);
  assert.match(initrd, /snd snd_hda_intel snd_usb_audio/);
  assert.doesNotMatch(installer, /attempt_wired_dhcp|nmcli|Wired network/);
  assert.doesNotMatch(service, /NetworkManager/);
});

test('the live installer paints before Plymouth releases the VT', () => {
  const service = read('runtime/config/live-root/etc/systemd/system/tt-installer.service');
  assert.match(service, /Before=plymouth-quit[.]service plymouth-quit-wait[.]service/);
  assert.doesNotMatch(service, /After=[^\n]*plymouth-quit[.]service/);
  assert.match(service, /TTYReset=no/);
  const dropin = read('runtime/config/live-root/etc/systemd/system/plymouth-quit.service.d/10-tmos-installer-delay.conf');
  assert.match(dropin, /ExecStartPre=\/bin\/sleep 1/);
  const live = read('build/build-live-root.sh');
  assert.match(live, /10-tmos-installer-delay[.]conf/);
});

test('the installer wipes the boot log before painting the TUI', () => {
  const service = read('runtime/config/live-root/etc/systemd/system/tt-installer.service');
  assert.match(service, /printf "\\033\[H\\033\[2J\\033\[3J" >\/dev\/tty1/);
  const main = read('installer/src/main.c');
  const alt = main.indexOf('\\033[?1049h');
  const wipe = main.lastIndexOf('\\033[H\\033[2J\\033[3J', alt);
  assert.ok(wipe >= 0 && wipe < alt, 'the normal screen is cleared before the alternate screen');
});

test('installed target keeps SOF audio firmware when audio is on', () => {
  const pruning = read('build/prune-firmware.sh');
  assert.match(pruning, /audio_policy=\$\{7:-on\}/);
  assert.match(pruning, /sof\|sof-tplg\) \[\[ \$audio_policy == off \]\] \|\| continue/);
});

test('live policy blacklists amdgpu and i915', () => {
  const policy = read('runtime/config/gpu-policy/live/etc/modprobe.d/tmos-gpu-policy.conf');
  assert.match(policy, /^blacklist amdgpu$/m);
  assert.match(policy, /^blacklist i915$/m);
  assert.match(policy, /^install amdgpu \/bin\/false$/m);
  assert.match(policy, /^install i915 \/bin\/false$/m);
});

test('installer detects the target GPU from PCI IDs without a driver', () => {
  const main = read('installer/src/main.c');
  assert.match(main, /opendir\("\/sys\/bus\/pci\/devices"\)/);
  assert.match(main, /strncmp\(class_buf, "0x03", 4U\) == 0/);
  assert.doesNotMatch(main, /opendir\("\/sys\/class\/drm"\)/);
});

test('verify-usb rejects GPU firmware in the live root', () => {
  const verifier = read('build/verify-usb.sh');
  assert.match(verifier, /GPU firmware is still present in the TTY-only live root/);
  assert.match(verifier, /network\/audio firmware or drivers are present/);
  assert.match(verifier, /live GPU policy does not blacklist amdgpu\/i915/);
});
