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

