import test from 'node:test';
import assert from 'node:assert/strict';
import { listKmsDisplays } from '../../src/kms/displays.js';
import { createApiRouter } from '../../src/server/routes.js';
import { createDesktopCapture } from '../../src/scenes/desktop-capture.js';

test('KMS display discovery invokes the packaged client and validates its response', async () => {
  let call;
  const result = await listKmsDisplays({
    client: '/bundle/tools/tms-kms-client',
    run: async (...args) => { call = args; return { stdout: JSON.stringify({
      backend: 'drm-kms', displays: [{ id: '000000010000002a', connector: 'DP-1', width: 1920, height: 1080, refreshMilliHz: 60000 }],
    }) }; },
  });
  assert.equal(call[0], '/bundle/tools/tms-kms-client');
  assert.deepEqual(call[1], ['--list']);
  assert.deepEqual(result, {
    backend: 'drm-kms',
    displays: [{ id: '000000010000002a', connector: 'DP-1', width: 1920, height: 1080, refreshMilliHz: 60000 }],
  });
});

test('KMS display discovery reports a missing broker as unavailable', async () => {
  await assert.rejects(listKmsDisplays({ run: async () => { throw Object.assign(new Error('not installed'), { stderr: 'service unavailable' }); } }),
    error => error.code === 'KMS_DISPLAY_LIST_FAILED' && error.status === 503 && /service unavailable/.test(error.message));
});

test('KMS display discovery rejects malformed IDs and modes', async () => {
  for (const display of [
    { id: '../../etc/passwd', connector: 'DP-1', width: 1920, height: 1080, refreshMilliHz: 60000 },
    { id: '000000010000002a', connector: 'DP-1', width: 0, height: 1080, refreshMilliHz: 60000 },
  ]) {
    await assert.rejects(listKmsDisplays({ run: async () => ({ stdout: JSON.stringify({ backend: 'drm-kms', displays: [display] }) }) }),
      /invalid display record/);
  }
});

test('desktop capture exposes KMS display discovery through the existing API router', async () => {
  const desktop = createDesktopCapture({
    kmsClient: '/bundle/tools/tms-kms-client',
    execFileFn: async (file, args) => {
      assert.equal(file, '/bundle/tools/tms-kms-client');
      assert.deepEqual(args, ['--list']);
      return { stdout: JSON.stringify({ backend: 'drm-kms', displays: [] }) };
    },
  });
  const router = createApiRouter({ stream: {}, desktop });
  const response = await router.match('GET', '/api/desktop/displays').handler({});
  assert.deepEqual(response, { backend: 'drm-kms', displays: [] });
});
