// Owner: Time And Time Studio

import test from 'node:test';
import assert from 'node:assert/strict';
import childProcess from 'node:child_process';
import { syncBuiltinESMExports } from 'node:module';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import path from 'node:path';
import fsp from 'node:fs/promises';
import os from 'node:os';
import { listDisks, performDiskAction, performPartitionAction, performAuthorizedDiskAction } from '../../src/disks.js';

const DEVICE = '/dev/tmf-test-disk';
const SCRIPTS = {
  'reset-disk': 'tmfreset', 'create-partition': 'tmfcreatepartition',
  'delete-partition': 'tmfdeletepartition', format: 'tmfformat', rename: 'tmfrename',
  mount: 'tmfmount', unmount: 'tmfunmount', 'auto-mount-partition': 'tmfautomount',
};

// Intercept every child process: these tests never access or modify a real disk.
function mockDiskCommands(t, { table = 'dos', ends = [], parts = null, mounted = false } = {}) {
  const calls = [];
  const initial = parts ?? ends.map((end, i, list) => ({ start: i === 0 ? 1 : list[i - 1], end }));
  const state = { table, parts: initial.map((part) => ({ ...part })), mounted };
  const diskMiB = 1024;
  t.mock.method(process, 'getuid', () => 0);
  const spawn = t.mock.method(childProcess, 'spawn', (command, args) => {
    const call = { command, args, input: '' };
    calls.push(call);
    const child = new EventEmitter();
    child.stdin = new PassThrough();
    child.stdin.on('data', (chunk) => { call.input += chunk; });
    child.stdout = new PassThrough();
    child.stderr = new PassThrough();
    queueMicrotask(async () => {
      try {
        let output = '';
        if (command === '/usr/bin/lsblk') {
          assert.ok(args.at(-1).split(',').includes('PTTYPE'));
          output = JSON.stringify({ blockdevices: [{
            name: 'tmf-test-disk', path: DEVICE, type: 'disk', size: diskMiB * 1024 ** 2,
            pttype: state.table, mountpoints: [], ro: false,
            children: state.parts.map((part, i) => ({
              name: `tmf-test-disk${i + 1}`, path: `${DEVICE}${i + 1}`, type: 'part',
              partn: i + 1, size: (part.end - part.start) * 1024 ** 2,
              mountpoints: state.mounted ? ['/mnt/test'] : [],
              pkname: 'tmf-test-disk', fstype: 'ext4', uuid: state.uuid,
            })),
          }] });
        } else if (command === '/usr/bin/udevadm') {
          assert.deepEqual(args, ['settle', '--timeout=15']);
        } else if (command === '/usr/bin/pkexec') {
          assert.equal(args.length, 1, 'The authorization command must not contain a long payload');
          const payload = JSON.parse(call.input);
          assert.equal(path.basename(args[0]), SCRIPTS[payload.action]);
          if (state.rejectAuthorization) throw new Error('Authorization was cancelled');
          state.beforeWorker?.();
          output = JSON.stringify(await performAuthorizedDiskAction(payload));
        } else if (command === '/usr/sbin/wipefs') {
          if (args.at(-1) === DEVICE) { state.table = ''; state.parts = []; }
        } else if (['/usr/sbin/mkfs.ext4', '/usr/sbin/mkfs.vfat'].includes(command)) {
          assert.equal(args.at(-1), `${DEVICE}1`);
        } else if (command === '/usr/sbin/e2label') {
          assert.equal(args[0], `${DEVICE}1`);
        } else if (command === '/usr/bin/umount') {
          assert.deepEqual(args, ['--', state.mountPath ?? '/mnt/test']);
        } else if (command === '/usr/bin/mount') {
          assert.equal(args.at(-2), `${DEVICE}1`);
          state.mountPath = args.at(-1);
        } else if (command === '/usr/bin/chown') {
          assert.equal(args.at(-1), state.mountPath);
        } else if (command === process.execPath) {
          assert.equal(path.basename(args[0]), 'fstab-helper.cjs');
          assert.ok(['enable', 'disable'].includes(args[1]));
        } else {
          assert.equal(command, '/usr/sbin/parted', 'Unexpected command is blocked by the test');
          if (args.includes('mklabel')) { state.table = args.at(-1); state.parts = []; }
          else if (args.includes('mkpart')) {
            state.parts.push({
              start: Number.parseFloat(args.at(-2)),
              end: Number.parseFloat(args.at(-1)),
            });
          } else if (args.includes('rm')) state.parts.splice(Number(args.at(-1)) - 1, 1);
          else {
            assert.ok(args.includes('--machine'));
            const withFree = args.includes('free');
            assert.equal(args.at(-1), withFree ? 'free' : 'print');
            const lines = [`BYT;`, `${DEVICE}:${diskMiB}MiB:scsi:512:512:${state.table}:Test disk:;`];
            const ordered = [...state.parts].sort((a, b) => a.start - b.start);
            let cursor = 0.02;
            ordered.forEach((part, i) => {
              if (withFree && part.start > cursor) {
                lines.push(`1:${cursor}MiB:${part.start}MiB:${(part.start - cursor).toFixed(2)}MiB:free;`);
              }
              lines.push(`${i + 1}:${part.start}MiB:${part.end}MiB:${(part.end - part.start).toFixed(2)}MiB:::;`);
              cursor = part.end;
            });
            if (withFree && cursor < diskMiB) {
              lines.push(`1:${cursor}MiB:${diskMiB}MiB:${(diskMiB - cursor).toFixed(2)}MiB:free;`);
            }
            output = lines.join('\n');
          }
        }
        child.stdout.end(output);
        child.stderr.end();
        child.emit('close', 0, null);
      } catch (error) {
        child.stderr.end(error.stack);
        child.emit('close', 1, null);
      }
    });
    return child;
  });
  syncBuiltinESMExports();
  t.after(() => { spawn.mock.restore(); syncBuiltinESMExports(); });
  return { calls, state };
}

test('reset publishes GPT and allows creating a partition with the remaining space', async (t) => {
  const { calls } = mockDiskCommands(t);
  await performDiskAction({ action: 'reset-disk', device: DEVICE });
  assert.equal(calls.filter((call) => call.command === '/usr/bin/pkexec').length, 1);
  const afterReset = await listDisks();
  assert.equal(afterReset.disks[0].partitionTable, 'gpt');
  assert.deepEqual(afterReset.disks[0].partitions, []);
  const resetIndex = calls.findIndex((call) => call.args.includes('mklabel'));
  assert.equal(calls[resetIndex + 1].command, '/usr/bin/udevadm');

  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' });
  assert.equal(calls.filter((call) => call.command === '/usr/bin/pkexec').length, 2);
  const createIndex = calls.findIndex((call) => call.args.includes('mkpart'));
  assert.ok(createIndex > resetIndex);
  assert.deepEqual(calls[createIndex].args.slice(-3), ['primary', '1MiB', '1023MiB']);
  assert.equal(calls[createIndex + 1].command, '/usr/bin/udevadm');
  assert.equal((await listDisks()).disks[0].partitions.length, 1);
});

test('listing a GPT disk does not require privileged raw disk access', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt' });
  assert.equal((await listDisks()).disks[0].partitionTable, 'gpt');
  assert.ok(calls.every((call) => call.command === '/usr/bin/lsblk'));
});

test('creating another partition starts after the existing partition', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '0.25' });
  const create = calls.find((call) => call.args.includes('mkpart'));
  assert.ok(calls.some((call) => call.args.includes('print') && call.args.includes('free')), 'creation must inspect free-space chunks');
  assert.deepEqual(create.args.slice(-3), ['primary', '128MiB', '384MiB']);
});

test('creating a partition reuses the largest gap left by a deleted partition', async (t) => {
  const { calls } = mockDiskCommands(t, {
    table: 'gpt',
    parts: [{ start: 1, end: 100 }, { start: 200, end: 900 }, { start: 950, end: 1000 }],
  });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' });
  const create = calls.find((call) => call.args.includes('mkpart'));
  assert.deepEqual(create.args.slice(-3), ['primary', '100MiB', '200MiB']);
});

test('creating again after deleting the new partition reuses the freed space', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt' });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' });
  await performDiskAction({ action: 'delete-partition', device: `${DEVICE}1` });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' });
  const creates = calls.filter((call) => call.args.includes('mkpart'));
  assert.equal(creates.length, 2);
  assert.deepEqual(creates[0].args.slice(-3), ['primary', '1MiB', '1023MiB']);
  assert.deepEqual(creates[1].args.slice(-3), ['primary', '1MiB', '1023MiB']);
});

test('a requested size is placed inside the largest free gap', async (t) => {
  const { calls } = mockDiskCommands(t, {
    table: 'gpt',
    parts: [{ start: 1, end: 100 }, { start: 200, end: 900 }, { start: 950, end: 1000 }],
  });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '0.05' });
  const create = calls.find((call) => call.args.includes('mkpart'));
  assert.deepEqual(create.args.slice(-3), ['primary', '100MiB', '152MiB']);
});

test('creation rejects a size larger than the largest free gap', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', parts: [{ start: 1, end: 1020 }] });
  await assert.rejects(
    performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '1' }),
    /not enough free space/,
  );
  assert.ok(!calls.some((call) => call.args.includes('mkpart')));
});

test('creation rejects a disk with no usable free space', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', parts: [{ start: 1, end: 1023 }] });
  await assert.rejects(
    performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' }),
    /no free space left/,
  );
  assert.ok(!calls.some((call) => call.args.includes('mkpart')));
});

test('the free-space chunk never runs past the end of the device', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  await performDiskAction({ action: 'create-partition', device: DEVICE, sizeGiB: '' });
  const create = calls.find((call) => call.args.includes('mkpart'));
  assert.deepEqual(create.args.slice(-3), ['primary', '128MiB', '1023MiB']);
});

test('non-GPT disks and invalid sizes reject partition creation without writing', async (t) => {
  const { calls, state } = mockDiskCommands(t);
  const body = { action: 'create-partition', device: DEVICE };
  await assert.rejects(performDiskAction(body), /does not use GPT/);
  state.table = 'gpt';
  await assert.rejects(performDiskAction({ ...body, sizeGiB: '-1' }), /positive number/);
  assert.ok(!calls.some((call) => call.args.includes('mkpart')));
});

test('mounted partitions keep partition creation blocked', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128], mounted: true });
  await assert.rejects(performDiskAction({ action: 'create-partition', device: DEVICE }), /Unmount every partition/);
  assert.ok(!calls.some((call) => call.command === '/usr/bin/pkexec'));
});

test('resetting multiple partitions requests authorization only once', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128, 256] });
  await performDiskAction({ action: 'reset-disk', device: DEVICE });
  assert.equal(calls.filter((call) => call.command === '/usr/bin/pkexec').length, 1);
  assert.equal(calls.filter((call) => call.command === '/usr/sbin/wipefs').length, 3);
  assert.equal((await listDisks()).disks[0].partitionTable, 'gpt');
});

test('cancelling authorization runs no disk commands', async (t) => {
  const { calls, state } = mockDiskCommands(t);
  state.rejectAuthorization = true;
  await assert.rejects(performDiskAction({ action: 'reset-disk', device: DEVICE }), /Authorization was cancelled/);
  assert.ok(calls.every((call) => ['/usr/bin/lsblk', '/usr/bin/pkexec'].includes(call.command)));
});

test('the authorized worker checks mounted state again before writing', async (t) => {
  const { calls, state } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  state.beforeWorker = () => { state.mounted = true; };
  await assert.rejects(performDiskAction({ action: 'reset-disk', device: DEVICE }), /Unmount every partition/);
  assert.ok(calls.every((call) => ['/usr/bin/lsblk', '/usr/bin/pkexec'].includes(call.command)));
});

test('the worker cannot run without administrator authorization', async (t) => {
  t.mock.method(process, 'getuid', () => 1000);
  await assert.rejects(performPartitionAction({ action: 'reset-disk', device: DEVICE }), /Administrator authorization/);
});

for (const [fsType, tool, flags, labelFlag, labelLimit] of [
  ['ext4', '/usr/sbin/mkfs.ext4', ['-F'], '-L', 16],
  ['fat32', '/usr/sbin/mkfs.vfat', ['-F', '32'], '-n', 11],
]) {
  test(`format accepts ${fsType} without a typed device confirmation`, async (t) => {
    const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
    const result = await performDiskAction({ action: 'format', device: `${DEVICE}1`, fsType, label: 'DATA' });
    assert.equal(result.ok, true);
    const authorized = calls.filter((call) => call.command === '/usr/bin/pkexec');
    assert.equal(authorized.length, 1);
    assert.equal(path.basename(authorized[0].args[0]), 'tmfformat');
    const format = calls.find((call) => call.command === tool);
    assert.deepEqual(format.args, [...flags, labelFlag, 'DATA', `${DEVICE}1`]);
  });

  test(`format ${fsType} respects its label limit and permits no label`, async (t) => {
    const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
    const label = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ';
    await performDiskAction({ action: 'format', device: `${DEVICE}1`, fsType, label });
    await performDiskAction({ action: 'format', device: `${DEVICE}1`, fsType });
    const commands = calls.filter((call) => call.command === tool);
    assert.deepEqual(commands[0].args, [...flags, labelFlag, label.slice(0, labelLimit), `${DEVICE}1`]);
    assert.deepEqual(commands[1].args, [...flags, `${DEVICE}1`]);
  });
}

test('format rejects exFAT before requesting authorization', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  await assert.rejects(performDiskAction({ action: 'format', device: `${DEVICE}1`, fsType: 'exfat' }), /Unsupported filesystem format/);
  assert.ok(calls.every((call) => call.command === '/usr/bin/lsblk'));
});

test('rename uses tmfrename and keeps the label as a plain argument', async (t) => {
  const { calls } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  const label = 'Data $(id)';
  await performDiskAction({ action: 'rename', device: `${DEVICE}1`, label });
  const authorization = calls.filter((call) => call.command === '/usr/bin/pkexec');
  assert.equal(authorization.length, 1);
  assert.equal(path.basename(authorization[0].args[0]), 'tmfrename');
  assert.deepEqual(calls.find((call) => call.command === '/usr/sbin/e2label').args, [`${DEVICE}1`, label]);
});

test('delete and unmount use their named commands once', async (t) => {
  const { calls, state } = mockDiskCommands(t, { table: 'gpt', ends: [128], mounted: true });
  await performDiskAction({ action: 'unmount', device: `${DEVICE}1` });
  state.mounted = false;
  await performDiskAction({ action: 'delete-partition', device: `${DEVICE}1` });
  const commands = calls.filter((call) => call.command === '/usr/bin/pkexec').map((call) => path.basename(call.args[0]));
  assert.deepEqual(commands, ['tmfunmount', 'tmfdeletepartition']);
});

test('mount and auto mount retain the requesting user home after authorization', async (t) => {
  const actor = os.userInfo();
  const previousUid = process.env.PKEXEC_UID;
  process.env.PKEXEC_UID = String(actor.uid);
  t.after(() => { if (previousUid === undefined) delete process.env.PKEXEC_UID; else process.env.PKEXEC_UID = previousUid; });
  // Virtual mount folders: do not create folders or mount a real device.
  t.mock.method(fsp, 'realpath', async (value) => value);
  t.mock.method(fsp, 'lstat', async () => ({ isSymbolicLink: () => false, isDirectory: () => true }));
  t.mock.method(fsp, 'readdir', async () => []);
  const { calls, state } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  state.uuid = '1234-5678';
  const mountPath = path.join(actor.homedir, 'TMF-test-mount');
  await performDiskAction({ action: 'mount', device: `${DEVICE}1`, mountPath });
  await performDiskAction({ action: 'auto-mount-partition', device: `${DEVICE}1`, enabled: true, mountPath });
  const commands = calls.filter((call) => call.command === '/usr/bin/pkexec').map((call) => path.basename(call.args[0]));
  assert.deepEqual(commands, ['tmfmount', 'tmfautomount']);
  const config = calls.find((call) => call.command === process.execPath);
  assert.deepEqual(config.args.slice(-3), [actor.homedir, String(actor.uid), String(actor.gid)]);
});

test('a stale mount folder returns a clear message instead of HTTP 500', async (t) => {
  const previousUid = process.env.PKEXEC_UID;
  process.env.PKEXEC_UID = String(os.userInfo().uid);
  t.after(() => {
    if (previousUid === undefined) delete process.env.PKEXEC_UID;
    else process.env.PKEXEC_UID = previousUid;
  });
  t.mock.method(fsp, 'realpath', async (value) => value);
  t.mock.method(fsp, 'lstat', async () => ({
    isSymbolicLink: () => false,
    isDirectory: () => true,
  }));
  t.mock.method(fsp, 'readFile', async (value) => {
    if (value === '/proc/self/mountinfo')
      return '';
    if (value === '/etc/fstab')
      return '';
    throw new Error(`unexpected readFile ${value}`);
  });
  t.mock.method(fsp, 'readdir', async () => {
    const error = new Error('stale file handle');
    error.code = 'ESTALE';
    throw error;
  });
  const { state } = mockDiskCommands(t, { table: 'gpt', ends: [128] });
  state.uuid = '1234-5678';
  await assert.rejects(
    performDiskAction({
      action: 'mount',
      device: `${DEVICE}1`,
      mountPath: path.join(os.userInfo().homedir, 'TMF-stale-mount'),
    }),
    /stale/i);
});
