'use strict';

const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const { execFileSync } = require('node:child_process');

function fail(message) { throw new Error(`Chromium shell audit: ${message}`); }

function findShell(appsRoot, run = execFileSync) {
  const candidates = [];
  const visit = (dir) => {
    if (!fs.existsSync(dir)) return;
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      const full = path.join(dir, entry.name);
      if (entry.isDirectory()) visit(full);
      else if (entry.isFile() && entry.name.endsWith('.tar.gz')) {
        // TMB bundles may contain enough Chromium resources to exceed Node's
        // small default spawnSync buffer while listing archive members.
        const members = run('tar', ['-tzf', full], {
          encoding: 'utf8',
          maxBuffer: 64 * 1024 * 1024,
        }).split('\n');
        for (const member of members) if (path.posix.basename(member) === 'tmb-bin') candidates.push({ archive: full, member });
      }
    }
  };
  visit(appsRoot);
  if (candidates.length !== 1) fail(`expected exactly one packaged TMB Chromium shell, found ${candidates.length}.`);
  return candidates[0];
}

function hashShell(appsRoot, expectedMember, run = execFileSync) {
  const shell = findShell(appsRoot, run);
  if (expectedMember && shell.member !== expectedMember) fail(`archive member changed from ${expectedMember} to ${shell.member}.`);
  // The packaged Chromium executable is currently just over 512 MiB.
  // Keep enough headroom for current builds while avoiding Node's 1 MiB
  // default buffer limit; the command runs only for the single audited ELF.
  const data = run('tar', ['-xOzf', shell.archive, shell.member], {
    maxBuffer: 1024 * 1024 * 1024,
  });
  if (!data.length || data.subarray(0, 4).toString('hex') !== '7f454c46') fail('tmb-bin is missing or is not an ELF executable.');
  return { archive: shell.archive, member: shell.member, sha256: crypto.createHash('sha256').update(data).digest('hex') };
}

function atomicJson(file, value) {
  const temp = `${file}.tmp-${process.pid}`;
  fs.writeFileSync(temp, `${JSON.stringify(value, null, 2)}\n`, { mode: 0o600 });
  fs.renameSync(temp, file);
}

function main(argv, run = execFileSync) {
  const [mode, manifestPath, appsRoot] = argv;
  if (!['snapshot', 'verify'].includes(mode) || !manifestPath || !appsRoot) fail('usage: audit-chromium-shells.cjs snapshot|verify MANIFEST APPS_ROOT');
  const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
  const root = path.resolve(appsRoot);
  if (mode === 'snapshot') {
    const shell = findShell(root, run);
    const hash = hashShell(root, shell.member, run);
    manifest.chromiumShells = { TMB: { bundle: path.relative(root, shell.archive), member: hash.member, sha256: hash.sha256 } };
    atomicJson(manifestPath, manifest);
  } else {
    const expected = manifest.chromiumShells?.TMB;
    if (!expected || !/^[0-9a-f]{64}$/.test(expected.sha256) || typeof expected.member !== 'string' || typeof expected.bundle !== 'string') fail('manifest does not contain a valid TMB shell identity.');
    const resolved = path.resolve(root, expected.bundle);
    if (resolved !== root && !resolved.startsWith(`${root}${path.sep}`)) fail('manifest bundle path escapes the app bundle root.');
    const actual = hashShell(root, expected.member, run);
    if (actual.archive !== resolved) fail('TMB Chromium shell bundle path changed from the recorded manifest.');
    if (actual.sha256 !== expected.sha256) fail(`TMB Chromium shell hash changed: expected ${expected.sha256}, found ${actual.sha256}.`);
  }
}

if (require.main === module) {
  try { main(process.argv.slice(2)); }
  catch (error) { console.error(error.message); process.exitCode = 1; }
}

module.exports = { main };
