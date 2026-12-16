'use strict';

// Guards the TMC window-raise path: Super+C is bound to run-tmc.sh, whose
// shared launch lock used to make a second launch a silent no-op. These checks
// cover the shell-side activation socket, the --activate entry point and the
// lifecycle return code that reaches them.

const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawn, spawnSync} = require('node:child_process');
const test = require('node:test');

const root = path.resolve(__dirname, '..');
const read = (...parts) => fs.readFileSync(path.join(root, ...parts), 'utf8');
const lifecycle = read('App', 'TMA', 'scripts', 'managed_app_lifecycle.sh');
const runTmc = read('App', 'TMC', 'run-tmc.sh');
const singleInstanceCc = read('App', 'TMA', 'tma', 'app', 'tma_single_instance.cc');
const singleInstanceH = read('App', 'TMA', 'tma', 'app', 'tma_single_instance.h');
const tmaMain = read('App', 'TMA', 'tma', 'app', 'tma_main.cc');
const browserParts = read('App', 'TMA', 'tma', 'browser', 'tma_browser_main_parts.cc');
const buildGn = read('App', 'TMA', 'tma', 'BUILD.gn');
const enableScript = read('App', 'TMA', 'scripts', 'enable_single_instance.cjs');

test('activation socket listens on the app runtime path and raises on request', () => {
  assert.match(singleInstanceCc, /XDG_RUNTIME_DIR/);
  assert.match(singleInstanceCc, /\.activate\.sock/);
  assert.match(singleInstanceCc, /SOCK_STREAM/);
  assert.match(singleInstanceCc, /bind\(/);
  assert.match(singleInstanceCc, /listen\(/);
  assert.match(singleInstanceCc, /chmod\(path\.c_str\(\), 0600\)/);
  assert.match(singleInstanceCc, /accept4\(/);
  assert.match(singleInstanceCc, /"raise\\n"/);
  assert.match(singleInstanceCc, /PostTask/);
  assert.match(singleInstanceCc, /AcquireSingleInstance/);
  assert.match(singleInstanceH, /class SingleInstanceServer/);
  assert.match(singleInstanceH, /static bool Activate/);
  assert.match(buildGn, /app\/tma_single_instance\.cc/);
});

test('--activate reaches the running shell and falls back to a normal start', () => {
  assert.match(tmaMain, /--activate/);
  assert.match(tmaMain, /ActivateExistingInstance/);
  assert.match(tmaMain, /start_without_activate/);
  assert.match(tmaMain, /filtered_argv/);
  assert.match(browserParts, /RaiseWindow/);
  assert.match(browserParts, /widget->IsMinimized\(\)/);
  assert.match(browserParts, /widget->Restore\(\)/);
  assert.match(browserParts, /widget->Show\(\)/);
  assert.match(browserParts, /widget->Activate\(\)/);
  assert.match(browserParts, /base::BindRepeating\(&TmaBrowserMainParts::RaiseWindow/);
});

test('managed lifecycle keeps lock-only default and returns 20 in activate mode', () => {
  assert.match(lifecycle, /--on-running=activate/);
  assert.match(lifecycle, /return 20/);
  assert.match(lifecycle, /exit 0/);
  assert.match(runTmc, /tmos_managed_begin "\$APP_ID" --on-running=activate/);
  assert.match(runTmc, /"\$APP" --activate/);
  // The activate branch must exit before starting a second server/shell.
  assert.ok(runTmc.indexOf('"$APP" --activate') < runTmc.indexOf('node --experimental-default-type=module'));
});

test('the per-app patch keeps activation support instead of rewriting it', () => {
  assert.doesNotMatch(enableScript, /write\('tma\/app\/tma_single_instance\.cc'/);
  assert.doesNotMatch(enableScript, /write\('tma\/app\/tma_single_instance\.h'/);
  assert.match(enableScript, /AcquireSingleInstance\(\)/);
});

function withHeldLock(t, appName, callback) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmc-lifecycle-'));
  t.after(() => fs.rmSync(dir, {recursive: true, force: true}));
  fs.writeFileSync(path.join(dir, 'app-process.cjs'), '');
  const lock = path.join(dir, `${appName}.launch.lock`);
  // Hold the launcher lock from another process so begin() sees a running app.
  const holder = spawn('flock', ['--exclusive', lock, 'sleep', '30'], {stdio: 'ignore'});
  return new Promise((resolve) => {
    const started = Date.now();
    const wait = () => {
      if (fs.existsSync(lock) || Date.now() - started > 3000) {
        resolve(callback({dir, holder}));
      } else {
        setTimeout(wait, 25);
      }
    };
    wait();
  });
}

function begin({dir, mode}) {
  const modeArg = mode ? ` '${mode}'` : '';
  const script = [
    'set -euo pipefail',
    'source "$LIFECYCLE"',
    `APP_ID=tmc`,
    `status=0`,
    `tmos_managed_begin tmc${modeArg} || status=$?`,
    'printf "%s" "$status"',
  ].join('\n');
  const result = spawnSync('bash', ['-c', script], {
    encoding: 'utf8',
    env: {...process.env, ROOT: dir, XDG_RUNTIME_DIR: dir, LIFECYCLE: path.join(root, 'App', 'TMA', 'scripts', 'managed_app_lifecycle.sh')},
  });
  return result;
}

test('a held lock is a successful no-op by default', async (t) => {
  await withHeldLock(t, 'TMC', (fixture) => {
    const result = begin(fixture);
    assert.equal(result.status, 0, result.stderr);
    assert.equal(result.stdout, '');
    fixture.holder.kill('SIGTERM');
  });
});

test('a held lock returns 20 from activate mode', async (t) => {
  await withHeldLock(t, 'TMC', (fixture) => {
    const result = begin({...fixture, mode: '--on-running=activate'});
    assert.equal(result.stdout, '20', result.stderr);
    fixture.holder.kill('SIGTERM');
  });
});
