'use strict';

// TMS keeps its own window out of the composed capture. Without the mask a
// live preview of the screen contains itself, so the stream shows TMS inside
// TMS. TMA publishes the window rectangle; the media engine applies it only
// when the display it was measured on is the display being captured; the GPU
// compositor draws it after every captured plane.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(ROOT, file), 'utf8');

const view = read('App/TMA/tma/browser/tma_view.cc');
const media = read('App/TMS/src/media/tms-kms-media.c');
const compositor = read('App/TMS/src/media/kms-gpu-compositor.c');
const header = read('App/TMS/src/media/kms-gpu-compositor.h');

test('TMA publishes the window rectangle in captured-display pixels', () => {
  assert.match(view, /tms-capture-mask/);
  assert.match(view, /g_capture_mask_owner/);
  assert.match(view, /GetBoundsInScreen\(\)/);
  assert.match(view, /display_w|display_width/);
});

test('only the window that owns the visible preview aperture writes the mask', () => {
  assert.match(view, /if \(g_capture_mask_owner != this\) return;/);
  assert.match(view, /ReleaseCaptureMaskOwnership/);
});

test('the media engine applies the mask to the composited capture', () => {
  assert.match(media, /read_capture_mask/);
  assert.match(media, /tms_kms_gpu_compositor_set_capture_mask/);
  // A rectangle measured on another display must not black out the capture.
  assert.match(media, /display_w != frame_width/);
  assert.match(media, /display_h != frame_height/);
});

test('the GPU compositor draws the mask after the captured planes', () => {
  assert.match(compositor, /void tms_kms_gpu_compositor_set_capture_mask/);
  assert.match(compositor, /The capture mask hides this app's own window/);
  const planes = compositor.indexOf('for (uint32_t sorted = 0; sorted < plane_count; sorted++)');
  const mask = compositor.indexOf("The capture mask hides this app's own window");
  assert.ok(planes >= 0 && mask > planes, 'mask draw must follow the plane loop');
  assert.match(header, /TMS_KMS_GPU_COMPOSITOR_ABI_VERSION 4u/);
});