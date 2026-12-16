#!/usr/bin/env node
'use strict';
// Syntax-check only the current embedder bridge against an existing Chromium
// output directory. Ninja is used solely to read a compiler command; no target
// is built and no checkout/generated file is modified.
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const checkout = path.resolve(process.argv[2] || '/home/timeandtime/chromium/src');
const output = path.resolve(process.argv[3] || path.join(checkout, 'out/Default'));
const tma = path.resolve(__dirname, '../../../TMA');

function words(command) {
  const tokens = []; let word = '', quote = '', active = false;
  for (let i = 0; i < command.length; i++) {
    const c = command[i];
    if (c === '\\' && quote !== "'") {
      if (++i >= command.length) throw Error('Truncated compiler-command escape');
      word += command[i]; active = true;
    } else if (quote) {
      if (c === quote) quote = ''; else word += c;
      active = true;
    } else if (c === '"' || c === "'") { quote = c; active = true; }
    else if (/\s/.test(c)) { if (active) { tokens.push(word); word = ''; active = false; } }
    else {
      if (';&|<>`$'.includes(c)) throw Error('Unsupported shell expression in compiler command');
      word += c; active = true;
    }
  }
  if (quote) throw Error('Unterminated compiler-command quote');
  if (active) tokens.push(word);
  return tokens;
}

const ninja = spawnSync('ninja', ['-C', output, '-t', 'commands', 'obj/tma/tma_shell/tma_platform_delegate.o'],
  { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 });
if (ninja.error || ninja.status !== 0) throw Error(ninja.error?.message || ninja.stderr);
const command = ninja.stdout.trim().split('\n').findLast(line => line.includes(' -c ') && line.includes('tma_platform_delegate.cc'));
if (!command) throw Error('Existing TMA compiler command was not found; generate a TMA build separately first');
const [compiler, ...original] = words(command);
const args = [];
for (let i = 0; i < original.length; i++) {
  const arg = original[i];
  if (['-MF', '-MT', '-MQ', '-o', '-c'].includes(arg)) { i++; continue; }
  if (['-MMD', '-MD', '-MP'].includes(arg) || arg.startsWith('-fcrash-diagnostics-dir=') ||
      arg.startsWith('-DTMA_APP_ID=') || arg.startsWith('-DTMA_APP_NAME=')) continue;
  args.push(arg);
}
for (const name of ['tma_frame_sink_capture.cc', 'tma_kms_overlay_bridge.cc', 'tma_kms_preview.cc', 'tma_platform_delegate.cc', 'tma_view.cc', '../app/tma_main.cc']) {
  const source = path.join(tma, 'tma/browser', name);
  if (!fs.existsSync(source)) throw Error('Missing current bridge source: ' + source);
  const result = spawnSync(compiler, ['-I' + tma, ...args, '-DTMA_ENABLE_KMS_PREVIEW',
    '-DTMA_APP_ID="TMS"', '-DTMA_APP_NAME="tms"', '-fcrash-diagnostics-dir=/tmp', '-fsyntax-only', source],
    { cwd: output, encoding: 'utf8', maxBuffer: 8 * 1024 * 1024 });
  if (result.stdout) process.stdout.write(result.stdout);
  if (result.stderr) process.stderr.write(result.stderr);
  if (result.error || result.status !== 0) {
    console.error('Bridge syntax check failed:', name, result.error?.message || '');
    process.exit(1);
  }
  console.log('Syntax passed:', name);
}
console.log('TMS embedder bridge syntax checks passed; no Chromium target was built.');
