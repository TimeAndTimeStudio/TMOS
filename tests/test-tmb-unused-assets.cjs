#!/usr/bin/env node
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const assets = path.join(ROOT, 'App/TMA/assets/tmb');

test('unused TMB settings documents and generated icon sizes are absent', () => {
  for (const file of ['settings.html', 'settings.ts']) {
    assert.equal(fs.existsSync(path.join(assets, file)), false, `${file} should not ship`);
  }

  for (const size of [16, 20, 32, 48, 64, 128, 256]) {
    for (const suffix of ['', '-mono']) {
      assert.equal(
        fs.existsSync(path.join(assets, `icons/tmb-${size}${suffix}.svg`)),
        false,
        `unused icon size tmb-${size}${suffix}.svg should not ship`,
      );
    }
  }
});

test('remaining TMB source icons are referenced by packaging or icon generation', () => {
  const scriptsDir = path.join(ROOT, 'App/TMA/scripts');
  const scripts = fs.readdirSync(scriptsDir)
    .filter(name => /\.(?:sh|cjs)$/.test(name))
    .map(name => fs.readFileSync(path.join(scriptsDir, name), 'utf8'))
    .join('\n');

  for (const file of ['tmb-24.svg', 'tmb-24-mono.svg', 'tmb-product.icon']) {
    assert.ok(scripts.includes(file), `${file} must remain referenced by a build script`);
  }
  assert.match(scripts, /tmb-mark\.svg/);
  assert.match(scripts, /tmb-favicon\.svg/);
  assert.doesNotMatch(scripts, /assets\/tmb\/settings\.html|assets\/tmb\/settings\.ts/);
});
