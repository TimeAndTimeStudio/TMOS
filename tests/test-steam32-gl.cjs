'use strict';

// Steam is a self-contained bundle: the 32-bit GL stack and (when shipped) the
// Xwayland runtime live under /opt/tmos; no i686/X11 package may be installed
// into the system. The launcher wrapper is the only consumer.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');

const ROOT = path.join(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('build-usb builds the Steam bundle before the repo index and drops its inputs', () => {
  const usb = read('build/build-usb.sh');
  const bundle = usb.indexOf('build-steam32-gl.sh');
  const createrepo = usb.indexOf('createrepo_c --quiet "${group_args[@]}"');
  assert.ok(bundle > 0 && createrepo > bundle,
    'the bundle must be built before the Fedora repo index is generated');
  assert.match(usb, /steam32-gl[.]source-rpms/);
  assert.match(usb, /rm -f -- "\$FEDORA_REPO\/\$steam_src_rpm"/);
  assert.match(usb, /steam-launcher[.]tar[.]gz/);
  assert.match(usb, /build-steam-xwayland[.]sh/);
});

test('the bundle builder prunes VM drivers and records its inputs', () => {
  const script = read('build/build-steam32-gl.sh');
  assert.match(script, /for driver in radeonsi iris\b/);
  assert.doesNotMatch(script, /crocus/);
  assert.match(script, /llvmpipe_dri[.]so/);
  assert.match(script, /swrast_dri[.]so/);
  assert.match(script, /vmwgfx_dri[.]so/);
  assert.match(script, /virtio_gpu_dri[.]so/);
  assert.match(script, /steam32-gl[.]source-rpms/);
  assert.match(script, /steam32-gl[.]tar[.]gz[.]sha256/);
});

test('the i686 inputs are download-only and never installed by the desktop', () => {
  const inputs = read('config/packages/steam-bundle.txt');
  for (const name of ['mesa-libGL.i686', 'mesa-dri-drivers.i686', 'libglvnd-glx.i686',
    'llvm-libs.i686', 'libstdc++.i686', 'libxcb.i686']) {
    assert.match(inputs, new RegExp(`^${name.replace(/[.+]/g, '\\$&')}$`, 'm'));
  }
  const desktop = read('runtime/config/install/desktop.sh');
  assert.doesNotMatch(desktop, /dnf[^\n]*[.]i686/);
  assert.doesNotMatch(read('config/packages/desktop-profile.txt'), /^mesa-libGL[.]i686$/m);
  assert.match(read('build/resolve-packages.sh'), /config\/packages\/steam-bundle[.]txt/);
});

test('desktop.sh installs the bundle and the wrapper exposes only the bundle', () => {
  const desktop = read('runtime/config/install/desktop.sh');
  assert.match(desktop, /tar -xzf "\$media\/steam32-gl[.]tar[.]gz" -C \/opt\/tmos/);
  assert.match(desktop, /bin_steam[.]sh/);
  assert.match(desktop, /LD_LIBRARY_PATH="\$bundle\/lib/);
  assert.match(desktop, /LIBGL_DRIVERS_PATH="\$bundle\/lib\/dri"/);
  assert.match(desktop, /LIBGLX_VENDOR_LIBRARY_NAME=mesa/);
  assert.match(desktop, /Xwayland/);
  assert.match(desktop, /\$steam_root\/bin\/Xwayland/);
  assert.match(desktop, /XKB_CONFIG_ROOT/);
  assert.match(desktop, /steam-xwayland[.]tar[.]gz/);
});

test('verify-usb rejects leaked 32-bit GL packages and checks the archives', () => {
  const verify = read('build/verify-usb.sh');
  assert.match(verify, /repo\/install\/steam32-gl[.]tar[.]gz/);
  assert.match(verify, /repo\/install\/steam-launcher[.]tar[.]gz/);
  assert.match(verify, /steam32-gl\/lib\/dri\/radeonsi_dri[.]so/);
  assert.match(verify, /steam32-gl\/share\/tmos\/steam32-gl-manifest[.]json/);
  assert.match(verify, /32-bit GL packages leaked into the offline snapshot/);
  assert.match(verify, /steam-launcher\/bin_steam[.]sh/);
  assert.match(verify, /steam\/bin\/Xwayland/);
  assert.match(verify, /Xwayland must not be installed/);
});