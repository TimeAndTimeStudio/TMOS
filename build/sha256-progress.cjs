#!/usr/bin/env node
// Stream a large image through SHA-256 and write the standard
// "<hex>  <basename>" checksum file, while reporting byte progress on stdout
// as "TMOS_CLI_PROGRESS read/total" so the UI does not stall at the tail of
// the final USB-image step (a bare `sha256sum` emits nothing until it exits).
const fs = require('fs');
const crypto = require('crypto');
const path = require('path');

const image = process.argv[2];
const outfile = process.argv[3];
if (!image || !outfile) {
  console.error('Usage: sha256-progress.cjs IMAGE OUT.sha256');
  process.exit(2);
}

let size;
try {
  size = fs.statSync(image).size;
} catch (error) {
  console.error(`sha256-progress: cannot stat ${image}: ${error.message}`);
  process.exit(1);
}

const hash = crypto.createHash('sha256');
let readTotal = 0;
const report = () => console.log(`TMOS_CLI_PROGRESS ${readTotal}/${size}`);
report();

fs.createReadStream(image, { highWaterMark: 8 * 1024 * 1024 })
  .on('data', (chunk) => {
    hash.update(chunk);
    readTotal += chunk.length;
    report();
  })
  .on('error', (error) => {
    console.error(`sha256-progress: ${error.message}`);
    process.exit(1);
  })
  .on('end', () => {
    const digest = hash.digest('hex');
    fs.writeFileSync(outfile, `${digest}  ${path.basename(image)}\n`);
    console.log(`Wrote USB image checksum: ${outfile}`);
  });
