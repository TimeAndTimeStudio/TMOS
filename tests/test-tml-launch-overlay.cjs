'use strict';

// TML shows a launch box while an instance starts. It must appear on every
// launch, including warm starts that finish in a few milliseconds, and stay on
// screen for at least one second.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const app = fs.readFileSync(
    path.join(__dirname, '..', 'App/TML/web/js/app.js'), 'utf8');
const start = app.indexOf('async function launchWithProgress');
const launch = app.slice(start, app.indexOf('\nasync function loadInstances', start));

test('the TML launch box appears on every launch and stays for one second', () => {
  assert.ok(start > 0 && launch.length > 0);
  assert.match(launch, /LAUNCH_OVERLAY_MIN_VISIBLE_MS = 1000;/);
  assert.match(launch, /overlay[.]hidden = false;\s*\n\s*shownAt = Date[.]now\(\);/);
  assert.match(launch, /const remaining = LAUNCH_OVERLAY_MIN_VISIBLE_MS - \(Date[.]now\(\) - shownAt\);/);
  assert.match(launch, /if \(remaining > 0\) \{/);
  assert.match(launch, /await new Promise\(resolve => setTimeout\(resolve, remaining\)\);/);
  // No delayed reveal: a warm launch used to finish before the 250 ms timer,
  // so the box was never shown on later launches.
  assert.doesNotMatch(launch, /showTimer/);
  assert.doesNotMatch(launch, /, 250\);/);
});

test('the resolving step is never shown in the launch box', () => {
  assert.doesNotMatch(app, /resolve: 'Resolving version/);
  assert.match(app, /if \(data\.stage === 'resolve'\) return;/);
  assert.match(app, /paintLaunchOverlay\(\{ launching: true, stage: 'idle', percent: 0 \}\);/);
});
