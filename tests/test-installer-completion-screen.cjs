'use strict';

// Pressing Enter on the completed installer screen must reboot straight away:
// clearing the alternate screen or restoring the terminal first repainted the
// terminal once and left a black frame until the firmware logo appeared.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const main = fs.readFileSync(path.join(ROOT, 'installer/src/main.c'), 'utf8');

test('a successful reboot keeps the completed frame on screen', () => {
  const start = main.indexOf('if (result == 0 && wait_for_input) {');
  const end = main.indexOf('if (result != 0) {');
  assert.ok(start >= 0 && end > start, 'reboot block is present');
  const block = main.slice(start, end);
  const reboot = block.indexOf('reboot(RB_AUTOBOOT)');
  const clear = block.indexOf('clear_install_screen()');
  assert.ok(reboot >= 0, 'the block calls reboot');
  assert.ok(clear > reboot,
      'the screen must not be cleared before the successful reboot');
  assert.match(block, /for \(;;\) pause\(\);/,
      'the process must stop drawing until the reset arrives');
  assert.match(block, /Reboot failed/);
});

test('the finished installer frame is drawn once before the reboot', () => {
  assert.match(main,
      /Installation complete[.] Remove USB, then press Enter to reboot/);
  assert.match(main, /if \(wait_for_input\) wait_for_install_enter\(\);/);
});