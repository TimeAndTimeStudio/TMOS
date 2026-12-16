import test from 'node:test';
import assert from 'node:assert/strict';
import fsp from 'node:fs/promises';
import { ensureDiskPolicy, hasDiskPolicy } from '../../src/install-disk-policy.js';
import { createDiskPolicy, diskPolicyActions } from '../../src/disk-policy.js';

const TARGET = '/usr/share/polkit-1/actions/studio.timeandtime.tmf.disks.policy';
const ROOT = '/tmp/TMF';
const missing = () => Object.assign(new Error('Missing file'), { code: 'ENOENT' });

// Simulate the filesystem so these tests never install a system policy.
function policyStore(t, installed) {
  const files = new Map(installed === undefined ? [] : [[TARGET, installed]]);
  const state = { writes: 0, files, failRename: false };
  t.mock.method(process, 'getuid', () => 0);
  t.mock.method(fsp, 'realpath', async (value) => value);
  t.mock.method(fsp, 'lstat', async (value) => {
    if (value === TARGET && !files.has(value)) throw missing();
    return { isFile: () => true };
  });
  t.mock.method(fsp, 'access', async () => {});
  t.mock.method(fsp, 'readFile', async (value) => {
    if (!files.has(value)) throw missing();
    return files.get(value);
  });
  t.mock.method(fsp, 'open', async (value, flags, mode) => {
    assert.equal(flags, 'wx');
    assert.equal(mode, 0o644);
    files.set(value, '');
    return {
      writeFile: async (content) => { files.set(value, content); },
      chmod: async (permissions) => { assert.equal(permissions, 0o644); },
      chown: async (uid, gid) => { assert.equal(uid, 0); assert.equal(gid, 0); },
      sync: async () => {}, close: async () => {},
    };
  });
  t.mock.method(fsp, 'rename', async (from, to) => {
    if (state.failRename) throw new Error('Cannot commit policy');
    assert.equal(to, TARGET);
    files.set(to, files.get(from));
    files.delete(from);
    state.writes += 1;
  });
  t.mock.method(fsp, 'unlink', async (value) => { if (!files.delete(value)) throw missing(); });
  return state;
}

test('the manual installer installs the policy once and skips repeated installation', async (t) => {
  const state = policyStore(t);
  assert.equal(await hasDiskPolicy([ROOT]), false);
  assert.equal(await ensureDiskPolicy([ROOT]), true);
  assert.equal(await hasDiskPolicy([ROOT]), true);
  assert.equal(await ensureDiskPolicy([ROOT]), false);
  assert.equal(state.writes, 1);
  assert.ok(state.files.get(TARGET).includes('Authentication is required for TMF Reset Disk'));
});

test('the manual installer upgrades old authorization text', async (t) => {
  const old = createDiskPolicy([ROOT]).replaceAll('TMF Reset Disk', 'tmfreset');
  const state = policyStore(t, old);
  assert.equal(await ensureDiskPolicy([ROOT]), true);
  assert.equal(state.writes, 1);
  assert.ok(state.files.get(TARGET).includes('<description>TMF Reset Disk</description>'));
});

test('registering another bundle retains the first bundle without reinstalling it', async (t) => {
  const state = policyStore(t);
  await ensureDiskPolicy([ROOT]);
  const bundle = `${ROOT}/dist/tmf-0.1.1`;
  await ensureDiskPolicy([bundle]);
  const installed = state.files.get(TARGET);
  assert.equal([...installed.matchAll(/<action id=/g)].length, 16);
  assert.ok([...diskPolicyActions([ROOT]), ...diskPolicyActions([bundle])].every((action) => installed.includes(action)));
  assert.equal(await ensureDiskPolicy([ROOT]), false);
  assert.equal(state.writes, 2);
});

test('installation requires administrator authorization', async (t) => {
  const state = policyStore(t);
  t.mock.method(process, 'getuid', () => 1000);
  await assert.rejects(ensureDiskPolicy([ROOT]), /Administrator authorization/);
  assert.equal(state.writes, 0);
});

test('an installation failure retains the existing policy and cleans up temporary files', async (t) => {
  const previous = createDiskPolicy([ROOT]).replaceAll('TMF Reset Disk', 'tmfreset');
  const state = policyStore(t, previous);
  state.failRename = true;
  await assert.rejects(ensureDiskPolicy([ROOT]), /Cannot commit policy/);
  assert.equal(state.files.get(TARGET), previous);
  assert.equal(state.files.size, 1);
});
