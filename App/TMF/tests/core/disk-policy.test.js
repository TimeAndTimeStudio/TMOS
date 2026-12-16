import test from 'node:test';
import assert from 'node:assert/strict';
import { createDiskPolicy, diskPolicyActions, DISK_ACTION_SCRIPTS, DISK_ACTION_LABELS } from '../../src/disk-policy.js';

test('authorization messages use only the action name while executable paths remain exact', () => {
  const root = '/tmp/TMF bundle';
  const actions = diskPolicyActions([root, root]);
  assert.equal(actions.length, 8);
  for (const [i, [action, name]] of Object.entries(DISK_ACTION_SCRIPTS).entries()) {
    assert.ok(actions[i].includes(`<description>${DISK_ACTION_LABELS[action]}</description>`));
    assert.ok(actions[i].includes(`<message>Authentication is required for ${DISK_ACTION_LABELS[action]}</message>`));
    assert.ok(actions[i].includes(`<annotate key="org.freedesktop.policykit.exec.path">${root}/src/disk-actions/${name}</annotate>`));
    assert.ok(actions[i].includes('<allow_active>auth_admin</allow_active>'));
    assert.ok(actions[i].includes('<allow_any>no</allow_any>'));
    assert.ok(actions[i].includes('<allow_inactive>no</allow_inactive>'));
    assert.ok(!actions[i].includes('auth_admin_keep'));
  }
});

test('source and installed bundles have distinct policy action ids', () => {
  const policy = createDiskPolicy(['/tmp/TMF', '/tmp/TMF/dist/tmf-0.1.1']);
  const ids = [...policy.matchAll(/<action id="([^"]+)"/g)].map((match) => match[1]);
  assert.equal(ids.length, 16);
  assert.equal(new Set(ids).size, 16);
  for (const match of policy.matchAll(/<(?:message|description)>([^<]+)</g)) {
    assert.ok(!match[1].includes('/'));
    assert.ok(!match[1].includes('$('));
  }
});

test('bundle paths are escaped as XML text', () => {
  const policy = createDiskPolicy([`/tmp/TMF & <data> "name" 'test'`]);
  assert.ok(policy.includes('/tmp/TMF &amp; &lt;data&gt; &quot;name&quot; &apos;test&apos;/src/disk-actions/tmfreset'));
});
