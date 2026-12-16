'use strict';

// Backends are resident systemd --user services. Closing a window must not
// stop its server; TMC remains the explicit stop control.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const UNIT_DIR = path.join(ROOT, 'runtime/config/desktop/etc/systemd/user');
const APPS = ['tmc', 'tmf', 'tmg', 'tml', 'tms', 'tmt', 'tmv'];
const PORTS = {
  tmc: 8650, tmf: 8651, tmg: 8652, tml: 8653,
  tms: 8654, tmt: 8655, tmv: 8656,
};

test('every TMA app has a resident user service', () => {
  for (const app of APPS) {
    const file = path.join(UNIT_DIR, `tmos-${app}-server.service`);
    assert.ok(fs.existsSync(file), `${app} unit exists`);
    const unit = fs.readFileSync(file, 'utf8');
    assert.match(unit, /^\[Service\]$/m);
    assert.match(unit, /^Type=exec$/m);
    assert.match(unit, /^Restart=on-failure$/m);
    assert.match(unit, /^WantedBy=default\.target$/m);
    assert.match(unit, /^ConditionUser=!gdm$/m);
    assert.match(unit, /^ConditionUser=!gdm-greeter$/m);
    assert.match(unit, new RegExp(`Environment=.*${PORTS[app]}`));
    assert.match(unit, /^ExecStart=\/usr\/bin\/node /m);
    assert.match(unit, new RegExp(`^ExecStopPost=/usr/libexec/tmos-app-server-stopped ${app}$`, 'm'));
  }
});

test('TMS gets a Wayland display without racing the session', () => {
  const unit = fs.readFileSync(
      path.join(UNIT_DIR, 'tmos-tms-server.service'), 'utf8');
  assert.match(unit, /^Environment=WAYLAND_DISPLAY=wayland-0$/m);
});

test('services are enabled for every user session', () => {
  for (const app of APPS) {
    const link = path.join(UNIT_DIR, 'default.target.wants',
        `tmos-${app}-server.service`);
    assert.ok(fs.existsSync(link), `${app} is wanted by default.target`);
    assert.equal(fs.readlinkSync(link), `../tmos-${app}-server.service`);
  }
});

test('launchers prefer systemd and hand the process to the app', () => {
  for (const app of APPS) {
    const file = path.join(ROOT, 'App', app.toUpperCase(), `run-${app}.sh`);
    assert.ok(fs.existsSync(file), `${app} launcher exists`);
    const script = fs.readFileSync(file, 'utf8');
    assert.match(script, new RegExp(`tmos_ensure_systemd_server ${app} `));
    assert.match(script, /exec "\$APP"/);
  }
});

test('window cleanup never stops the backend', () => {
  const lifecycle = fs.readFileSync(
      path.join(ROOT, 'App/TMA/scripts/managed_app_lifecycle.sh'), 'utf8');
  const cleanup = lifecycle.slice(lifecycle.indexOf('tmos_managed_cleanup()'));
  assert.doesNotMatch(cleanup, /app-process[.]cjs/);
  assert.match(cleanup, /The backend is owned by systemd/);
});

test('resident backends do not make a second launch a no-op', () => {
  const helper = fs.readFileSync(
      path.join(ROOT, 'App/TMC/src/app-process.cjs'), 'utf8');
  assert.match(helper, /kind && kind !== 'server'/);
  assert.match(helper, /Resident backends are expected to be alive/);
});

test('TMC launches a window even when only the resident server is running', () => {
  const tmc = fs.readFileSync(path.join(ROOT, 'App/TMC/src/index.js'), 'utf8');
  assert.match(tmc, /if \(current[?]\.uiRunning \|\| current[?]\.launcherRunning\)/);
  assert.doesNotMatch(tmc, /if \(current[?]\.running\) \{\s*launchingManagedApps/);
});

test('TMC Close only closes the window', () => {
  const app = fs.readFileSync(path.join(ROOT, 'App/TMC/web/js/app.js'), 'utf8');
  const helper = fs.readFileSync(path.join(ROOT, 'App/TMC/src/app-process.cjs'), 'utf8');
  const index = fs.readFileSync(path.join(ROOT, 'App/TMC/src/index.js'), 'utf8');
  assert.match(app, /if \(state !== 'running' \|\| serviceCheckError\) return;/);
  assert.match(app, /api\('\/api\/services\/close'/);
  assert.match(app, /service[?]\.uiRunning \|\| service[?]\.launcherRunning/);
  assert.match(helper, /filter\(\(item\) => item[.]kind !== 'server'\)/);
  assert.match(index, /url[.]pathname === '\/api\/services\/close'/);
  assert.match(index, /await executeStopPlan\(plan, 5000\)/);
});

test('TMC main page treats a resident server as ready to open', () => {
  const app = fs.readFileSync(path.join(ROOT, 'App/TMC/web/js/app.js'), 'utf8');
  assert.match(app, /return 'server';/);
  assert.match(app, /!\['stopped', 'server'\][.]includes\(state\)/);
  assert.match(app, /server:'Server ready'/);
});

test('TMC stop uses systemctl before closing the window', () => {
  const tmc = fs.readFileSync(path.join(ROOT, 'App/TMC/src/index.js'), 'utf8');
  assert.match(tmc, /spawnSync\('systemctl', \['--user', 'stop', unit\]/);
  assert.match(tmc, /SYSTEMD_UNITS\[plan[.]appId\]/);
});

test('stopping a backend closes its window', () => {
  const helper = path.join(ROOT, 'runtime/config/desktop/usr/libexec/tmos-app-server-stopped');
  assert.ok(fs.existsSync(helper), 'stop helper exists');
  assert.ok((fs.statSync(helper).mode & 0o111) !== 0, 'stop helper is executable');
  const script = fs.readFileSync(helper, 'utf8');
  assert.ok(script.includes('pattern="^${root}/${app}( |$)"'));
  assert.match(script, /pkill -TERM -f "\$pattern"/);
  assert.match(script, /pkill -KILL -f "\$pattern"/);
});