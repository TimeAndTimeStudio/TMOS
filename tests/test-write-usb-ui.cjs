'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { classifyDisks, sizeText } = require('../build/write-usb.cjs');

test('USB selection only offers large, writable, removable disks without system mounts', (t) => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-usb-selection-'));
  t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
  const image = path.join(directory, 'image.img');
  fs.writeFileSync(image, Buffer.alloc(2048));
  const disks = [
    { name: '/dev/sda', type: 'disk', tran: 'sata', size: 1024 * 1024 },
    { name: '/dev/sdb', type: 'disk', tran: 'usb', size: 1024, model: 'small' },
    { name: '/dev/sdc', type: 'disk', tran: 'usb', size: 4096, ro: true },
    { name: '/dev/sdd', type: 'disk', tran: 'usb', size: 4096, children: [{ type: 'part', mountpoints: ['/'] }] },
    { name: '/dev/sde', type: 'disk', tran: 'usb', size: 4096, model: 'USB disk', children: [{ type: 'part', mountpoints: ['/run/media/user/USB'] }] },
  ];
  const { eligible, excluded } = classifyDisks(disks, image, directory);
  assert.deepEqual(eligible.map((disk) => disk.name), ['/dev/sde']);
  assert.equal(excluded.length, 3);
  assert.equal(sizeText(1024 ** 3), '1.00 GiB');
});

test('writer help and empty image errors do not request sudo or start the CLI renderer', () => {
  const help = spawnSync(process.execPath, [path.join(__dirname, '../build/write-usb.cjs'), '--default-image', '/missing.img', '--help'], { encoding: 'utf8' });
  assert.equal(help.status, 0, help.stderr);
  assert.match(`${help.stdout}${help.stderr}`, /Usage: write-usb\.cjs/);
  const empty = spawnSync(process.execPath, [path.join(__dirname, '../build/write-usb.cjs'), '--default-image', '/missing.img'], { encoding: 'utf8' });
  assert.equal(empty.status, 1);
  assert.match(empty.stderr, /USB image missing or empty/);
});

test('interactive disk prompts pause stdin so the CLI renderer receives its Enter key', async (t) => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-usb-stdin-'));
  t.after(() => fs.rmSync(directory, { recursive: true, force: true }));
  const pty = path.join(directory, 'pty-fixture');
  const compile = spawnSync('cc', ['-std=c17', '-Wall', '-Wextra', '-Werror', '-O2',
    '-o', pty, path.join(__dirname, 'pty-fixture.c'), '-lutil'], { encoding: 'utf8' });
  assert.equal(compile.status, 0, compile.stderr);
  const helper = path.join(directory, 'read-line-check.cjs');
  fs.writeFileSync(helper, `
    const { readLine } = require(${JSON.stringify(path.join(__dirname, '../build/write-usb.cjs'))});
    readLine('Select disk number: ').then((value) => {
      console.log('VALUE:' + value);
      console.log('PAUSED:' + process.stdin.isPaused());
    });
  `);
  const child = spawn(pty, ['24', '80', `${JSON.stringify(process.execPath)} ${JSON.stringify(helper)}`], {
    stdio: ['pipe', 'pipe', 'pipe'],
  });
  let output = '';
  let sent = false;
  child.stdout.on('data', (chunk) => {
    output += chunk.toString('utf8');
    if (!sent && output.includes('Select disk number:')) {
      sent = true;
      child.stdin.write('1\n');
    }
  });
  child.stderr.on('data', (chunk) => { output += chunk.toString('utf8'); });
  const result = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      child.kill('SIGKILL');
      reject(new Error(`writer prompt did not release stdin; output: ${output}`));
    }, 3000);
    child.once('close', (code, signal) => {
      clearTimeout(timer);
      resolve({ code, signal });
    });
  });
  assert.deepEqual(result, { code: 0, signal: null }, output);
  assert.match(output, /VALUE:1/);
  assert.match(output, /PAUSED:true/);
});
