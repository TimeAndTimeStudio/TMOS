'use strict';

// The multi-file upload confirmation (and every other tab-modal dialog) used to
// sit on the bottom edge of the toolbar. TMB places it inside the page instead.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const read = file => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('tab-modal dialogs are positioned inside the page', () => {
  const script = read('App/TMA/scripts/tab_modal_position_tmb.sh');
  assert.match(script, /TMB keeps tab-modal dialogs inside the page/);
  assert.match(script, /ConvertRectToWidget/);
  assert.match(script, /const int centered =/);
  assert.match(script, /std::clamp\(centered, page_top/);
  assert.match(script, /#include <algorithm>/);
});

test('the tab-modal position patch runs from setup and incremental builds', () => {
  assert.match(read('App/TMA/scripts/finalize_minimal_tmb.sh'),
    /tab_modal_position_tmb[.]sh" "\$src"/);
  assert.match(read('App/TMA/scripts/build_tmb.sh'),
    /tab_modal_position_tmb[.]sh" "\$CHROMIUM_SRC"/);
  assert.ok(fs.existsSync(path.join(ROOT, 'App/TMA/scripts/tab_modal_position_tmb.sh')));
});
