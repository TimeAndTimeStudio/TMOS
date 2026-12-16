'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const TEMP = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-cleanup-test-'));
test.after(() => fs.rmSync(TEMP, { recursive: true, force: true }));

function put(file, contents = 'fixture\n') {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, contents);
}

test('cleanup dry-run preserves files, refuses active builds, and moves outputs outside source', async () => {
  const source = path.join(TEMP, 'TMOS');
  const data = path.join(TEMP, 'TMOS-data');
  fs.mkdirSync(path.join(source, 'build'), { recursive: true });
  fs.mkdirSync(path.join(source, 'installer'), { recursive: true });
  fs.mkdirSync(data, { recursive: true });
  fs.copyFileSync(path.join(ROOT, 'build/cleanup-generated-data.sh'), path.join(source, 'build/cleanup-generated-data.sh'));
  put(path.join(source, 'build.sh'));
  put(path.join(source, 'App/TMA/tma/source.c'));
  put(path.join(source, 'App/TMA/session-ses_eea6.md'));
  put(path.join(source, 'App/TMC/tma/.git/HEAD'), 'ref: refs/heads/main\n');
  put(path.join(source, 'App/TMC/tma/scripts/tma_ui.sh'));
  put(path.join(source, 'App/TMC/dist/app.tar.gz'));
  put(path.join(source, 'App/TML/dist/tml-1.0.0.tar.gz'));
  put(path.join(source, 'App/TMB/dist/tmb-1.0.0.tar.gz'));
  put(path.join(source, 'App/TMS/tools/scrcpy/scrcpy'));
  put(path.join(source, 'App/TMF/update.log'));
  put(path.join(source, 'build.log'));
  put(path.join(source, 'docs/url-inventory.json'));
  put(path.join(source, 'docs/url-inventory.html'));
  put(path.join(source, 'out/usb/old.img'));
  put(path.join(source, 'out/logs/old-run/build.log'));
  put(path.join(source, 'out/read-only/installroot/file'));
  put(path.join(source, 'out/vm-backups/vm/home/user/data'));
  put(path.join(source, 'out/test-reports/report.json'));
  put(path.join(source, 'out/tmt-scrollback-regression/before.jpg'));
  put(path.join(source, 'out/qemu-runtime/usr/share/edk2/ovmf/OVMF_CODE.fd'));
  put(path.join(source, 'out/rpm-tools/usr/bin/rpmbuild'));
  put(path.join(source, 'out/tools/rpm-fixture.rpm'));
  put(path.join(source, 'out/references/appindicator/extension.js'));
  put(path.join(source, 'App/TMA/build/browser/chrome'));
  put(path.join(source, 'build/__pycache__/fixture.pyc'));
  fs.chmodSync(path.join(source, 'out/read-only/installroot'), 0o555);

  const script = path.join(source, 'build/cleanup-generated-data.sh');
  const env = { ...process.env, TMOS_DATA_ROOT: data };
  const dry = spawnSync('bash', [script, '--dry-run'], { encoding: 'utf8', env });
  assert.equal(dry.status, 0, dry.stderr);
  assert.match(dry.stdout, /MOVE .*App\/TMC\/dist -> .*output\/apps\/TMC/);
  assert.match(dry.stdout, /MOVE .*App\/TMB\/dist -> .*output\/apps\/TMB\/browser/);
  assert.match(dry.stdout, /REMOVE .*\/out\n/);
  assert.ok(fs.existsSync(path.join(source, 'out/usb/old.img')));
  assert.ok(fs.existsSync(path.join(source, 'App/TMC/tma/.git/HEAD')));

  const activeBuild = spawn('bash', ['-c', 'read -r -t 10 _ || true', path.join(source, 'build.sh')], {
    cwd: source,
    stdio: ['pipe', 'ignore', 'ignore'],
  });
  await new Promise(resolve => setTimeout(resolve, 100));
  const blocked = spawnSync('bash', [script, '--apply'], { encoding: 'utf8', env });
  const activeBuildExited = new Promise(resolve => activeBuild.once('exit', resolve));
  activeBuild.kill('SIGTERM');
  await activeBuildExited;
  assert.notEqual(blocked.status, 0);
  assert.match(blocked.stderr, /active build process detected/);
  assert.ok(fs.existsSync(path.join(source, 'out/usb/old.img')));

  const applied = spawnSync('bash', [script, '--apply'], { encoding: 'utf8', env });
  assert.equal(applied.status, 0, applied.stderr);
  assert.ok(!fs.existsSync(path.join(source, 'out')));
  assert.ok(!fs.existsSync(path.join(source, 'App/TMC/dist')));
  assert.ok(!fs.existsSync(path.join(source, 'App/TML/dist')));
  assert.ok(!fs.existsSync(path.join(source, 'App/TMB/dist')));
  assert.ok(!fs.existsSync(path.join(source, 'App/TMC/tma')));
  assert.ok(!fs.existsSync(path.join(source, 'build/__pycache__')));
  assert.ok(fs.existsSync(path.join(source, 'App/TMA/tma/source.c')));
  assert.ok(fs.existsSync(path.join(data, 'work/apps/TMS/scrcpy/scrcpy')));
  assert.equal(fs.readFileSync(path.join(data, 'work/apps/TMS/scrcpy/scrcpy'), 'utf8'), 'fixture\n');
  assert.ok(fs.existsSync(path.join(data, 'work/TMOS/qemu-runtime/usr/share/edk2/ovmf/OVMF_CODE.fd')));
  assert.ok(fs.existsSync(path.join(data, 'tools/rpm-tools/usr/bin/rpmbuild')));
  assert.ok(fs.existsSync(path.join(data, 'tools/build-tools/rpm-fixture.rpm')));
  assert.ok(fs.existsSync(path.join(data, 'cache/references/appindicator/extension.js')));
  assert.ok(fs.existsSync(path.join(data, 'output/apps/TMC/app.tar.gz')));
  assert.ok(fs.existsSync(path.join(data, 'output/apps/TML/tml-1.0.0.tar.gz')));
  assert.ok(fs.existsSync(path.join(data, 'output/apps/TMB/browser/tmb-1.0.0.tar.gz')));
  assert.ok(fs.existsSync(path.join(data, 'log/TMOS/legacy-runs-' +
    fs.readdirSync(path.join(data, 'log/TMOS')).find((name) => name.startsWith('legacy-runs-')).slice('legacy-runs-'.length) + '/old-run/build.log')));
  assert.ok(fs.existsSync(path.join(data, 'log/TMF/legacy-' +
    fs.readdirSync(path.join(data, 'log/TMF')).find((name) => name.startsWith('legacy-')).slice('legacy-'.length) + '/update.log')));
  const archive = path.join(data, 'legacy/apps/TMC', fs.readdirSync(path.join(data, 'legacy/apps/TMC'))[0]);
  assert.ok(fs.existsSync(path.join(archive, '.git/HEAD')));
  assert.ok(fs.existsSync(path.join(data, 'legacy/vm-backups-' +
    fs.readdirSync(path.join(data, 'legacy')).find((name) => name.startsWith('vm-backups-')).slice('vm-backups-'.length) + '/vm/home/user/data')));
});
