#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const zlib = require('node:zlib');

const required = ['index.html', 'css/style.css', 'js/app.js', 'js/term.js',
  'js/glyphs.js', 'js/mouse.js', 'js/keyboard.js'];
function fail(message) { throw new Error(`Invalid TMT web bundle: ${message}`); }

function validateImports(files) {
  for (const [name, source] of files) {
    for (const match of source.matchAll(/(?:from\s*|import\s*)['"](\.\/[^'"]+\.js)['"]/g)) {
      const dependency = path.posix.normalize(path.posix.join(path.posix.dirname(name), match[1]));
      if (!files.has(dependency)) fail(`${name} imports missing ${dependency}`);
    }
  }
}

function validateDirectory(root) {
  for (const name of required) if (!fs.existsSync(path.join(root, name))) fail(`${name} is missing`);
  const files = new Map();
  for (const name of fs.readdirSync(path.join(root, 'js'))) {
    if (name.endsWith('.js')) files.set(`js/${name}`, fs.readFileSync(path.join(root, 'js', name), 'utf8'));
  }
  validateImports(files);
  console.log(`TMT web bundle OK (${files.size} JavaScript modules)`);
}

async function readTarGzip(file) {
  const names = new Set();
  const scripts = [];
  let pending = Buffer.alloc(0);
  let entry = null;
  let skip = 0;
  const gunzip = fs.createReadStream(file).pipe(zlib.createGunzip());
  for await (const chunk of gunzip) {
    pending = pending.length ? Buffer.concat([pending, chunk]) : chunk;
    while (true) {
      if (skip) {
        const count = Math.min(skip, pending.length);
        if (!count) break;
        pending = pending.subarray(count);
        skip -= count;
        continue;
      }
      if (entry) {
        const count = Math.min(entry.remaining, pending.length);
        if (!count) break;
        if (entry.parts) entry.parts.push(pending.subarray(0, count));
        pending = pending.subarray(count);
        entry.remaining -= count;
        if (!entry.remaining) {
          if (entry.parts) scripts.push([entry.name, Buffer.concat(entry.parts).toString('utf8')]);
          skip = (512 - (entry.size % 512)) % 512;
          entry = null;
        }
        continue;
      }
      if (pending.length < 512) break;
      const header = pending.subarray(0, 512);
      pending = pending.subarray(512);
      if (header.every(byte => byte === 0)) break;
      const rawName = header.toString('utf8', 0, 100).replace(/\0.*$/, '');
      const prefix = header.toString('utf8', 345, 500).replace(/\0.*$/, '');
      const name = prefix ? `${prefix}/${rawName}` : rawName;
      const sizeText = header.toString('ascii', 124, 136).replace(/\0.*$/, '').trim();
      const size = Number.parseInt(sizeText || '0', 8);
      if (!Number.isSafeInteger(size) || size < 0) fail(`invalid tar entry size for ${name}`);
      names.add(name.replace(/\/$/, ''));
      entry = {name, size, remaining:size,
        parts:name.includes('/web/js/') && name.endsWith('.js') ? [] : null};
      if (size === 0) {
        entry = null;
        skip = 0;
      }
    }
  }
  const indexPath = [...names].find(name => name.endsWith('/web/index.html'));
  if (!indexPath) fail('web/index.html is missing from archive');
  const rootPrefix = indexPath.slice(0, -'web/index.html'.length);
  for (const name of required) {
    if (!names.has(`${rootPrefix}web/${name}`)) fail(`web/${name} is missing from archive`);
  }
  const files = new Map();
  for (const [name, source] of scripts) {
    if (name.startsWith(`${rootPrefix}web/js/`))
      files.set(name.slice(`${rootPrefix}web/`.length), source);
  }
  validateImports(files);
  console.log(`TMT archive OK (${files.size} JavaScript modules)`);
}

(async () => {
  try {
    const args = process.argv.slice(2);
    if (args[0] === '--archive' && args[1]) await readTarGzip(args[1]);
    else if (args.length === 1) validateDirectory(args[0]);
    else fail('usage: validate-web-bundle.cjs WEB_DIR | --archive BUNDLE.tar.gz');
  } catch (error) {
    console.error(error.message);
    process.exitCode = 1;
  }
})();
