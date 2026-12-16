#!/usr/bin/env node
// Local RTMP publish receiver using the same installed FFmpeg as TMS.
// Records each test stream separately and accepts another after disconnect.
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import { tmosFfmpegEnv } from './ffmpeg.js';
const port = Number(process.env.TMS_TEST_RTMP_PORT ?? 1935);
if (!Number.isInteger(port) || port < 1024 || port > 65535) throw new Error('TMS_TEST_RTMP_PORT must be 1024–65535');
const folder = process.env.TMS_TEST_RTMP_DIR ?? '/tmp/tms-rtmp-test';
fs.mkdirSync(folder, { recursive: true });
const url = `rtmp://127.0.0.1:${port}/live/test`;
let child, stopping = false, retry, failed = 0;
function listen() {
  const file = path.join(folder, `stream-${Date.now()}.flv`);
  console.log(`RTMP test ready: ${url}`);
  child = spawn('/usr/bin/ffmpeg', ['-hide_banner','-loglevel','warning','-nostdin','-listen','1','-i',url,'-map','0','-c','copy','-f','flv',file], { stdio: ['ignore','ignore','pipe'], env: tmosFfmpegEnv() });
  const started = Date.now();
  child.stderr.on('data', (data) => process.stderr.write(data));
  child.on('error', (error) => { console.error(error.message); stopping = true; process.exitCode = 1; });
  child.once('close', () => {
    if (fs.existsSync(file) && fs.statSync(file).size > 0) console.log(`Recorded: ${file}`);
    if (stopping) return;
    failed = Date.now() - started < 1000 ? failed + 1 : 0;
    if (failed >= 3) { console.error('RTMP test listener could not start; check whether the port is in use.'); process.exitCode = 1; return; }
    retry = setTimeout(listen, 300);
  });
}
function stop() { stopping = true; clearTimeout(retry); child?.kill('SIGTERM'); const timer = setTimeout(() => child?.kill('SIGKILL'),1500); timer.unref(); }
process.on('SIGINT',stop);process.on('SIGTERM',stop);listen();
