#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');

const appRoot = path.resolve(__dirname, '..');
const repoRoot = path.resolve(appRoot, '../..');
const output = path.resolve(process.argv[2] || '');
if (output === path.parse(output).root || output === appRoot || output === repoRoot) {
  throw new Error('Refusing to stage TMC runtime into an unsafe output path');
}
const manifest = JSON.parse(fs.readFileSync(path.join(appRoot, 'runtime-files.json'), 'utf8'));
const stage = path.join(output, `.runtime-stage-${process.pid}`);
fs.rmSync(stage, { recursive:true, force:true });
fs.mkdirSync(stage, { recursive:true });

try {
  for (const [destination, source] of Object.entries(manifest)) {
    if (path.isAbsolute(destination) || destination.split(/[\\/]/).includes('..'))
      throw new Error(`Unsafe runtime destination: ${destination}`);
    const sourcePath = path.resolve(appRoot, source);
    if (!sourcePath.startsWith(`${repoRoot}${path.sep}`) || !fs.statSync(sourcePath, { throwIfNoEntry:false })?.isFile())
      throw new Error(`Required TMC runtime source is missing: ${sourcePath}`);
    const stagedPath = path.join(stage, destination);
    fs.mkdirSync(path.dirname(stagedPath), { recursive:true });
    fs.copyFileSync(sourcePath, stagedPath);
  }

  const runtimeImports = [
    ['src/index.js', /from\s+['"]\.\/([\w.-]+)['"]/g],
    ['src/services.js', /from\s+['"]\.\/([\w.-]+)['"]/g],
  ];
  for (const [file, expression] of runtimeImports) {
    const contents = fs.readFileSync(path.join(stage, file), 'utf8');
    for (const match of contents.matchAll(expression)) {
      const dependency = path.resolve(stage, 'src', match[1]);
      if (!dependency.startsWith(`${path.resolve(stage, 'src')}${path.sep}`) ||
          !fs.statSync(dependency, { throwIfNoEntry:false })?.isFile())
        throw new Error(`${file} imports missing runtime helper ./${match[1]}`);
    }
  }

  fs.mkdirSync(output, { recursive:true });
  for (const destination of Object.keys(manifest)) {
    const stagedPath = path.join(stage, destination);
    const finalPath = path.join(output, destination);
    fs.mkdirSync(path.dirname(finalPath), { recursive:true });
    fs.renameSync(stagedPath, finalPath);
  }
} finally {
  fs.rmSync(stage, { recursive:true, force:true });
}
