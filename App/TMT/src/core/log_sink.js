// Keeps redirected server output useful for diagnostics without growing forever.
import readline from 'node:readline';
import { appendBoundedLogLine } from './bounded_log.js';

const file = process.argv[2];
if (!file) {
  process.stderr.write('log_sink: expected a log file path\n');
  process.exit(2);
}

const input = readline.createInterface({ input: process.stdin, crlfDelay: Infinity });
input.on('line', (line) => appendBoundedLogLine(file, line));
