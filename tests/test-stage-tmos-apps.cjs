'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const SCRIPT = path.join(ROOT, 'build/stage-tmos-apps.cjs');
const APPS = ['tmb', 'tmc', 'tmf', 'tmg', 'tml', 'tms', 'tmt', 'tmv'];

// stage-tmos-apps.cjs validates the TMT archive with App/TMT/validate-web-bundle.cjs,
// so the fixture needs a real tar.gz containing the expected web structure rather
// than the plain placeholder used by the other apps. The archive mirrors pack.sh,
// which tars a top-level "<name>/" directory holding web/index.html and friends.
function writeTmtWebBundle(filename) {
  const name = 'tmt-1.0.0';
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-app-stage-web-'));
  try {
    const web = path.join(root, name, 'web');
    fs.mkdirSync(path.join(web, 'css'), { recursive: true });
    fs.mkdirSync(path.join(web, 'js'), { recursive: true });
    fs.writeFileSync(path.join(web, 'index.html'), '<!doctype html>\n');
    fs.writeFileSync(path.join(web, 'css', 'style.css'), 'body {}\n');
    for (const file of ['app.js', 'term.js', 'glyphs.js', 'mouse.js', 'keyboard.js']) {
      fs.writeFileSync(path.join(web, 'js', file), 'use strict;\n');
    }
    const result = spawnSync('tar', ['-czf', filename, '-C', root, name], { encoding: 'utf8' });
    if (result.status !== 0) throw new Error(`failed to build TMT bundle fixture: ${result.stderr}`);
  } finally {
    fs.rmSync(root, { recursive: true, force: true });
  }
}

function fixture() {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-app-stage-test-'));
  const data = path.join(temp, 'data');
  const versions = JSON.parse(fs.readFileSync(path.join(ROOT, 'config/app-versions.json'), 'utf8'));
  for (const app of APPS) {
    const directory = app === 'tmb'
      ? path.join(data, 'output/apps/TMB/browser')
      : path.join(data, 'output/apps', app.toUpperCase());
    fs.mkdirSync(directory, { recursive: true });
    const filename = path.join(directory, `${app}-${versions[app]}.tar.gz`);
    if (app === 'tmt') writeTmtWebBundle(filename);
    else fs.writeFileSync(filename, `fixture ${app}\n`);
  }
  return {temp, data, versions};
}

test('stage-tmos-apps stages the locked app set, including TMB custom path, before emitting metadata', () => {
  const {temp, data, versions} = fixture();
  try {
    const output = path.join(temp, 'staged');
    const result = spawnSync(process.execPath, [SCRIPT, path.join(temp, 'app-root'), output], {
      encoding: 'utf8',
      env: {...process.env, TMOS_DATA_ROOT: data},
    });
    assert.equal(result.status, 0, result.stderr);
    for (const app of APPS) assert.ok(fs.statSync(path.join(output, `${app}-${versions[app]}.tar.gz`)).size > 0);
    assert.deepEqual(JSON.parse(fs.readFileSync(path.join(output, 'app-versions.json'), 'utf8')), versions);
    assert.match(fs.readFileSync(path.join(output, 'installed-apps.txt'), 'utf8'), /TMT 1\.0\.0 tmt-1\.0\.0\.tar\.gz/);
  } finally {
    fs.rmSync(temp, {recursive: true, force: true});
  }
});

test('stage-tmos-apps refuses a missing package before copying any archive', () => {
  const {temp, data} = fixture();
  try {
    const output = path.join(temp, 'staged');
    fs.rmSync(path.join(data, 'output/apps/TMF/tmf-1.0.0.tar.gz'));
    const result = spawnSync(process.execPath, [SCRIPT, path.join(temp, 'app-root'), output], {
      encoding: 'utf8',
      env: {...process.env, TMOS_DATA_ROOT: data},
    });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /tmf-1\.0\.0\.tar\.gz/);
    assert.ok(!fs.existsSync(output) || fs.readdirSync(output).length === 0);
  } finally {
    fs.rmSync(temp, {recursive: true, force: true});
  }
});
