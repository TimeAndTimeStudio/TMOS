#!/usr/bin/env node
'use strict';

// TMB must treat a schemeless address-bar entry as HTTPS from the start:
// the omnibox navigation upgrade is enabled and the URL fixer itself defaults
// bare hosts to https:// (so the typed match is https before any fallback).
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const patcher = fs.readFileSync(
  path.join(ROOT, 'App/TMB/scripts/patch-tmb-source.cjs'), 'utf8');
const script = fs.readFileSync(
  path.join(ROOT, 'App/TMB/scripts/https_typed_navigation_tmb.sh'), 'utf8');

test('TMB enables typed navigation upgrade to HTTPS', () => {
  assert.match(patcher, /kDefaultTypedNavigationsToHttps/);
  assert.match(patcher, /base::FEATURE_ENABLED_BY_DEFAULT/);
  assert.match(patcher, /TMB defaults typed schemeless URLs to HTTPS[.]/);
});

test('TMB formats every schemeless typed URL as https://', () => {
  assert.match(patcher, /components\/url_formatter\/url_fixer[.]cc/);
  assert.match(patcher, /scheme = url::kHttpsScheme;/);
  assert.match(patcher, /TMB defaults schemeless address-bar input to HTTPS[.]/);
  assert.doesNotMatch(patcher, /scheme = url::kHttpScheme;\n\s*}\n\s*}/);
});

test('the HTTPS patch is wired into the TMB build', () => {
  assert.match(script, /patch-tmb-source[.]cjs" https "\$src"/);
});
