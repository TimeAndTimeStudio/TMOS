import test from 'node:test';
import assert from 'node:assert/strict';
import { mediaRuntimeEnv } from '../../src/media/runtime-env.js';

test('screen and Android media use canonical preview and overlay sockets with a clean loader', () => {
  const env = mediaRuntimeEnv({ env: { LD_PRELOAD: '/bad', TMS_KMS_PREVIEW_SOCKET: '/bad/preview',
    TMS_KMS_OVERLAY_SOCKET: '/bad/overlay' }, runtimeDir: '/run/user/1000', uid: 1000 });
  assert.equal(env.TMS_KMS_PREVIEW_SOCKET, '/run/user/1000/tms-kms-preview-1000.sock');
  assert.equal(env.TMS_KMS_OVERLAY_SOCKET, '/run/user/1000/tms-kms-overlay-1000.sock');
  assert.equal(env.TMS_MEDIA_STATUS_FD, '3');
  assert.equal(env.LD_LIBRARY_PATH, '/usr/lib64:/usr/lib');
  assert.equal(env.LD_PRELOAD, undefined);
});

test('invalid or oversized runtime namespaces cannot retain inherited socket overrides', () => {
  for (const [runtimeDir, uid] of [['relative', 1000], ['/run/\0bad', 1000],
    ['/' + 'x'.repeat(100), 1000], ['/run/user/1000', -1], ['/run/user/1000', 1.5]]) {
    const env = mediaRuntimeEnv({ env: { TMS_KMS_PREVIEW_SOCKET: '/bad', TMS_KMS_OVERLAY_SOCKET: '/bad' }, runtimeDir, uid });
    assert.equal(env.TMS_KMS_PREVIEW_SOCKET, undefined);
    assert.equal(env.TMS_KMS_OVERLAY_SOCKET, undefined);
  }
});
