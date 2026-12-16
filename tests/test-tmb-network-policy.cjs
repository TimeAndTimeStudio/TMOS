#!/usr/bin/env node
'use strict';

// TMB network policy: only https on port 443 is allowed by default; every other
// origin (http, ws, wss, other ports, loopback included) needs an explicit
// scheme+host+port entry. DevTools is removed from every user-reachable path.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const read = file => fs.readFileSync(path.join(ROOT, file), 'utf8');
const policy = read('App/TMA/scripts/port_policy_tmb.sh');
const template = read('App/TMA/assets/tmb/settings_pages.html');
const security = read('App/TMA/scripts/local_security_tmb.sh');
const devtools = read('App/TMA/scripts/tmb-remove-devtools.cjs');

test('TMB allows only https on port 443 by default', () => {
  assert.match(policy, /url[.]SchemeIs\("https"\) && url[.]EffectiveIntPort\(\) == 443/);
  assert.match(policy, /TMB allows only HTTPS on port 443/);
  assert.match(policy, /net::ERR_UNSAFE_PORT/);
  assert.doesNotMatch(policy, /EffectiveIntPort\(\) == 443 \|\| IsAllowedException/);
  assert.doesNotMatch(policy, /IsLocalhost|127[.]0[.]0[.]1.*return true/);
});

test('allowlist entries require an exact scheme, host and port', () => {
  assert.match(policy, /allowed[.]scheme\(\) == url[.]scheme\(\)/);
  assert.match(policy, /allowed[.]host\(\) == url[.]host\(\)/);
  assert.match(policy, /allowed[.]EffectiveIntPort\(\) == url[.]EffectiveIntPort\(\)/);
  assert.doesNotMatch(policy, /allowed_secure == secure/);
});

test('the Add handler accepts https/http/wss/ws and rejects IPv6, paths and https:443', () => {
  assert.match(policy, /url[.]SchemeIs\("ws"\) \|\| url[.]SchemeIs\("wss"\)/);
  assert.match(policy, /url[.]host\(\)[.]find\(':'\) != std::string::npos/);
  assert.match(policy, /url[.]path\(\) != "\/"/);
  assert.match(policy, /url[.]SchemeIs\("https"\) && url[.]EffectiveIntPort\(\) == 443/);
});

test('the Settings form is a compact scheme + host + port row', () => {
  assert.match(template, /<select id="tmbPortScheme"/);
  for (const scheme of ['https', 'http', 'wss', 'ws']) {
    assert.match(template, new RegExp(`<option value="${scheme}">${scheme}</option>`));
  }
  assert.match(template, /<input id="tmbPortHost"/);
  assert.match(template, /<input id="tmbPortNumber"/);
  assert.match(template, /#tmbPortForm \{ display: flex;/);
  assert.doesNotMatch(template, /id="tmbPortUrl"/);
  assert.doesNotMatch(template, /https:\/\/device[.]local/);
});

test('TMB disables the browser HTTPS-Only/HTTPS-First gates', () => {
  assert.match(security, /https_only_mode_enabled", base::Value\(false\)/);
  assert.match(security, /https_first_mode_incognito_enabled", base::Value\(false\)/);
  assert.match(security, /https_first_balanced_mode_enabled", base::Value\(false\)/);
  assert.doesNotMatch(
    security,
    /https_only_mode_enabled", base::Value\(true\), WriteablePrefStore/);
  assert.doesNotMatch(
    security,
    /https_first_mode_incognito_enabled", base::Value\(true\), WriteablePrefStore/);
});

test('DevTools removal covers accelerators, commands and the context menu', () => {
  assert.match(devtools, /accelerators->insert\(accelerators->begin\(\),\\n/);
  assert.match(devtools, /\[\[maybe_unused\]\] const AcceleratorMapping kDevToolsAcceleratorMap/);
  assert.match(devtools, /case IDC_DEV_TOOLS_TOGGLE:\\n/);
  assert.match(devtools, /IDC_CONTENT_CONTEXT_INSPECTELEMENT/);
  assert.match(devtools, /TMB removes developer tools commands/);
  assert.match(devtools, /TMB removes the Inspect Element context-menu item/);
});

test('the DevTools removal runs from setup and incremental builds', () => {
  assert.match(read('App/TMA/scripts/finalize_minimal_tmb.sh'),
    /remove_devtools_tmb[.]sh" "\$src"/);
  assert.match(read('App/TMA/scripts/build_tmb.sh'),
    /remove_devtools_tmb[.]sh" "\$CHROMIUM_SRC"/);
  assert.ok(fs.existsSync(path.join(ROOT, 'App/TMA/scripts/remove_devtools_tmb.sh')));
});
