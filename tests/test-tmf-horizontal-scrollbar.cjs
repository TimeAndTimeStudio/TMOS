'use strict';

// TMF's wide tables use a custom horizontal rail: native horizontal
// scrollbars page on track clicks and cannot be intercepted from the page.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const read = (file) => fs.readFileSync(path.join(ROOT, file), 'utf8');

test('TMF horizontal rail jumps on track click and supports dragging', () => {
  const js = read('App/TMF/web/js/hscroll.js');
  assert.match(js, /export function initHorizontalScrollbar/);
  assert.match(js, /jumpTo\(event[.]clientX\)/);
  assert.match(js, /scroller[.]scrollLeft = target/);
  assert.match(js, /rail[.]setPointerCapture\(event[.]pointerId\)/);
});

test('TMF hides the native horizontal scrollbar only for wide tables', () => {
  const css = read('App/TMF/web/css/style.css');
  assert.match(css, /[.]table-wrap::-webkit-scrollbar:horizontal/);
  assert.match(css, /[.]partition-table-wrap::-webkit-scrollbar:horizontal/);
  assert.match(css, /[.]tm-hscroll-thumb/);
});

test('TMF file list and disk manager both mount the rail', () => {
  assert.match(read('App/TMF/web/index.html'), /id="fileHScroll"/);
  assert.match(read('App/TMF/web/index.html'), /id="fileHScrollThumb"/);
  assert.match(read('App/TMF/web/index.html'), /app[.]js[?]v=28/);
  assert.match(read('App/TMF/web/disks.html'), /id="partitionHScroll"/);
  assert.match(read('App/TMF/web/disks.html'), /id="partitionHScrollThumb"/);
  assert.match(read('App/TMF/web/js/app.js'), /initHorizontalScrollbar/);
  assert.match(read('App/TMF/web/js/disks.js'), /initHorizontalScrollbar/);
});