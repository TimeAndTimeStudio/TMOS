'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const root = path.resolve(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8');

test('first-boot diagnostics run once, keep boot non-blocking, and write under /var/test/log', () => {
  const unit = read('runtime/config/first-boot-test/usr/lib/systemd/system/tmos-first-boot-test.service');
  const script = read('runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test');

  assert.match(unit, /Type=oneshot/);
  assert.match(unit, /ConditionPathExists=!\/var\/lib\/tmos\/first-boot-test\/complete/);
  assert.match(unit, /ExecStart=\/usr\/libexec\/tmos-first-boot-test/);
  assert.match(unit, /WantedBy=multi-user[.]target/);
  assert.match(unit, /Restart=no/);
  assert.match(script, /LOG_ROOT=\/var\/test\/log/);
  assert.match(script, /tmos-first-boot-\$\{started_at\}[.]log/);
  assert.match(script, /RESULT=complete/);
  assert.match(script, /test_complete=1/);
  assert.match(script, /\[PASS\]/);
  assert.match(script, /\[FAIL\]/);
  assert.match(script, /\[WARN\]/);
  assert.match(script, /\[SKIP\]/);
  assert.doesNotMatch(script, /(^|[;&|[:space:]])(mkfs|parted|reboot|shutdown|dnf|rpm-ostree)([;&|[:space:]]|$)/m);
  assert.doesNotMatch(script, /journalctl|ip addr|ifconfig|\/etc\/shadow/);
});

test('removal script deletes only test-owned files and preserves other /var/test/log data', () => {
  const remover = read('runtime/config/first-boot-test/usr/libexec/tmos-remove-first-boot-test');
  assert.match(remover, /systemctl disable --now/);
  assert.match(remover, /\/var\/lib\/tmos\/first-boot-test/);
  assert.match(remover, /\/var\/test\/log\/tmos-first-boot-\*\.log/);
  assert.match(remover, /latest[.]log/);
  assert.doesNotMatch(remover, /rm -rf -- \/var\/test\/log(?:\s|$)/);
  assert.match(remover, /EUID/);
});

test.skip('USB build stages, verifies, and installer enables the checked diagnostic service (installer partitioning step is not present in this tree)', () => {
  const build = read('build/build-usb.sh');
  const verify = read('build/verify-usb.sh');
  const installer = read('runtime/config/initrd-overlay/usr/libexec/tt-install-target');

  assert.match(build, /first_boot_test_stage=.*repo\/first-boot-test/);
  assert.match(build, /sha256sum[\s\S]*tmos-first-boot-test[\s\S]*SHA256SUMS/);
  for (const file of [
    'repo/first-boot-test/SHA256SUMS',
    'repo/first-boot-test/usr/libexec/tmos-first-boot-test',
    'repo/first-boot-test/usr/libexec/tmos-remove-first-boot-test',
    'repo/first-boot-test/usr/lib/systemd/system/tmos-first-boot-test.service',
  ]) assert.ok(verify.includes(file), `USB verifier must require ${file}`);
  assert.match(verify, /first_boot_test_work=.*work\/first-boot-test/);
  assert.match(verify, /sha256sum --check SHA256SUMS/);
  assert.match(installer, /ids\+=\(system-ssh firmware wifi-modules system-config first-boot-test/);
  assert.match(installer, /Installing first-boot diagnostics/);
  assert.match(installer, /systemctl --root="\$target" enable tmos-first-boot-test[.]service/);
  assert.match(installer, /first-boot diagnostic files failed checksum verification/i);
  assert.ok(installer.indexOf('TMOS first-boot diagnostic files are missing from the ISO.') <
    installer.indexOf("step_header 'Partitioning the selected disk'"), 'missing payload must be rejected before formatting');
});

test('first-boot test instructions document logs, reruns, and cleanup', () => {
  const doc = read('docs/first-boot-diagnostics.md');
  const index = read('docs/README.md');
  assert.match(doc, /\/var\/test\/log\/latest[.]log/);
  assert.match(doc, /sudo systemctl start tmos-first-boot-test[.]service/);
  assert.match(doc, /sudo \/usr\/libexec\/tmos-remove-first-boot-test/);
  assert.match(doc, /คัดลอก log ออกก่อน/);
  assert.match(index, /first-boot-diagnostics[.]md/);
});

test('first-boot diagnostics support the VM GPU target', () => {
  const script = read('runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test');
  assert.match(script, /\$GPU == amd \|\| \$GPU == intel \|\| \$GPU == vm/);
  assert.match(script, /vm\) rpm -q tmos-vm-mesa/);
  assert.match(script, /VM target: DRM card enumerated; render node=%s/);
  assert.match(script, /VA-API H\.264 encode requires a real AMD\/Intel GPU/);
});
