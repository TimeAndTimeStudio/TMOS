'use strict';

// KMS capture must ignore cursor and inactive planes while checking that the
// exported scanout plane did not change. Cursor movement used to abort a valid
// sample and TMS reported "plane selection failed".
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const broker = fs.readFileSync(
    path.join(ROOT, 'App/TMS/src/kms/tms-kms-broker.c'), 'utf8');

test('KMS snapshots only active, CRTC-compatible, non-cursor planes', () => {
  assert.match(broker, /bool compatible = \(plane->possible_crtcs & \(1u << d\.crtc_index\)\) != 0/);
  assert.match(broker, /bool active = plane->crtc_id == d\.crtc->crtc_id && plane->fb_id != 0/);
  assert.match(broker, /bool cursor = plane_type == DRM_PLANE_TYPE_CURSOR/);
  assert.match(broker, /if \(!compatible \|\| !active \|\| cursor\)\s*\n\s*continue/);
});

test('KMS frees only the snapshots it actually recorded', () => {
  assert.match(broker, /free_plane_snapshots\(before, snapshots_read\)/);
});

test('KMS snapshot consistency ignores volatile fence and blob properties', () => {
  assert.match(broker, /plane_property_is_stable\(property->name\)/);
  assert.match(broker, /"CRTC_ID",/);
  assert.match(broker, /"SRC_X", "SRC_Y", "SRC_W", "SRC_H"/);
  assert.doesNotMatch(broker, /"IN_FENCE_FD"/);
  assert.doesNotMatch(broker, /"FB_DAMAGE_CLIPS"/);
  // A compositor page flip changes FB_ID every frame; the exported DMA-BUF
  // still pins the sampled framebuffer.
  assert.doesNotMatch(broker, /before->crtc_id == after.crtc_id &&\s*\n\s*before->fb_id == after.fb_id/);
});

test('KMS export loop never exports cursor planes', () => {
  assert.match(broker,
      /if \(prop_type == DRM_PLANE_TYPE_CURSOR\) \{ drmModeFreePlane\(plane\); continue; \}/);
});