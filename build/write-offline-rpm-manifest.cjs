#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');

const [rpmDirectory, outputPath, fedora, hostFedora, steamArchive] = process.argv.slice(2);
if (![rpmDirectory, outputPath, fedora, hostFedora].every(Boolean))
  throw new Error('usage: write-offline-rpm-manifest.cjs RPM-DIR OUTPUT FEDORA HOST-FEDORA STEAM-ARCHIVE');
const rpms = fs.readdirSync(rpmDirectory).filter(name => name.endsWith('.rpm')).sort();
if (!rpms.length)
  throw new Error(`No Fedora RPMs found in ${rpmDirectory}`);
const packages = rpms.map(name => {
  const file = path.join(rpmDirectory, name);
  const nevra = execFileSync('rpm', ['-qp', '--qf', '%{NEVRA}', file], {encoding: 'utf8'}).trim();
  const arch = execFileSync('rpm', ['-qp', '--qf', '%{ARCH}', file], {encoding: 'utf8'}).trim();
  const sha256 = crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex');
  return {filename: name, nevra, arch, sha256, fedoraSignatureRequired: true};
});
const steamSha256 = steamArchive && fs.existsSync(steamArchive)
  ? crypto.createHash('sha256').update(fs.readFileSync(steamArchive)).digest('hex')
  : null;
const manifest = {
  schema: 1,
  targetFedora: Number(fedora),
  buildHostFedora: Number(hostFedora),
  architecture: 'x86_64',
  repository: 'Fedora Everything and Updates snapshot resolved at image build time',
  packages,
  steamLauncher: steamSha256
    ? {filename: 'steam-launcher.tar.gz', sha256: steamSha256}
    : null,
};
const temporary = `${outputPath}.tmp-${process.pid}`;
fs.writeFileSync(temporary, `${JSON.stringify(manifest, null, 2)}\n`, {mode: 0o644});
fs.renameSync(temporary, outputPath);
