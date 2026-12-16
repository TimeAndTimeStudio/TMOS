'use strict';

// TD app backends are systemd system services that serve the bundle UI on
// loopback. The GNOME-era user units are gone; assert the TD contract instead.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const MODULES = path.join(ROOT, 'App/TD/modules');
const APPS = ['tmc', 'tmf', 'tmg', 'tml', 'tms', 'tmt', 'tmv'];

function unitPath(app) {
  const dir = path.join(MODULES, `td-${app}`, 'systemd');
  if (!fs.existsSync(dir)) {
    return null;
  }
  const files = fs.readdirSync(dir).filter((f) => f.endsWith('.service'));
  return files.length > 0 ? path.join(dir, files[0]) : null;
}

test('every TD app module ships a server unit', () => {
  for (const app of APPS) {
    const file = unitPath(app);
    assert.ok(file, `${app}: unit file exists`);
    const unit = fs.readFileSync(file, 'utf8');
    assert.match(unit, /^\[Service\]$/m, `${app}: [Service]`);
    assert.match(unit, /^Type=simple$/m, `${app}: Type=simple`);
    assert.match(unit, /^ExecStart=\/opt\/tmos\/bin\/td-\w+ --serve/m,
      `${app}: ExecStart runs the C server`);
    assert.match(unit, /^Restart=on-failure$/m, `${app}: restarts`);
  }
});

test('servers bind distinct loopback ports', () => {
  const ports = new Set();
  for (const app of APPS) {
    const file = unitPath(app);
    if (file === null) {
      continue;
    }
    const unit = fs.readFileSync(file, 'utf8');
    const m = /--serve[^\n]*\s(\d{4})\s*$/m.exec(unit);
    assert.ok(m, `${app}: port on the ExecStart line`);
    ports.add(m[1]);
  }
  assert.equal(ports.size, APPS.length, 'ports are unique');
});

test('the image enables the TD server units', () => {
  const script = fs.readFileSync(
    path.join(ROOT, 'App/TD/tools/td-full-rootfs.sh'), 'utf8');
  for (const app of APPS) {
    assert.match(script, new RegExp(`tmos-${app}-server\\.service`),
      `${app}: enabled by the image`);
  }
});