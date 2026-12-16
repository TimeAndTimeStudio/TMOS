'use strict';

// The Steam client is 32-bit; TMOS keeps the x86_64-only tmesa stack and ships
// a self-contained GL bundle that only the Steam wrapper exposes.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');

const ROOT = path.join(__dirname, '..');
const read = file => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('build-usb builds the Steam 32-bit GL bundle and drops its source RPMs', () => {
  const buildUsb = read('build/build-usb.sh');
  const bundle = buildUsb.indexOf('build/build-steam32-gl.sh');
  const createrepo = buildUsb.indexOf('createrepo_c --quiet --groupfile');
  assert.ok(bundle > 0 && createrepo > bundle,
    'the bundle must be built before the Fedora repo index is generated');
  assert.match(buildUsb, /steam32-gl[.]source-rpms/);
  assert.match(buildUsb, /rm -f -- "\$FEDORA_REPO\/\$steam32_source_rpm"/);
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

test('gnome.sh installs the bundle and wraps only the Steam launcher', () => {
  const gnome = read('runtime/config/install/desktop.sh');
  assert.match(gnome, /install -m 0755 steam-launcher\/bin_steam[.]sh \/usr\/lib\/steam\/bin_steam[.]sh/);
  assert.match(gnome, /tar -xzf \/var\/tmp\/tmos-steam32-gl[.]tar[.]gz -C \/opt\/tmos/);
  assert.match(gnome, /LD_LIBRARY_PATH="\$bundle\/lib\$\{LD_LIBRARY_PATH:\+:\$LD_LIBRARY_PATH\}"/);
  assert.match(gnome, /LIBGL_DRIVERS_PATH="\$bundle\/lib\/dri"/);
  assert.match(gnome, /LIBGLX_VENDOR_LIBRARY_NAME=mesa/);
  assert.match(gnome, /exec \/usr\/lib\/steam\/bin_steam[.]sh "\$@"/);
  assert.match(gnome, /\/opt\/tmos\/steam32-gl\/lib\/libGL[.]so[.]1/);
});

test('the payload carries the i686 bundle inputs but not as installed packages', () => {
  const profile = read('config/packages/desktop-profile.txt');
  for (const name of ['mesa-libGL.i686', 'mesa-dri-drivers.i686', 'libglvnd-glx.i686',
    'llvm-libs.i686', 'libstdc++.i686', 'libxcb.i686']) {
    assert.match(profile, new RegExp(`^${name.replace(/[.+]/g, '\\$&')}$`, 'm'));
  }
  const gnome = read('runtime/config/install/desktop.sh');
  assert.doesNotMatch(gnome, /^\s+mesa-libGL\.i686\s*$/m,
    'the i686 Mesa stack must not be installed as system packages');
});

test('verify-usb requires only libraries the bundle actually ships', () => {
  const verify = read('build/verify-usb.sh');
  assert.match(verify, /steam32-gl\/lib\/libstdc\+\+\.so\.6/);
  assert.doesNotMatch(verify, /steam32-gl\/lib\/libX11-xcb\.so\.1/,
    'libX11-xcb comes from the Steam runtime, not the bundle');
  assert.match(verify, /libgallium-/);
});

test('verify-usb checks the bundle contents and the wrapper environment', () => {
  const verify = read('build/verify-usb.sh');
  assert.match(verify, /repo\/install\/steam32-gl[.]tar[.]gz/);
  assert.match(verify, /steam32-gl\/lib\/libGLX_mesa[.]so[.]0/);
  assert.match(verify, /llvmpipe\|swrast\|vmwgfx\|virtio/);
  assert.match(verify, /\/usr\/lib\/steam\/bin_steam[.]sh/);
  assert.match(verify, /LIBGL_DRIVERS_PATH="\$bundle\/lib\/dri"/);
});
