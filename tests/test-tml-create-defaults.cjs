'use strict';

// The Create page must not bake in a Minecraft or loader version. Both fields
// stay blank until the catalog arrives, then show the newest version. A fast
// reply is held for one second, and CREATE stays disabled while loading.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const app = fs.readFileSync(
  path.join(__dirname, '..', 'App/TML/web/js/app.js'), 'utf8');
const html = fs.readFileSync(
  path.join(__dirname, '..', 'App/TML/web/index.html'), 'utf8');

const createStart = html.indexOf('id="view-create"');
const createEnd = html.indexOf('id="view-settings"', createStart);
const createBlock = html.slice(createStart, createEnd);

test('the create page has no baked-in version defaults', () => {
  assert.ok(createStart > 0 && createBlock.length > 0);
  assert.doesNotMatch(createBlock, /1\.20\.1/);
  assert.doesNotMatch(createBlock, /0\.15\.7/);
  assert.match(createBlock, /id="createMc"[^>]*value=""/);
  assert.match(createBlock, /id="createFabric"[^>]*value=""/);
  assert.match(createBlock, /id="createSubmitBtn"/);
  // Both lists accept a typed value when the catalog cannot be loaded.
  assert.match(createBlock, /id="createMcDropdown"[\s\S]*?dropdown-filter/);
  assert.match(createBlock, /id="createFabricDropdown"[\s\S]*?dropdown-filter/);
});

test('the create catalog keeps a one second blank/loading state', () => {
  assert.match(app, /CATALOG_MIN_LOADING_MS = 1000;/);
  assert.match(app, /Promise\.allSettled/);
  assert.match(app, /blankUntilLoaded: true/);
  assert.match(app, /\.sort\(compareVersionsDesc\)/);
  assert.match(app, /setCreateSubmitEnabled\(false\)/);
  assert.match(app, /setCreateSubmitEnabled\(true\)/);
});
