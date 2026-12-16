// Owner: Time And Time Studio

import { performAuthorizedDiskAction } from './disks.js';

try {
  let input = '';
  process.stdin.setEncoding('utf8');
  for await (const chunk of process.stdin) {
    input += chunk;
    if (Buffer.byteLength(input) > 65_536) throw new Error('Disk request is too large');
  }
  const body = JSON.parse(input);
  if (!body || body.action !== process.argv[2]) throw new Error('Disk action does not match the authorized command');
  const result = await performAuthorizedDiskAction(body);
  process.stdout.write(JSON.stringify(result));
} catch (error) {
  process.stderr.write(`${error.message}\n`);
  process.exitCode = 1;
}
