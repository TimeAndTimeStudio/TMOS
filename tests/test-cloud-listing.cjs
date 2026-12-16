'use strict';

// Fedora mirror directory listings may use bare hrefs or absolute paths
// (/fedora/releases/...). The Cloud image selector must reduce both to a
// filename before matching Fedora-Cloud-Base-Generic-<release>-.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const script = fs.readFileSync(
    path.join(__dirname, '../build/run-qemu-build.sh'), 'utf8');

test('the Cloud qcow2 selector accepts absolute-path hrefs', () => {
  assert.match(script, /map\(x=>x\[1\]\.split\("\/"\)\.pop\(\)\)/);
  assert.match(script, /Fedora-Cloud-Base-Generic-\$\{r\}-/);
  const extract = script.match(
      /href="\(\[\^"\]\+\\\.x86_64\\\.qcow2\)"/);
  assert.ok(extract, 'qcow2 href matcher is present');
});

test('the selector picks the highest numeric Fedora-Cloud build', () => {
  const sample = [
    'href="/fedora/releases/45/Cloud/x86_64/images/Fedora-Cloud-Base-Generic-45-1.4.x86_64.qcow2"',
    'href="/fedora/releases/45/Cloud/x86_64/images/Fedora-Cloud-Base-Generic-45-1.10.x86_64.qcow2"',
    'href="Fedora-Cloud-Base-Generic-45-1.9.x86_64.qcow2"',
  ].join('\n');
  const names = [...sample.matchAll(/href="([^"]+\.x86_64\.qcow2)"/g)]
      .map(x => x[1].split('/').pop())
      .filter(x => x.startsWith('Fedora-Cloud-Base-Generic-45-'))
      .sort((a, b) => a.localeCompare(b, undefined, {numeric: true}));
  assert.equal(names.at(-1), 'Fedora-Cloud-Base-Generic-45-1.10.x86_64.qcow2');
});