'use strict';

// The installed timezone is fixed to Bangkok (UTC+7). It is written both as
// the /etc/localtime symlink and as /etc/timezone, auto-timezone is locked in
// dconf, and timedated refuses timezone changes.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const install = fs.readFileSync(
    path.join(ROOT, 'runtime/config/install/desktop.sh'), 'utf8');
const target = fs.readFileSync(
    path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
const rule = fs.readFileSync(
    path.join(ROOT,
        'runtime/config/desktop/etc/polkit-1/rules.d/70-tmos-timezone-lock.rules'),
    'utf8');

test('the installed system writes Bangkok as localtime and /etc/timezone', () => {
  assert.match(install,
    /ln -snf \/usr\/share\/zoneinfo\/Asia\/Bangkok \/etc\/localtime/);
  assert.match(install, /printf 'Asia\/Bangkok\\n' >\/etc\/timezone/);
  assert.match(target,
    /ln -snf \/usr\/share\/zoneinfo\/Asia\/Bangkok "\$target\/etc\/localtime"/);
  assert.match(target, /printf 'Asia\/Bangkok\\n' >"\$target\/etc\/timezone"/);
});

test('automatic timezone is disabled and locked in dconf', () => {
  assert.match(install, /automatic-timezone=false/);
  assert.match(install,
    /\/org\/gnome\/desktop\/datetime\/automatic-timezone/);
});

test('timedated refuses timezone changes', () => {
  assert.match(rule,
    /action[.]id === 'org[.]freedesktop[.]timedate1[.]set-timezone'/);
  assert.match(rule, /return polkit[.]Result[.]NO;/);
});
