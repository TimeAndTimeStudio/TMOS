'use strict';

// The offline installer runs one dnf5 transaction for the base system. A
// snapshot where libgpg-error owns /usr/lib64/libgpgme.so.11 (or where
// pkgconf-pkg-config is absent for libgpg-error-devel) fails every install, so
// resolve-packages.sh must reject it before the image is assembled.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const resolver = fs.readFileSync(
  path.join(__dirname, '..', 'build/resolve-packages.sh'),
  'utf8'
);

test('the RPM snapshot requires pkgconf-pkg-config for libgpg-error-devel', () => {
  assert.match(resolver, /pkgconf-pkg-config-\[0-9\]\*\.rpm/);
  assert.match(resolver, /pkgconf-pkg-config x86_64 RPM is missing/);
});

test('libgpg-error may not own any libgpgme library', () => {
  assert.match(resolver, /libgpg-error-\[0-9\]\*\.x86_64\.rpm/);
  assert.match(resolver, /\^\/usr\/lib\(64\)\?\/libgpgme\[\.\]so/);
  assert.match(resolver, /owns libgpgme; it conflicts with gpgme/);
});

test('gpgme and libgpg-error file lists are compared for overlaps', () => {
  assert.match(resolver, /comm -12/);
  assert.match(resolver, /FILEMODES/);
  assert.match(resolver, /own the same files/);
});

test('large build temp trees stay on the guest disk, not tmpfs', () => {
  for (const file of [
    'build-gnome-keyring-rpm.sh',
    'build-steam32-gl.sh',
    'prune-initramfs-firmware.sh',
  ]) {
    const text = fs.readFileSync(path.join(__dirname, '..', 'build', file), 'utf8');
    assert.doesNotMatch(text, /mktemp -d "\$\{TMPDIR:-\/tmp\}/, file);
    assert.match(text, /TMOS_DATA_ROOT/, file);
  }
});
