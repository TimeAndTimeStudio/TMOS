// Owner: Time And Time Studio

import fs from 'node:fs';
import path from 'node:path';

export const MAX_LOG_LINES = 200;
const buffers = new Map();

function readRecentLines(file) {
  try {
    const contents = fs.readFileSync(file, 'utf8');
    const lines = contents.split(/\r?\n/);
    if (lines.at(-1) === '') lines.pop();
    return lines.slice(-MAX_LOG_LINES);
  } catch {
    return [];
  }
}

export function resetBoundedLogFile(file) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, '');
  buffers.set(file, []);
}

export function appendBoundedLogLine(file, line) {
  try {
    fs.mkdirSync(path.dirname(file), { recursive: true });
    let lines = buffers.get(file);
    if (!lines) {
      lines = readRecentLines(file);
      buffers.set(file, lines);
    }

    const nextLine = String(line);
    lines.push(nextLine);
    if (lines.length > MAX_LOG_LINES) {
      lines.shift();
      fs.writeFileSync(file, `${lines.join('\n')}\n`);
    } else {
      fs.appendFileSync(file, `${nextLine}\n`);
    }
  } catch {
    // Logging must never prevent the server from running.
  }
}
