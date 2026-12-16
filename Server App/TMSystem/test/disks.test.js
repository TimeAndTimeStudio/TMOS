import test from 'node:test';
import assert from 'node:assert/strict';
import { isSystemDisk, flattenDevices, VALID_ACTIONS } from '../server/disks.js';

test('isSystemDisk excludes root, boot, efi, swap, and dataDir disks', () => {
  const tree = [
    {
      name: 'nvme0n1',
      path: '/dev/nvme0n1',
      type: 'disk',
      children: [
        { name: 'nvme0n1p1', path: '/dev/nvme0n1p1', type: 'part', mountpoints: ['/boot/efi'] },
        { name: 'nvme0n1p2', path: '/dev/nvme0n1p2', type: 'part', mountpoints: ['/'] },
      ],
    },
    {
      name: 'sda',
      path: '/dev/sda',
      type: 'disk',
      children: [
        { name: 'sda1', path: '/dev/sda1', type: 'part', mountpoints: ['/var/lib/tmos/tmsystem/mounts/usb'] },
      ],
    },
    {
      name: 'sdb',
      path: '/dev/sdb',
      type: 'disk',
      children: [],
    },
  ];
  const all = flattenDevices(tree);
  assert.equal(isSystemDisk(all.find((d) => d.name === 'nvme0n1'), all), true);
  assert.equal(isSystemDisk(all.find((d) => d.name === 'sda'), all), false);
  assert.equal(isSystemDisk(all.find((d) => d.name === 'sdb'), all), false);
  assert.equal(isSystemDisk(all.find((d) => d.name === 'sda'), all, new Set(['sda'])), true);
});

test('VALID_ACTIONS includes all TMF-parity disk actions', () => {
  for (const action of [
    'mount',
    'unmount',
    'auto-mount-partition',
    'format',
    'rename',
    'create-partition',
    'delete-partition',
    'reset-disk',
  ]) {
    assert.ok(VALID_ACTIONS.has(action), `missing action ${action}`);
  }
});
