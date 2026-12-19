'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const patch = path.resolve(__dirname, '../App/TMB/scripts/mailto_notice_tmb.cjs');
test('mailto is intercepted before external dispatch in both entrypoints; patch is idempotent', () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-mailto-'));
  try {
    const dir = path.join(root, 'chrome/browser/external_protocol');
    fs.mkdirSync(dir, { recursive: true });
    const file = path.join(dir, 'external_protocol_handler.cc');
    fs.writeFileSync(file, '#include "chrome/browser/external_protocol/external_protocol_handler.h"\n' +
      ['LaunchUrl', 'LaunchUrlWithoutSecurityCheck'].map(name =>
        `void ExternalProtocolHandler::${name}(...) {\n  // Escape the input scheme\n  ExternalDispatch();\n}\n`).join(''));
    fs.writeFileSync(path.join(dir, 'BUILD.gn'), '    "//chrome/browser/ui/browser_window",\n');
    const run = () => {
      const result = spawnSync(process.execPath, [patch, root], { encoding: 'utf8' });
      assert.equal(result.status, 0, result.stderr);
    };
    run();
    const once = fs.readFileSync(file, 'utf8');
    run();
    assert.equal(fs.readFileSync(file, 'utf8'), once);
    for (const section of once.split('void ExternalProtocolHandler::').slice(1)) {
      assert.match(section, /url\.SchemeIs\("mailto"\)/);
      assert.match(section, /ShowWarningMessageBoxAsync/);
      assert.match(section, /send the email yourself/);
      assert.ok(section.indexOf('return;') < section.indexOf('ExternalDispatch();'));
    }
    assert.equal((once.match(/g_accept_requests = false/g) || []).length, 2);
    assert.match(once, /tmb_contents = web_contents_getter\.Run\(\)/);
    assert.match(once, /tmb_contents = web_contents;/);
  } finally { fs.rmSync(root, { recursive: true, force: true }); }
});
