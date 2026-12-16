#!/usr/bin/env node
'use strict';

const fs = require('node:fs');

if (process.argv.length < 3) {
  console.error('Usage: check-pe-signatures.cjs EFI_FILE [EFI_FILE ...]');
  process.exit(2);
}

for (const name of process.argv.slice(2)) {
  try {
    const data = fs.readFileSync(name);
    if (data.length < 0x100 || data.toString('ascii', 0, 2) !== 'MZ') throw new Error('DOS header');
    const pe = data.readUInt32LE(0x3c);
    if (pe + 24 + 112 + 4 * 8 + 8 > data.length || data.toString('binary', pe, pe + 4) !== 'PE\0\0') throw new Error('PE header');
    const optional = pe + 24;
    if (data.readUInt16LE(optional) !== 0x20b) throw new Error('PE32+ header');
    const offset = data.readUInt32LE(optional + 112 + 4 * 8);
    const size = data.readUInt32LE(optional + 112 + 4 * 8 + 4);
    if (!offset || size < 8 || offset + size > data.length) throw new Error('certificate table bounds');
    const length = data.readUInt32LE(offset);
    const revision = data.readUInt16LE(offset + 4);
    const kind = data.readUInt16LE(offset + 6);
    if (!(length > 8 && length <= size && revision === 0x200 && kind === 2)) throw new Error('Authenticode certificate header');
    console.log(`Embedded Authenticode signature present: ${name}`);
  } catch (error) {
    console.error(`Missing or invalid PE signature table: ${name} (${error.message})`);
    process.exit(1);
  }
}
