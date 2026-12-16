#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');
const { once } = require('node:events');

const SECTOR = 512;
const MIB = 1024 * 1024;
const ESP_GUID = Buffer.from('28732ac11ff8d211ba4b00a0c93ec93b', 'hex');

function crc32(buffer) {
  let crc = 0xffffffff;
  for (const byte of buffer) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++) crc = (crc >>> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

function readAt(fd, length, position) {
  const output = Buffer.alloc(length);
  let read = 0;
  while (read < length) {
    const count = fs.readSync(fd, output, read, length - read, position + read);
    if (!count) break;
    read += count;
  }
  return output.subarray(0, read);
}

function layout(image) {
  const fd = fs.openSync(image, 'r');
  try {
    const length = fs.fstatSync(fd).size;
    const mbr = readAt(fd, SECTOR, 0);
    if (length % SECTOR || mbr.length !== SECTOR || mbr[510] !== 0x55 || mbr[511] !== 0xaa || mbr[450] !== 0xee) throw new Error('Not a GPT USB disk image.');
    function header(lba) {
      const data = readAt(fd, SECTOR, lba * SECTOR);
      if (data.length !== SECTOR || data.toString('ascii', 0, 8) !== 'EFI PART') throw new Error('Missing GPT header.');
      const size = data.readUInt32LE(12);
      const checksum = data.readUInt32LE(16);
      if (size < 92 || size > SECTOR) throw new Error('Invalid GPT header size.');
      const crcData = Buffer.from(data.subarray(0, size));
      crcData.writeUInt32LE(0, 16);
      if (crc32(crcData) !== checksum) throw new Error('GPT header checksum mismatch.');
      const here = Number(data.readBigUInt64LE(24));
      const other = Number(data.readBigUInt64LE(32));
      const first = Number(data.readBigUInt64LE(40));
      const last = Number(data.readBigUInt64LE(48));
      const entriesLba = Number(data.readBigUInt64LE(72));
      const count = data.readUInt32LE(80);
      const entrySize = data.readUInt32LE(84);
      const entriesCrc = data.readUInt32LE(88);
      if (here !== lba || count < 1 || count > 4096 || entrySize < 128 || entrySize > 4096) throw new Error('Invalid GPT partition array.');
      const entries = readAt(fd, count * entrySize, entriesLba * SECTOR);
      if (entries.length !== count * entrySize || crc32(entries) !== entriesCrc) throw new Error('GPT partition array checksum mismatch.');
      return { entries, count, entrySize, other, first, last };
    }
    const main = header(1);
    const backup = header(main.other);
    if (main.other !== length / SECTOR - 1 || backup.other !== 1 || !main.entries.equals(backup.entries)) throw new Error('Primary and backup GPT do not match.');
    const partitions = [];
    for (let index = 0; index < main.count; index++) {
      const entry = main.entries.subarray(index * main.entrySize, (index + 1) * main.entrySize);
      if (!entry.subarray(0, 16).equals(Buffer.alloc(16))) partitions.push(entry);
    }
    if (partitions.length !== 1 || !partitions[0].subarray(0, 16).equals(ESP_GUID)) throw new Error('Expected exactly one EFI System Partition.');
    const start = Number(partitions[0].readBigUInt64LE(32));
    const end = Number(partitions[0].readBigUInt64LE(40));
    if (!(main.first <= start && start <= end && end <= main.last)) throw new Error('Partition outside GPT usable space.');
    const bpb = readAt(fd, SECTOR, start * SECTOR);
    if (bpb.toString('ascii', 82, 90) !== 'FAT32   ' || bpb[510] !== 0x55 || bpb[511] !== 0xaa) throw new Error('The EFI partition must use FAT32.');
    const name = partitions[0].subarray(56, 128).toString('utf16le').replace(/\0+$/, '');
    const label = bpb.toString('ascii', 71, 82).trim();
    if (name !== 'TMOS' || label !== 'TMOS') throw new Error('Expected GPT partition name and FAT32 label TMOS.');
    return { offset: start * SECTOR, size: (end - start + 1) * SECTOR, partition: 1, filesystem: 'FAT32', label, name };
  } finally { fs.closeSync(fd); }
}

function listTree(root) {
  const files = [];
  const directories = [];
  function visit(directory) {
    for (const item of fs.readdirSync(directory, { withFileTypes: true })) {
      const full = path.join(directory, item.name);
      if (item.isSymbolicLink()) throw new Error('Store Unix symlinks inside media.squashfs, not FAT32.');
      if (item.isDirectory()) { directories.push(full); visit(full); }
      else if (item.isFile()) files.push(full);
    }
  }
  visit(root);
  return { files, directories };
}

function run(command, args) {
  const result = spawnSync(command, args, { stdio: 'inherit' });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${command} exited with status ${result.status}`);
}

async function copyFileToFat(imageSpec, source, destination, onBytes) {
  const child = spawn('mcopy', ['-o', '-i', imageSpec, '-', destination], {
    stdio: ['pipe', 'inherit', 'inherit'],
  });
  const sourceStream = fs.createReadStream(source, { highWaterMark: 8 * MIB });
  const closed = once(child, 'close');
  let spawnError = null;
  child.once('error', (error) => { spawnError = error; });
  child.stdin.on('error', (error) => { spawnError = error; });
  try {
    for await (const chunk of sourceStream) {
      await new Promise((resolve, reject) => {
        child.stdin.write(chunk, (error) => error ? reject(error) : resolve());
      });
      if (spawnError) throw spawnError;
      onBytes(chunk.length);
    }
    child.stdin.end();
    const [code, signal] = await closed;
    if (spawnError) throw spawnError;
    if (code !== 0) throw new Error(`mcopy exited with ${signal || code} while writing ${destination}`);
  } catch (error) {
    sourceStream.destroy();
    if (child.exitCode === null && child.signalCode === null) child.kill('SIGTERM');
    await closed.catch(() => {});
    throw error;
  }
}

async function create(stage, image) {
  stage = fs.realpathSync(stage);
  image = path.resolve(image);
  const { files, directories } = listTree(stage);
  if (!files.length) throw new Error('USB staging directory is empty.');
  let payload = 0;
  for (const file of files) {
    const size = fs.statSync(file).size;
    if (size >= 2 ** 32) throw new Error(`File exceeds the FAT32 4 GiB limit: ${file}`);
    payload += size;
  }
  const partitionMib = Math.max(128, Math.ceil((payload + Math.max(64 * MIB, Math.floor(payload / 20))) / MIB));
  const relative = (item) => path.relative(stage, item).split(path.sep).join('/');
  directories.sort((left, right) => relative(left).split('/').length - relative(right).split('/').length || relative(left).localeCompare(relative(right)));
  files.sort((left, right) => relative(left).localeCompare(relative(right)));
  // Count payload bytes in 8 MiB chunks plus one completion unit per FAT item
  // and the fixed GPT/format setup, so large media.squashfs copies advance
  // smoothly instead of jumping once for the whole top-level directory.
  const totalWork = payload + files.length + directories.length + 2;
  let completedWork = 0;
  const progress = () => console.log(`TMOS_CLI_PROGRESS ${completedWork}/${totalWork}`);
  progress();
  fs.mkdirSync(path.dirname(image), { recursive: true });
  const temporary = `${image}.building`;
  try {
    const fd = fs.openSync(temporary, 'w');
    fs.ftruncateSync(fd, (partitionMib + 2) * MIB);
    fs.closeSync(fd);
    run('parted', ['--script', temporary, 'mklabel', 'gpt', 'mkpart', 'TMOS', 'fat32', '1MiB', `${partitionMib + 1}MiB`, 'set', '1', 'esp', 'on']);
    completedWork++;
    progress();
    const spec = `${temporary}@@${MIB}`;
    run('mformat', ['-i', spec, '-F', '-T', String(partitionMib * 2048), '-H', '2048', '-v', 'TMOS', '::']);
    completedWork++;
    progress();
    for (const directory of directories) {
      const target = `::/${relative(directory)}`;
      run('mmd', ['-i', spec, target]);
      completedWork++;
      progress();
    }
    for (const file of files) {
      const size = fs.statSync(file).size;
      const target = `::/${relative(file)}`;
      await copyFileToFat(spec, file, target, (bytes) => {
        completedWork += bytes;
        progress();
      });
      completedWork++;
      progress();
    }
    const details = layout(temporary);
    fs.renameSync(temporary, image);
    console.log(`Built USB image: ${image}`);
    console.log(JSON.stringify(details));
  } finally { fs.rmSync(temporary, { force: true }); }
}

async function main() {
  const [command, imageOrStage, output] = process.argv.slice(2);
  if (command === 'create' && imageOrStage && output) await create(imageOrStage, output);
  else if ((command === 'check' || command === 'offset') && imageOrStage) {
    const details = layout(imageOrStage);
    console.log(command === 'offset' ? details.offset : JSON.stringify(details));
  } else {
    console.error('Usage: usb-image.cjs create STAGE IMAGE | check IMAGE | offset IMAGE');
    process.exit(2);
  }
}

main().catch((error) => {
  console.error(`usb-image: ${error.message}`);
  process.exit(1);
});
