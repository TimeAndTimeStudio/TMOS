#!/usr/bin/env node
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');

test('TML toast host keeps equal side and bottom margins', () => {
  const css = fs.readFileSync(path.join(ROOT, 'App/TML/web/css/style.css'), 'utf8');
  const block = css.match(/\.toast-host \{[^}]*\}/);
  assert.ok(block, 'toast-host rule is missing');
  assert.match(block[0], /right: 24px;/);
  assert.match(block[0], /bottom: 24px;/);
});
