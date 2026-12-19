'use strict';

// The native TMA preview must hold its last frame while capture is merely
// late, and the TMS web status poll must not zero/recreate the preview canvas
// on a transient hasFrame/previewConnected=false.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const tma = fs.readFileSync(
    path.join(ROOT, 'App/TMB/tma/browser/tma_kms_preview.cc'), 'utf8');
const web = fs.readFileSync(path.join(ROOT, 'App/TMS/web/js/app.js'), 'utf8');

test('the native preview holds the last frame instead of clearing on stale', () => {
  assert.match(tma, /Hold the last presented frame/);
  assert.doesNotMatch(tma, /if \(reset \|\| stale\)/);
  assert.match(tma, /if \(reset\) \{/);
});

test('the preview status poll does not rebuild the canvas on every poll', () => {
  assert.match(web, /const running = \['ready', 'streaming'\]/);
  assert.match(web, /if \(el[.]preview[.]width !== width\)/);
  assert.match(web, /if \(el[.]preview[.]height !== height\)/);
});
