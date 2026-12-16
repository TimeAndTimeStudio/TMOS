'use strict';

// TMB is Wayland-only, so the Shell restores its monitor, workspace and normal
// bounds from a small JSON file instead of relying on client-side placement.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const controller = fs.readFileSync(
    path.join(ROOT, 'Extension/topbar-appgrid@local/tmb-window-state.js'), 'utf8');
const extension = fs.readFileSync(
    path.join(ROOT, 'Extension/topbar-appgrid@local/extension.js'), 'utf8');

test('the plugin tracks TMB normal windows and saves state atomically', () => {
  assert.match(controller, /const APP_CLASS = 'TMB'/);
  assert.match(controller, /get_wm_class\?\.\(\)/);
  assert.match(controller, /Meta[.]WindowType[.]NORMAL/);
  assert.match(controller, /window-created/);
  assert.match(controller, /'tmos', 'tmb-window[.]json'/);
  assert.match(controller, /FileCreateFlags[.]REPLACE_DESTINATION/);
  assert.match(controller, /FileCreateFlags[.]PRIVATE/);
});

test('restore uses monitor, workspace, frame and maximized state', () => {
  assert.match(controller, /monitorId\(monitorIndex\)/);
  assert.match(controller, /change_workspace\(workspace\)/);
  assert.match(controller, /move_to_monitor\(target[.]index\)/);
  assert.match(controller, /move_resize_frame\(false,/);
  assert.match(controller, /maximize\(Meta[.]MaximizeFlags[.]BOTH\)/);
  assert.match(controller, /getWorkAreaForMonitor/);
  assert.match(controller, /clampRect/);
});

test('state is not overwritten while restoring or while maximized', () => {
  assert.match(controller, /entry[.]restoring && !force/);
  assert.match(controller, /if \(!maximized && !window[.]fullscreen && validRect\(rect\)\)/);
  assert.match(controller, /entry[.]lastNormal/);
});

test('the extension owns the controller lifecycle', () => {
  assert.match(extension, /import \{TmbWindowStateController\} from '\.\/tmb-window-state[.]js'/);
  assert.match(extension, /this[.]_tmbWindowState = new TmbWindowStateController\(\)/);
  assert.match(extension, /this[.]_tmbWindowState[?][.]disable\(\)/);
});