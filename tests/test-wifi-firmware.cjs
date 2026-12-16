'use strict';

// Fedora 45 split Realtek Wi-Fi firmware out of linux-firmware. The N100
// RTL8821CE needs realtek-firmware, otherwise rtw88 fails to request its
// firmware and Wi-Fi never comes up.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const installer = fs.readFileSync(
    path.join(__dirname, '../runtime/config/initrd-overlay/usr/libexec/tt-install-target'),
    'utf8');

test.skip('Wi-Fi installs Realtek firmware and verifies the RTL8821CE file', () => {
  assert.match(installer,
    /packages\+=\(wpa_supplicant NetworkManager-wifi linux-firmware realtek-firmware\)/);
  assert.match(installer,
    /rpm --root "\$target" -q realtek-firmware/);
  assert.match(installer,
    /firmware_present "\$target\/usr\/lib\/firmware\/rtw88\/rtw8821c_fw[.]bin[*]"/);
});
