'use strict';
// P4 render gate: every app page must paint more than a flat background
// through td-web-view's headless dump path.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const test = require('node:test');

const ROOT = path.resolve(__dirname, '..');
const BIN = path.join(ROOT, 'App/TD/modules/td-web-view/build/td-web-view');
const LIBS = fs.readdirSync(path.join(ROOT, 'App/TD/modules'))
  .map((name) => path.join(ROOT, 'App/TD/modules', name, 'build'))
  .filter((dir) => fs.existsSync(dir))
  .join(':');

function pixels(file) {
  const data = fs.readFileSync(file);
  assert.equal(data.subarray(0, 2).toString(), 'P6');
  let offset = 2;
  const token = () => {
    while (/\s/.test(String.fromCharCode(data[offset]))) offset++;
    const start = offset;
    while (offset < data.length && !/\s/.test(String.fromCharCode(data[offset]))) offset++;
    return Number(data.subarray(start, offset).toString());
  };
  const width = token();
  const height = token();
  token(); // max value
  offset++; // single whitespace before the raster
  return { width, height, data, offset };
}

test('td-web-view paints the original app pages', () => {
  const pages = [
    ['TMC', 'App/TMC/web/index.html'],
    ['TMF', 'App/TMF/web/index.html'],
    ['TMT', 'App/TMT/web/index.html'],
  ];
  for (const [title, page] of pages) {
    const out = path.join('/tmp', `tmos-webview-${title}.ppm`);
    const result = spawnSync(BIN, ['--run', '--dump', out, '--title', title,
      path.join(ROOT, page)], {
      env: { ...process.env, LD_LIBRARY_PATH: LIBS },
      encoding: 'utf8',
    });
    assert.equal(result.status, 0, `${title}: ${result.stderr}`);
    const raster = pixels(out);
    const bg = raster.data.subarray(raster.offset, raster.offset + 3);
    let varied = 0;
    for (let i = raster.offset; i + 2 < raster.data.length; i += 3) {
      if (raster.data[i] !== bg[0] || raster.data[i + 1] !== bg[1] ||
          raster.data[i + 2] !== bg[2]) {
        varied++;
      }
    }
    assert.ok(varied > 100, `${title}: only ${varied} non-background pixels`);
    fs.rmSync(out, { force: true });
  }
});