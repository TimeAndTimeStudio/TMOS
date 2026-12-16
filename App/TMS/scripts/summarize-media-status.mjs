#!/usr/bin/env node
// Reads only the native engine's status JSONL (status FD 3), never pixel data.
import { createReadStream } from 'node:fs';
import { createInterface } from 'node:readline';
import { pathToFileURL } from 'node:url';

const counters = ['sampled', 'captured', 'encoded', 'previewPresented', 'dropped', 'previewDropped'];
export function createMediaSummary({ warmup = 120, duration = 120 } = {}) {
  if (![warmup, duration].every(Number.isFinite) || warmup < 0 || duration <= 0)
    throw new Error('warmup must be nonnegative and duration must be positive');
  let origin, previous, first, last, samples = 0, paused = false, disconnected = false, maxGapSeconds = 0;
  function add(row) {
    if (row.type !== 'media') return;
    if (typeof row.monotonicNs !== 'string' || !/^[1-9][0-9]*$/.test(row.monotonicNs))
      throw new Error('media report lacks an exact monotonicNs timestamp; rebuild the native engine');
    const time = BigInt(row.monotonicNs);
    if (row.requestedFps !== 30 && row.requestedFps !== 60) throw new Error('invalid requested FPS');
    for (const key of counters) {
      if (!Number.isSafeInteger(row[key]) || row[key] < 0) throw new Error(`invalid counter: ${key}`);
      if (previous && row[key] < previous[key]) throw new Error(`counter reset: ${key}; record one engine session per file`);
    }
    if (previous && (time <= BigInt(previous.monotonicNs) || row.requestedFps !== previous.requestedFps))
      throw new Error('timestamp or FPS changed within the session');
    previous = row;
    origin ??= time;
    const elapsed = Number(time - origin) / 1e9;
    if (elapsed < warmup) return;
    first ??= row;
    if (last && Number(BigInt(last.monotonicNs) - BigInt(first.monotonicNs)) / 1e9 >= duration) return;
    if (last) maxGapSeconds = Math.max(maxGapSeconds, Number(time - BigInt(last.monotonicNs)) / 1e9);
    last = row;
    samples++;
    paused ||= row.capturePaused === true;
    disconnected ||= row.previewConnected !== true;
  }
  function result() {
    const seconds = first && last ? Number(BigInt(last.monotonicNs) - BigInt(first.monotonicNs)) / 1e9 : 0;
    const delta = Object.fromEntries(counters.map(key => [key, first && last ? last[key] - first[key] : 0]));
    const rates = Object.fromEntries(['sampled', 'captured', 'encoded', 'previewPresented'].map(key => [key, seconds > 0 ? delta[key] / seconds : 0]));
    const target = first?.requestedFps ?? null;
    const threshold = target === 60 ? 59 : 29;
    // Dropped counts describe different stages and must never be added together.
    const composeAttempts = delta.captured + delta.dropped;
    const dropRatio = composeAttempts ? delta.dropped / composeAttempts : null;
    const previewDropRatio = delta.captured ? delta.previewDropped / delta.captured : null;
    const complete = seconds >= duration && samples >= 2;
    const telemetryPass = complete && maxGapSeconds <= 2.5 && !paused && !disconnected &&
      Object.values(rates).every(rate => rate >= threshold) && dropRatio !== null && dropRatio <= 0.01 &&
      previewDropRatio !== null && previewDropRatio <= 0.01;
    return { kind: 'tms-media-telemetry', requestedFps: target, warmupSeconds: warmup,
      measuredSeconds: seconds, requiredSeconds: duration, samples, complete,
      rates, delta, compositionDropRatio: dropRatio, previewDropRatio, maxGapSeconds, capturePaused: paused,
      previewDisconnected: disconnected, telemetryPass,
      hardwareAcceptance: 'unverified',
      missingEvidence: ['numbered new source frames (KMS samples can repeat)',
        'correct pixels, alpha and cursor', 'preview P95 latency',
        'RTMP and A/V sync', '30-minute soak and lock/unlock'] };
  }
  return { add, result };
}

async function main(args) {
  let input, warmup = 120, duration = 120;
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--help') {
      console.log('Usage: node summarize-media-status.mjs [--warmup SECONDS] [--duration SECONDS] STATUS.jsonl\nUse - for stdin. Input: native media status FD 3, one engine session.\nExit: 0 telemetry thresholds met, 1 unmet/incomplete, 2 invalid input.\nTelemetry alone never proves hardware acceptance.');
      return;
    }
    if (args[i] === '--warmup') warmup = Number(args[++i]);
    else if (args[i] === '--duration') duration = Number(args[++i]);
    else if (!input && (args[i] === '-' || !args[i].startsWith('-'))) input = args[i];
    else throw new Error(`unexpected argument: ${args[i]}`);
  }
  if (!input) throw new Error('specify a status JSONL file or -; see --help');
  const summary = createMediaSummary({ warmup, duration });
  const stream = input === '-' ? process.stdin : createReadStream(input);
  const lines = createInterface({ input: stream, crlfDelay: Infinity });
  let lineNumber = 0;
  try {
    for await (const line of lines) {
      lineNumber++;
      if (!line.trim()) continue;
      try { summary.add(JSON.parse(line)); }
      catch (error) { throw new Error(`line ${lineNumber}: ${error.message}`); }
    }
  } finally { lines.close(); if (input !== '-') stream.destroy(); }
  const report = summary.result();
  console.log(JSON.stringify(report, null, 2));
  process.exitCode = report.telemetryPass ? 0 : 1;
}
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href)
  main(process.argv.slice(2)).catch(error => { console.error(error.message); process.exitCode = 2; });
