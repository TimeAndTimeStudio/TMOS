'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const { main: audit } = require(path.join(ROOT, 'build/audit-chromium-shells.cjs'));

test('packaged TMB shell is hashed, verified and rejects a changed binary', () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-shell-audit-'));
  try {
    const apps = path.join(temp, 'apps');
    const bundle = path.join(apps, 'TMB/browser');
    const archive = path.join(bundle, 'tmb-1.0.0.tar.gz');
    fs.mkdirSync(bundle, { recursive: true });
    fs.writeFileSync(archive, 'fixture archive');
    let shell = Buffer.concat([Buffer.from('7f454c46', 'hex'), Buffer.alloc(1024, 7)]);
    const manifest = path.join(temp, 'manifest.json');
    fs.writeFileSync(manifest, JSON.stringify({ status: 'selected', fedora: '45' }));
    const tarReader = (_command, args) => {
      if (args[0] === '-tzf') return 'tmb-1.0.0/tmb-bin\n';
      if (args[0] === '-xOzf') return shell;
      throw new Error(`unexpected tar args: ${args.join(' ')}`);
    };
    audit(['snapshot', manifest, apps], tarReader);
    const recorded = JSON.parse(fs.readFileSync(manifest, 'utf8')).chromiumShells.TMB;
    assert.equal(recorded.bundle, 'TMB/browser/tmb-1.0.0.tar.gz');
    assert.match(recorded.sha256, /^[0-9a-f]{64}$/);
    audit(['verify', manifest, apps], tarReader);

    shell = Buffer.concat([Buffer.from('7f454c46', 'hex'), Buffer.alloc(1024, 8)]);
    assert.throws(() => audit(['verify', manifest, apps], tarReader), /hash changed/);
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
});
