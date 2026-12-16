import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';

const TMT_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

test('bash prompt reattaches to a restored current directory', (t) => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmt-bashrc-'));
  t.after(() => fs.rmSync(root, { recursive: true, force: true }));
  const cwd = path.join(root, 'working-directory');
  fs.mkdirSync(cwd);

  const script = [
    'cd -- "$1"',
    'source "$2"',
    'OLDPWD=/tmp/tmt-oldpwd; export OLDPWD',
    'rm -rf -- "$1"',
    'mkdir -- "$1"',
    'printf restored > "$1/marker"',
    '__tmt_refresh_cwd',
    'test "$PWD" = "$1"',
    'test "$OLDPWD" = /tmp/tmt-oldpwd',
    'cat marker',
  ].join('\n');
  const result = spawnSync('/bin/bash', ['--noprofile', '-c', script, 'tmt-test', cwd, path.join(TMT_ROOT, 'web/tmt.bashrc')], {
    encoding: 'utf8',
  });

  assert.equal(result.status, 0, result.stderr);
  assert.equal(result.stdout, 'restored');
});
