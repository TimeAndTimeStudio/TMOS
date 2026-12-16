'use strict';

// Regression guards for the installer failure seen on 2026-11-17:
// removing the bundled fonts with `dnf remove` also removed fontconfig (which
// Requires font(:lang=en)), and with it GTK/GNOME Shell/gnome-settings-daemon.
// The GNOME profile then aborted at the media-keys schema.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const read = file => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('font pruning cannot cascade into the GNOME stack', () => {
  const text = read('runtime/config/install/desktop.sh');
  assert.doesNotMatch(text, /run_dnf remove[^\n]*installed_font_packages/);
  assert.match(text, /rpm -e --nodeps --allmatches "\$\{installed_font_packages\[@\]\}"/);
  assert.match(text, /fontconfig Requires font\(:lang=en\)/);
  assert.match(text, /for required_package in fontconfig gdm gnome-shell gnome-settings-daemon; do/);
  assert.match(text, /GNOME component was removed during font cleanup/);
});

test('the keybinding step refreshes schemas and survives a missing schema', () => {
  const text = read('runtime/config/install/desktop.sh');
  assert.match(text, /glib-compile-schemas \/usr\/share\/glib-2\.0\/schemas/);
  assert.match(text, /Skipping unavailable GNOME keybinding schema/);
  assert.doesNotMatch(text, /Could not enumerate GNOME keybindings in schema/);
});

test('the installed system uses simpledrm in initramfs, defers native GPU, and disables fbdev on GNOME', () => {
  const target = read('runtime/config/initrd-overlay/usr/libexec/tt-install-target');
  const grub = target.slice(target.indexOf('cat >"$target/etc/default/grub"'));
  assert.doesNotMatch(grub, /plymouth\.use-simpledrm/);
  assert.match(grub, /vt\.global_cursor_default=0/);
  assert.doesNotMatch(grub, /GRUB_TERMINAL_OUTPUT=gfxterm/);
  assert.match(grub, /GRUB_GFXMODE=auto/);
  assert.match(grub, /drm_kms_helper\.fbdev_emulation=0/);
  assert.match(grub, /drm_client_lib\.active=none/);
  assert.match(target, /UseSimpledrm=%s/);
  assert.match(target, /plymouth_simpledrm=2/);
  assert.match(target, /tmos-load-gpu\.service/);
  assert.match(target, /amd\|intel\) gpu_initramfs_drivers=\(\)/);
  assert.match(target, /dracut_omit_drivers\+=" amdgpu i915"/);
});

test('the live installer uses simpledrm for Plymouth and hides the cursor', () => {
  assert.doesNotMatch(read('build/build-usb.sh'), /plymouth\.use-simpledrm/);
  assert.match(read('build/build-usb.sh'), /vt\.global_cursor_default=0/);
  // The live media deliberately ships no native GPU driver/firmware, so
  // Plymouth must accept the firmware framebuffer immediately instead of
  // waiting DeviceTimeout seconds for an amdgpu/i915 device that never appears.
  for (const file of [
    'runtime/config/initrd-overlay/etc/plymouth/plymouthd.conf',
    'runtime/config/live-root/etc/plymouth/plymouthd.conf',
    'runtime/config/initrd-overlay/usr/share/plymouth/plymouthd.defaults',
  ]) {
    assert.match(read(file), /^UseSimpledrm=2$/m);
  }
  const initrd = read('build/build-initramfs.sh');
  assert.match(initrd, /--force-drivers "simpledrm /);
  assert.match(initrd, /--omit-drivers "[^"]*amdgpu i915/);
});
