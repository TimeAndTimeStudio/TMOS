'use strict';

// Settings > Users must expose only the current account's Name, Password and
// Automatic Login rows. Language and Add User stay out of the panel.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const patcher = fs.readFileSync(
    path.join(ROOT, 'runtime/config/desktop/usr/libexec/tmos-patch-user-settings'), 'utf8');
const gnome = fs.readFileSync(
    path.join(ROOT, 'runtime/config/install/desktop.sh'), 'utf8');

test('the user-settings patcher hides Language and Add User', () => {
  assert.match(patcher, /id="language_row"/);
  assert.match(patcher, /id="add_user_button_row"/);
  assert.match(patcher, /id="other_users_group"/);
  assert.match(patcher, /id="user_list"/);
  assert.match(patcher, /id="auto_login_row"/);
  assert.match(patcher, /property name="visible">false/);
  assert.match(patcher, /\.gresource\.cc_system/);
  assert.match(patcher, /section_offset/);
});

test('GNOME installation runs the user-settings patcher', () => {
  assert.match(gnome, /\/usr\/libexec\/tmos-patch-user-settings/);
  assert.match(gnome, /Could not hide the Language and Add User rows/);
});

test('useradd/adduser are replaced by the TMOS block wrapper', () => {
  const wrapper = fs.readFileSync(
      path.join(ROOT, 'runtime/config/desktop/usr/libexec/tmos-block-useradd'), 'utf8');
  assert.match(wrapper, /creating additional user accounts is disabled/);
  assert.match(gnome, /mv \/usr\/sbin\/useradd \/usr\/sbin\/useradd\.tmos-real/);
  assert.match(gnome, /install -m 0755 \/usr\/libexec\/tmos-block-useradd \/usr\/sbin\/useradd/);
});