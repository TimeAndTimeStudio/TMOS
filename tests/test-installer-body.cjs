'use strict';
// The installer must create and mount the target itself. This test restores the
// contract that the QEMU install gate exercises end-to-end.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const script = fs.readFileSync(
  path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');

test('the installer partitions a GPT disk labelled TMOS', () => {
  assert.match(script, /mklabel gpt/);
  assert.match(script, /mkpart TMOS_EFI fat32/);
  assert.match(script, /name 1 TMOS_EFI/);
  assert.match(script, /mkpart TMOS ext4/);
  assert.match(script, /name 2 TMOS/);
  assert.match(script, /mkfs[.]vfat[^\n]*-n TMOS_EFI/);
  assert.match(script, /mkfs[.]ext4[^\n]*-L TMOS/);
});

test('the installer mounts the target and records both UUIDs', () => {
  assert.match(script, /mount "\$root_part" "\$target"/);
  assert.match(script, /mount "\$esp_part" "\$target\/boot\/efi"/);
  assert.match(script, /root_uuid=\$\(blkid/);
  assert.match(script, /esp_uuid=\$\(blkid/);
  assert.match(script, /root=UUID=\$root_uuid/);
  assert.match(script, /--fs-uuid --set=root \$esp_uuid/);
});

test('the installer performs the base transaction and creates the user', () => {
  assert.match(script, /etc\/yum[.]repos[.]d\/tmos-local[.]repo/);
  assert.match(script, /install "\$\{base_packages\[@\]\}" tmos-logos/);
  assert.match(script, /useradd -m -G wheel/);
  assert.match(script, /chpasswd/);
  assert.match(script, /step_header 'Partitioning the selected disk'/);
  assert.match(script, /step_header 'Installing the base system'/);
  assert.match(script, /step_header 'Creating the initial user account'/);
});
