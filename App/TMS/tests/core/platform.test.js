// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  SUPPORTED_PLATFORM,
  assertLinuxPlatform,
  assertWaylandSession,
  hasWaylandSession,
  isSupportedPlatform,
} from '../../src/core/platform.js';

test('only linux is supported', () => {
  assert.equal(SUPPORTED_PLATFORM, 'linux');
  assert.equal(isSupportedPlatform('linux'), true);
  assert.equal(isSupportedPlatform('darwin'), false);
  assert.doesNotThrow(() => assertLinuxPlatform('linux'));
  assert.throws(() => assertLinuxPlatform('win32'), (err) => {
    assert.equal(err.code, 'UNSUPPORTED_PLATFORM');
    assert.equal(err.status, 500);
    return true;
  });
});

test('a Wayland session is recognised', () => {
  assert.equal(hasWaylandSession({ WAYLAND_DISPLAY: 'wayland-0' }), true);
  assert.equal(hasWaylandSession({ WAYLAND_DISPLAY: 'wayland-0', XDG_SESSION_TYPE: 'x11' }), false);
  assert.equal(hasWaylandSession({ XDG_SESSION_TYPE: 'wayland' }), false);
  assert.equal(hasWaylandSession({ WAYLAND_DISPLAY: '   ' }), false);
  assert.equal(hasWaylandSession({}), false);
});

test('starting without Wayland is refused with a named error', () => {
  assert.doesNotThrow(() => assertWaylandSession({ WAYLAND_DISPLAY: 'wayland-1' }));
  assert.throws(() => assertWaylandSession({}), (err) => {
    assert.equal(err.code, 'WAYLAND_REQUIRED');
    assert.equal(err.status, 500);
    return true;
  });
  assert.throws(() => assertWaylandSession({ WAYLAND_DISPLAY: 'wayland-1', XDG_SESSION_TYPE: 'x11' }));
});
