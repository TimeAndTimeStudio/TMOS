'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');

function check(host, target, arch = 'x86_64') {
  return spawnSync('bash', ['-c', [
    `source ${JSON.stringify(path.join(ROOT, 'build/host-target-policy.sh'))}`,
    `tmos_assert_host_target_fedora ${JSON.stringify(String(host))} ${JSON.stringify(String(target))} ${JSON.stringify(arch)}`,
  ].join('; ')], { encoding: 'utf8' });
}

test('matching Fedora 44 and 45 x86_64 build hosts are accepted', () => {
  assert.equal(check(44, 44).status, 0);
  assert.equal(check(45, 45).status, 0);
});

test('cross-release target and non-x86_64 host fail before compilation', () => {
  const mismatch = check(44, 45);
  assert.notEqual(mismatch.status, 0);
  assert.match(mismatch.stderr, /guest Fedora 44 does not match selected target Fedora 45/);

  const wrongArch = check(45, 45, 'aarch64');
  assert.notEqual(wrongArch.status, 0);
  assert.match(wrongArch.stderr, /require an x86_64 host/);
});

test('Fedora releases older than 44 are rejected', () => {
  const result = check(43, 43);
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /require Fedora 44 or newer/);
});
