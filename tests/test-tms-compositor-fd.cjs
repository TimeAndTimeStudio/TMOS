'use strict';

// Each plane's DMA-BUF slice is relative to that plane. first_fd must reset
// inside the sorted-plane loop; otherwise a cursor/overlay plane reads the
// wrong buffer and the preview can show a corner of the framebuffer.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const source = fs.readFileSync(
    path.join(__dirname, '../App/TMS/src/media/kms-gpu-compositor.c'), 'utf8');

test('the compositor resets first_fd for every sorted plane', () => {
  const loop = source.slice(
      source.indexOf('for (uint32_t sorted = 0; sorted < plane_count; sorted++)'),
      source.indexOf('const struct tms_kms_plane *p ='));
  assert.match(loop, /size_t first_fd = 0;/);
  assert.doesNotMatch(source, /size_t first_fd = 0;\n  for \(uint32_t sorted/);
});
