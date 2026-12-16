'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawnSync} = require('node:child_process');

const patch = path.resolve(__dirname, '../App/TMA/scripts/patch-tmb-source.cjs');
const chromium = process.env.TMOS_TMB_CHROMIUM_SRC || '/home/timeandtime/chromium-tmb/src';
const patchInputs = [
  'chrome/browser/ui/chrome_pages.cc',
  'chrome/browser/ui/views/download/bubble/download_bubble_primary_view.cc',
];
const chromiumAvailable = patchInputs.every(file => fs.existsSync(path.join(chromium, file)));

test('Downloads menu opens tmb://downloads and incognito bubble omits shared-device notice', {skip: !chromiumAvailable && 'Chromium source checkout is not included in this build guest'}, () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-downloads-'));
  const files = patchInputs;
  try {
    for (const file of files) {
      const target = path.join(root, file);
      fs.mkdirSync(path.dirname(target), {recursive: true});
      fs.copyFileSync(path.join(chromium, file), target);
    }
    const run = () => spawnSync(process.execPath, [patch, 'downloads', root], {encoding: 'utf8'});
    let result = run();
    assert.equal(result.status, 0, result.stderr);
    const once = files.map(file => fs.readFileSync(path.join(root, file), 'utf8'));
    result = run();
    assert.equal(result.status, 0, result.stderr);
    assert.deepEqual(files.map(file => fs.readFileSync(path.join(root, file), 'utf8')), once);
    assert.match(once[0], /GURL\("tmb:\/\/downloads\/"\)/);
    assert.doesNotMatch(once[0], /GURL\(kChromeUIDownloadsURL\)/);
    assert.match(once[1], /TMB removes the shared-device downloads notice/);
    assert.doesNotMatch(once[1], /IsOtrInfoRowEnabled/);
  } finally {
    fs.rmSync(root, {recursive: true, force: true});
  }
});
