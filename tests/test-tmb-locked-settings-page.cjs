#!/usr/bin/env node
'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const template = fs.readFileSync(path.join(ROOT, 'App/TMB/assets/tmb/settings_pages.html'), 'utf8');
const routes = fs.readFileSync(path.join(ROOT, 'App/TMB/scripts/port_policy_tmb.sh'), 'utf8');
const prefs = fs.readFileSync(path.join(ROOT, 'App/TMB/scripts/minimal_tmb.sh'), 'utf8');
const security = fs.readFileSync(path.join(ROOT, 'App/TMB/scripts/local_security_tmb.sh'), 'utf8');

test('TMB settings exposes an internal read-only page for enforced values', () => {
  assert.match(template, /id="tmbLockedSettings"/);
  assert.match(template, /href="\/lockedSettings">Locked settings/);
  assert.match(template, /<table class="tmb-setting-table">/);
  assert.match(template, /<th scope="col">Setting<\/th><th scope="col">Enforced value<\/th>/);
  assert.match(template, /https:\/\/1\.1\.1\.1\/dns-query/);
  assert.match(template, /Encrypted DNS over HTTPS \(DoH\)/);
  assert.match(template, /Plaintext DNS fallback is disabled/);
  assert.match(template, /Network access/);
  assert.match(template, /HTTPS on port 443 only/);
  assert.match(template, /Direct connection/);
  assert.match(template, /Third-party cookies/);
  assert.match(template, /Safe Browsing lookups/);
  assert.match(template, /Password saving and autofill/);
  assert.match(template, /Do Not Track/);
  assert.match(routes, /TMB_LOCKED_SETTINGS: Route/);
  assert.match(routes, /'\/lockedSettings', 'tmbLockedSettings', 'Locked settings'/);
  assert.match(routes, /id="tmb-locked-settings-menu" href="\/lockedSettings"/);
});

test('custom TMB settings pages share the Settings surface and keep bottom spacing', () => {
  assert.match(template, /\.tmb-custom-page \{[^}]*margin: 20px auto 40px/);
  assert.match(template, /\.tmb-custom-page \{[^}]*padding: 24px 24px 32px/);
  assert.match(template, /background: var\(--cr-card-background-color, #202124\)/);
  assert.match(template, /max-height: calc\(100vh - 120px\)/);
  assert.match(template, /overflow-y: auto/);
  assert.match(template, /#tmbPages \{ background: var\(--cr-card-background-color/);
  assert.match(template, /#tmbPortExceptions \{ margin: 12px 0 8px; \}/);
});

test('displayed DNS, HTTPS and cookie values match the enforced source settings', () => {  assert.match(prefs, /dns_over_https\.mode", base::Value\("secure"\)/);
  assert.match(prefs, /dns_over_https\.templates", base::Value\("https:\/\/1\.1\.1\.1\/dns-query"\)/);
  assert.match(prefs, /fallback_doh_nameservers\.clear\(\)/);
  assert.match(prefs, /secure_dns_mode = net::SecureDnsMode::kSecure/);
  assert.match(security, /https_only_mode_enabled", base::Value\(false\)/);
  assert.match(security, /https_first_mode_incognito_enabled", base::Value\(false\)/);
  assert.match(security, /profile\.cookie_controls_mode", base::Value\(1\)/);
});
