'use strict';

// TMB track clicks jump to the clicked position on both axes instead of
// starting the stock page-scroll repeater. The omnibox keeps its search icon
// while the user is typing.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('TMB scrollbar track click jumps on both axes', () => {
  const script = read('App/TMB/scripts/controls_scrollbars_tmb.sh');
  const marker = 'TMB track clicks jump to the clicked position.';
  const start = script.indexOf(marker);
  assert.notEqual(start, -1, 'the jump patch is present');
  const block = script.slice(start, start + 700);
  assert.match(block, /GetOrientation\(\) == Orientation::kHorizontal/);
  assert.match(block, /GetMirroredXInView\(event[.]x\(\)\)/);
  assert.match(block, /ScrollToThumbPosition\(position, true\)/);
  assert.doesNotMatch(block, /repeater_/);
  // The marker appears once in the grep guard and once in the emitted snippet.
  assert.equal((script.match(/TMB track clicks jump to the clicked position\./g) || []).length, 2);
});

test('TMB keeps the search icon visible while editing', () => {
  const script = read('App/TMB/scripts/orange_tmb.sh');
  assert.match(script, /TMB keeps the search icon visible while editing/);
  assert.doesNotMatch(script, /user_input_in_progress\(\)\) \{\n    location_icon_view_->SetVisible\(false\)/);
  const width = script.slice(script.indexOf('int LocationBarView::GetMinimumLeadingWidth'));
  assert.doesNotMatch(width.slice(0, 600), /user_input_in_progress/);
});