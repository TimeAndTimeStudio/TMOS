#!/usr/bin/env node
// Copy installation-ready archives into the ISO without unpacking or repacking.
const fs = require('node:fs');
const path = require('node:path');
const args = process.argv.slice(2);
if (args.length !== 2) throw new Error('usage: stage-tmos-apps.cjs APP_ROOT DEST_DIR');
const [appRoot, output] = args.map(value => path.resolve(value));
const versionsFile = path.resolve(__dirname, '../config/app-versions.json');
const sourceRoot = path.resolve(__dirname, '..');
const dataRoot = path.resolve(process.env.TMOS_DATA_ROOT || path.join(sourceRoot, '..', 'TMOS-data'));
const versions = JSON.parse(fs.readFileSync(versionsFile, 'utf8'));
const apps = ['tmb', 'tmc', 'tmf', 'tmg', 'tml', 'tms', 'tmt', 'tmv'];
// Validate the complete input set before copying the first archive.
const bundles = apps.map(app => {
  const version = versions[app];
  if (typeof version !== 'string' || !/^[A-Za-z0-9][A-Za-z0-9._+-]*$/.test(version))
    throw new Error(`Missing or invalid ${app} version in ${versionsFile}`);
  const dist = app === 'tmb'
    ? path.join(dataRoot, 'output', 'apps', 'TMB', 'browser')
    : path.join(dataRoot, 'output', 'apps', app.toUpperCase());
  const filename = `${app}-${version}.tar.gz`;
  const source = path.join(dist, filename);
  const stat = fs.statSync(source, {throwIfNoEntry: false});
  if (!stat?.isFile() || stat.size === 0) throw new Error(`Configured app archive is missing or empty: ${source}`);
  if (app === 'tmt') {
    const {execFileSync} = require('node:child_process');
    const validator = path.join(sourceRoot, 'App', 'TMT', 'validate-web-bundle.cjs');
    execFileSync(process.execPath, [validator, '--archive', source], {stdio:'inherit'});
  }
  return {app, version, filename, source};
});
fs.mkdirSync(output, {recursive: true});
for (const {app, version, filename, source} of bundles) {
  // Reflink when supported; otherwise Node falls back to a regular file copy.
  fs.copyFileSync(source, path.join(output, filename), fs.constants.COPYFILE_FICLONE);
  console.log(`Staged ${app.toUpperCase()} ${version} from ${source}`);
}
const manifest = ['TMOS GNOME applications', '', ...bundles.map(({app, version, filename}) => `${app.toUpperCase()} ${version} ${filename}`)];
fs.writeFileSync(path.join(output, 'app-versions.json'), JSON.stringify(versions, null, 2) + '\n');
fs.writeFileSync(path.join(output, 'installed-apps.txt'), manifest.join('\n') + '\n');
