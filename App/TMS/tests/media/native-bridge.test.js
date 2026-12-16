import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';

test('native bridge guard accepts the current wire protocols and rejects old or missing shells', () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-bridge-version-'));
  const binary = path.join(directory, 'tms');
  const checker = path.resolve('App/TMS/scripts/check-native-bridge.sh');
  const write = text => { fs.writeFileSync(binary, text, { mode: 0o755 }); };
  const run = () => spawnSync(checker, [binary], { encoding: 'utf8' });
  try {
    write('#!/usr/bin/env bash\n[[ "$1" == --version-tms-media ]] || exit 2\nprintf "TMS_GPU_BRIDGE=3 preview=3 overlay=2\\n"\n');
    assert.equal(run().status, 0);
    write('#!/usr/bin/env bash\nprintf "TMS_GPU_BRIDGE=2 preview=2 overlay=2\\n"\n');
    assert.notEqual(run().status, 0, 'Old top-layer preview bridge must be rebuilt');
    write('#!/usr/bin/env bash\nprintf "TMS_GPU_BRIDGE=1 preview=1 overlay=1\\n"\n');
    const stale = run();
    assert.equal(stale.status, 1);
    assert.match(stale.stderr, /rebuild the TMS Chromium shell/);
    fs.unlinkSync(binary);
    assert.equal(run().status, 1);
  } finally { fs.rmSync(directory, { recursive: true, force: true }); }
});
