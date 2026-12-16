'use strict';

// TML supports Fabric only. The launch resolver must not fall back to a
// vanilla profile, and the launch progress API must not start at the internal
// "resolve" stage that the UI no longer shows.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const instanceDir = path.join(__dirname, '..', 'App/TML/src/instance');
const launch = fs.readFileSync(path.join(instanceDir, 'launch.js'), 'utf8');
const manager = fs.readFileSync(path.join(instanceDir, 'manager.js'), 'utf8');

test('the launch resolver requires Fabric and has no vanilla fallback', () => {
  assert.doesNotMatch(launch, /source: 'vanilla'/);
  assert.doesNotMatch(launch, /id: meta\.minecraftVersion,/);
  assert.match(launch, /requires a Fabric loader version/);
  assert.match(launch, /code: 'INVALID_INSTANCE_META'/);
  assert.match(launch, /source: 'fabric'/);
});

test('launch progress never starts at the resolve stage', () => {
  assert.doesNotMatch(manager, /stage: 'resolve'/);
  assert.match(manager, /stage: 'idle'/);
});
