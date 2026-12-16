'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');

process.env.TMC_TEST_NO_LISTEN = '1';
const TMC = path.resolve(__dirname, '../App/TMC');

test('TMC reports stderr when an app exits during startup', async () => {
  const { launchDesktopCommand } = await import(`${require('node:url').pathToFileURL(path.join(TMC, 'src/index.js')).href}?test=${Date.now()}`);
  await assert.rejects(
    launchDesktopCommand(process.execPath, ['-e', 'process.stderr.write("TMB startup fixture failed\\n"); process.exit(17)'], { env:process.env }),
    /exited with code 17: TMB startup fixture failed/
  );
});

test('TMC resolves the user Wayland session when the server env lacks it', async () => {
  const os = require('node:os');
  const fs = require('node:fs');
  const runtime = fs.mkdtempSync(path.join(os.tmpdir(), 'tmc-wayland-'));
  fs.writeFileSync(path.join(runtime, 'wayland-0'), '');
  const { desktopEnvironment } = await import(`${require('node:url').pathToFileURL(path.join(TMC, 'src/index.js')).href}?envtest=${Date.now()}`);
  const savedRuntime = process.env.XDG_RUNTIME_DIR;
  const savedDisplay = process.env.WAYLAND_DISPLAY;
  const savedBus = process.env.DBUS_SESSION_BUS_ADDRESS;
  process.env.XDG_RUNTIME_DIR = runtime;
  delete process.env.WAYLAND_DISPLAY;
  delete process.env.DBUS_SESSION_BUS_ADDRESS;
  const env = desktopEnvironment();
  assert.equal(env.WAYLAND_DISPLAY, 'wayland-0');
  assert.equal(env.XDG_RUNTIME_DIR, runtime);
  assert.equal(env.DBUS_SESSION_BUS_ADDRESS, `unix:path=${runtime}/bus`);
  assert.equal(env.XDG_SESSION_TYPE, 'wayland');
  if (savedRuntime === undefined) delete process.env.XDG_RUNTIME_DIR; else process.env.XDG_RUNTIME_DIR = savedRuntime;
  if (savedDisplay === undefined) delete process.env.WAYLAND_DISPLAY; else process.env.WAYLAND_DISPLAY = savedDisplay;
  if (savedBus === undefined) delete process.env.DBUS_SESSION_BUS_ADDRESS; else process.env.DBUS_SESSION_BUS_ADDRESS = savedBus;
});
