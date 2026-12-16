import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { createMediaSummary } from '../../scripts/summarize-media-status.mjs';

function row(second, overrides = {}) {
  return { type: 'media', monotonicNs: String(100000000000000000n + BigInt(second) * 1000000000n),
    requestedFps: 60, sampled: second * 60, captured: second * 60,
    encoded: second * 60, previewPresented: second * 60, dropped: 0,
    previewDropped: 0, capturePaused: false, previewConnected: true, ...overrides };
}
test('uses exact monotonic counter deltas after warmup, never reported instantaneous FPS', () => {
  const s = createMediaSummary({ warmup: 2, duration: 2 });
  for (let t = 0; t <= 6; t++) s.add(row(t, { encodedFps: 99999 }));
  const r = s.result();
  assert.equal(r.measuredSeconds, 2);
  assert.equal(r.delta.encoded, 120);
  assert.equal(r.rates.encoded, 60);
  assert.equal(r.telemetryPass, true);
  assert.equal(r.hardwareAcceptance, 'unverified');
  assert.ok(r.missingEvidence.some(x => x.includes('numbered')));
});
test('short, empty, paused and disconnected measurements cannot pass', () => {
  for (const overrides of [{ capturePaused: true }, { previewConnected: false }]) {
    const s = createMediaSummary({ warmup: 0, duration: 2 });
    for (let t = 0; t <= 2; t++) s.add(row(t, t === 1 ? overrides : {}));
    assert.equal(s.result().telemetryPass, false);
  }
  const s = createMediaSummary({ warmup: 0, duration: 2 });
  assert.equal(s.result().telemetryPass, false);
  s.add(row(0)); s.add(row(1));
  assert.equal(s.result().complete, false);
});
test('low actual FPS and composition drops fail despite nominal FPS fields', () => {
  const s = createMediaSummary({ warmup: 0, duration: 2 });
  s.add(row(0));
  s.add(row(2, { encoded: 100, dropped: 3, encodedFps: 60 }));
  assert.equal(s.result().telemetryPass, false);
  assert.equal(s.result().rates.encoded, 50);
  assert.equal(s.result().compositionDropRatio, 3 / 123);
});
test('counter resets, unsafe counters, duplicate time and FPS changes are rejected', () => {
  for (const next of [row(1, { captured: -1 }), row(1, { sampled: 0 }), row(0),
    row(2, { requestedFps: 30 }), row(2, { sampled: Number.MAX_SAFE_INTEGER + 1 }),
    row(2, { monotonicNs: 100 })]) {
    const s = createMediaSummary({ warmup: 0, duration: 2 });
    s.add(row(1));
    assert.throws(() => s.add(next));
  }
});
test('CLI stdin returns distinct success, incomplete and invalid input codes', () => {
  const script = new URL('../../scripts/summarize-media-status.mjs', import.meta.url);
  const run = input => spawnSync(process.execPath, [script.pathname, '--warmup', '0', '--duration', '2', '-'], { input, encoding: 'utf8' });
  const good = run([row(0), row(1), row(2)].map(x => JSON.stringify(x)).join('\n'));
  assert.equal(good.status, 0, good.stderr);
  assert.equal(JSON.parse(good.stdout).hardwareAcceptance, 'unverified');
  assert.equal(run(JSON.stringify(row(0))).status, 1);
  const bad = run('{bad\n');
  assert.equal(bad.status, 2);
  assert.match(bad.stderr, /line 1/);
});

test('missing reports and preview-specific drops cannot be hidden by good average rates', () => {
  const gap = createMediaSummary({ warmup: 0, duration: 120 });
  gap.add(row(0)); gap.add(row(120));
  assert.equal(gap.result().complete, true);
  assert.equal(gap.result().telemetryPass, false);
  const dropped = createMediaSummary({ warmup: 0, duration: 2 });
  dropped.add(row(0)); dropped.add(row(1)); dropped.add(row(2, { previewDropped: 2 }));
  assert.equal(dropped.result().compositionDropRatio, 0);
  assert.equal(dropped.result().telemetryPass, false);
});
