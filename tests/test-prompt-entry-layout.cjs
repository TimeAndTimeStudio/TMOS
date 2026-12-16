'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const css = fs.readFileSync(path.join(__dirname, '..', 'Extension/topbar-appgrid@local/stylesheet.css'), 'utf8');

test('Polkit password entry reserves stable geometry for every submission state', () => {
  const start = css.lastIndexOf('/* Keep the administrator password text area stationary');
  assert.notEqual(start, -1, 'final Polkit entry layout rule exists');
  const block = css.slice(start);
  for (const state of ['', ':hover', ':focus', ':active', ':insensitive']) {
    assert.ok(block.includes(`.prompt-dialog-password-entry${state}`), `missing ${state || 'normal'} state`);
  }
  for (const declaration of [
    'width: 20em;', 'min-width: 20em;', 'max-width: 20em;',
    'min-height: 24px;', 'padding: 12px 14px;',
    'border-width: 1px !important;', 'transition-duration: 0s !important;',
  ]) assert.ok(block.includes(declaration), `missing stable layout declaration: ${declaration}`);
  assert.match(block, /prompt-dialog-password-entry StIcon\s*\{[^}]*width: 16px;[^}]*height: 16px;/s);
});
