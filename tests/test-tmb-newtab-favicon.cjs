'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const patcher = path.join(ROOT, 'App/TMA/scripts/tmb_newtab_favicon.cjs');

test('TMB routes regular and third-party New tab host to the shared favicon resource idempotently', () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-ntp-icon-'));
  const relative = 'chrome/browser/ui/webui/chrome_web_ui_controller_factory.cc';
  const file = path.join(temp, relative);
  fs.mkdirSync(path.dirname(file), { recursive:true });
  fs.writeFileSync(file, `  if (page_url.host() == chrome::kChromeUINewTabPageHost ||\n      page_url.host() == chrome::kChromeUINewTabHost) {\n    return NewTabPageUI::GetFaviconResourceBytes(scale_factor);\n  }\n`);
  try {
    for (let i = 0; i < 2; i += 1) {
      const result = spawnSync(process.execPath, [patcher, temp], { encoding:'utf8' });
      assert.equal(result.status, 0, result.stderr);
    }
    const result = fs.readFileSync(file, 'utf8');
    assert.match(result, /kChromeUINewTabPageHost[\s\S]*kChromeUINewTabHost[\s\S]*kChromeUINewTabPageThirdPartyHost/);
    assert.equal((result.match(/kChromeUINewTabPageThirdPartyHost/g) || []).length, 1);
  } finally {
    fs.rmSync(temp, { recursive:true, force:true });
  }
});
