'use strict';

// Closing the version picker right after starting a download must not make the
// INSTALL button clickable again; the pending state is tracked per instance.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const app = fs.readFileSync(
  path.join(__dirname, '..', 'App/TML/web/js/app.js'),
  'utf8'
);

test('installs are tracked per instance, kind, and project', () => {
  assert.match(app, /const pendingInstalls = new Map\(\)/);
  assert.match(app, /const installedProjects = new Set\(\)/);
  assert.match(app, /return `\$\{instanceId\}:\$\{kind\}:\$\{projectId\}`/);
});

test('the INSTALL click is guarded against duplicate downloads', () => {
  assert.match(app, /if \(installPending\(hit\.projectId, kind\)\) return;/);
  assert.match(app, /const pending=installPending\(hit\.projectId,kind\)/);
  assert.match(app, /pending\?'INSTALLING…':'INSTALL'/);
});

test('choosing a version marks the download pending until it settles', () => {
  assert.match(app, /setInstallPending\(projectId, state\.kind, true\)/);
  assert.match(app, /\} finally \{\s*setInstallPending\(projectId, state\.kind, false\);/);
  assert.match(app, /markProjectInstalled\(projectId, state\.kind\)/);
  assert.match(app, /installButton/);
});

test('closing the version modal mid-download keeps INSTALL disabled', () => {
  assert.match(
    app,
    /if \(state\.installButton && state\.hit\?\.projectId && installPending\(state\.hit\.projectId, state\.kind\)\)/
  );
  assert.match(app, /state\.button\.textContent = 'INSTALLING…'/);
  assert.match(app, /state\.button\.textContent = installed \? 'INSTALLED' : state\.buttonDefault/);
});

test('installed projects stay INSTALLED after the results refresh', () => {
  assert.match(app, /installedProjects\.add\(installKey\(instance\.id, kind, projectId\)\)/);
  assert.match(app, /installedProjects\.has\(installKey\(instance\.id, kind, projectId\)\)/);
});
