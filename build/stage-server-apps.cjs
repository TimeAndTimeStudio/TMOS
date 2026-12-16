#!/usr/bin/env node
// Stage the server-profile applications for the offline media.
//
// The source trees are plain Node.js applications, so the build packs them
// directly instead of running an app build. Runtime state (repos, logs,
// caches) is excluded; the installer creates a fresh data directory under
// /var/lib/tmos for each application.
//
// Usage: stage-server-apps.cjs "SERVER_APP_ROOT" DEST_DIR
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const {execFileSync} = require('node:child_process');

const args = process.argv.slice(2);
if (args.length !== 2) throw new Error('usage: stage-server-apps.cjs SERVER_APP_ROOT DEST_DIR');
const [serverAppRoot, outputDir] = args.map(value => path.resolve(value));

const apps = ['TMSystem', 'TMGit'];
const excludes = [
  './data',
  './node_modules',
  './.git',
  './*.log',
  './.tmf-local-git',
];
const manifest = {};

fs.mkdirSync(outputDir, {recursive: true});
for (const app of apps) {
  const dir = path.join(serverAppRoot, app);
  const packageFile = path.join(dir, 'package.json');
  if (!fs.existsSync(packageFile))
    throw new Error(`server app is missing package.json: ${packageFile}`);
  const pkg = JSON.parse(fs.readFileSync(packageFile, 'utf8'));
  const version = pkg.version;
  if (typeof version !== 'string' || !/^[A-Za-z0-9][A-Za-z0-9._+-]*$/.test(version))
    throw new Error(`server app has an invalid version: ${app} ${version}`);

  const id = app.toLowerCase();
  const archiveName = `${id}-${version}.tar.gz`;
  const archivePath = path.join(outputDir, archiveName);
  const tarArgs = ['--sort=name', '--mtime=@0', '--owner=0', '--group=0', '--numeric-owner'];
  for (const pattern of excludes) tarArgs.push(`--exclude=${pattern}`);
  execFileSync('tar', [...tarArgs, '-czf', archivePath, '-C', dir, '.'], {stdio: 'inherit'});

  const sha256 = crypto.createHash('sha256').update(fs.readFileSync(archivePath)).digest('hex');
  fs.writeFileSync(`${archivePath}.sha256`, `${sha256}  ${archiveName}\n`);
  manifest[id] = {version, archive: archiveName, sha256};
  console.log(`Staged ${app} ${version} -> ${archiveName}`);
}

fs.writeFileSync(path.join(outputDir, 'server-apps.json'), JSON.stringify(manifest, null, 2) + '\n');
