'use strict';

// The first-boot hardware check writes one report that can be copied off a
// machine after booting TMOS on real hardware (TMS KMS, TMV export, VA-API).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8');

const SCRIPT = 'runtime/config/first-boot-test/usr/libexec/tmos-first-boot-check';
const SERVICE = 'runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.service';
const TIMER = 'runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-check.timer';

test('the hardware check writes one fixed log and runs once', () => {
  const script = read(SCRIPT);
  assert.match(script, /LOG=\$\{TMOS_FIRST_BOOT_CHECK_LOG:-\/var\/log\/tmos-first-boot-check[.]log\}/);
  assert.match(script, /STATE=\/var\/lib\/tmos\/first-boot-check/);
  assert.match(script, /--force/);
  assert.match(script, /complete[.]tmp/);
  assert.match(script, /RESULT=PASS/);
  assert.match(script, /RESULT=FAIL/);
  assert.match(script, /RESULT=SKIP/);
  assert.match(script, /uname -n/);
  assert.match(script, /SUMMARY pass=/);
});

test('the check probes VA-API, an active Wayland session, TMS KMS, and TMV export', () => {
  const script = read(SCRIPT);
  assert.match(script, /VA-API H[.]264 encode/);
  assert.match(script, /-vaapi_device "\$RENDER"/);
  assert.match(script, /tms-kms-client/);
  assert.match(script, /--list/);
  assert.match(script, /--capture/);
  assert.match(script, /TMV export/);
  assert.match(script, /export_status=done/);
  assert.match(script, /TMV_VAAPI_DEVICE=/);
  assert.match(script, /PROFILE=server/);
  assert.match(script, /Plymouth visual gap/);
  // The GDM greeter session must not be mistaken for the logged-in user.
  assert.match(script, /gdm-greeter/);
  assert.match(script, /suid >= 1000/);
});

test('the check is started by a timer so it cannot block boot', () => {
  const service = read(SERVICE);
  const timer = read(TIMER);
  assert.match(service, /Type=oneshot/);
  assert.match(service, /ExecStart=\/usr\/libexec\/tmos-first-boot-check/);
  assert.match(service, /ConditionPathExists=!\/var\/lib\/tmos\/first-boot-check\/complete/);
  assert.doesNotMatch(service, /WantedBy=multi-user[.]target/);
  assert.match(timer, /OnBootSec=45s/);
  assert.match(timer, /Unit=tmos-first-boot-check[.]service/);
  assert.match(timer, /WantedBy=timers[.]target/);
});

test('installer, media staging, and verifier carry the new check', () => {
  const installer = read('runtime/config/initrd-overlay/usr/libexec/tt-install-target');
  const build = read('build/build-usb.sh');
  const verify = read('build/verify-usb.sh');
  assert.match(installer, /tmos-first-boot-check/);
  assert.match(installer, /enable tmos-first-boot-check[.]timer/);
  assert.match(installer, /is-enabled tmos-first-boot-check[.]timer/);
  assert.match(build, /usr\/libexec\/tmos-first-boot-check/);
  assert.match(build, /usr\/lib\/systemd\/system\/tmos-first-boot-check[.]service/);
  assert.match(build, /usr\/lib\/systemd\/system\/tmos-first-boot-check[.]timer/);
  assert.match(verify, /repo\/first-boot-test\/usr\/libexec\/tmos-first-boot-check/);
  assert.match(verify, /OnBootSec=45s/);
});

test('the opt-out remover also deletes the hardware check', () => {
  const remover = read('runtime/config/first-boot-test/usr/libexec/tmos-remove-first-boot-test');
  assert.match(remover, /tmos-first-boot-check[.]timer/);
  assert.match(remover, /\/var\/lib\/tmos\/first-boot-check/);
  assert.match(remover, /\/var\/log\/tmos-first-boot-check[.]log/);
});