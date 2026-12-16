import test from 'node:test';
import assert from 'node:assert/strict';
import { NoiseGate } from '../../web/js/mic-dsp.js';

const block = (value, frames = 128) => new Float32Array(frames).fill(value);

test('disabled gate passes audio unchanged', () => {
  const gate = new NoiseGate(48000);
  const samples = block(0.2);
  gate.process(samples);
  assert.ok(samples.every((sample) => Math.abs(sample - 0.2) < 1e-6));
});

test('quiet noise and the hysteresis band cannot open a closed gate', () => {
  const gate = new NoiseGate(48000);
  gate.configure({ enabled: true, threshold: 0.05 });
  const quiet = block(0.01);
  gate.process(quiet);
  assert.equal(gate.open, false);
  assert.ok(quiet.every((sample) => sample === 0));
  gate.process(block(0.04));
  assert.equal(gate.open, false);
});

test('speech opens smoothly and holds through short pauses before fading out', () => {
  const gate = new NoiseGate(48000);
  gate.configure({ enabled: true, threshold: 0.05 });
  const voice = block(0.2, 2400);
  gate.process(voice);
  assert.equal(gate.open, true);
  assert.ok(voice[0] < 0.01);
  assert.ok(voice.at(-1) > 0.199);
  gate.process(block(0.001, 4800));
  assert.equal(gate.open, true, 'a 100 ms pause retains the beginning of the next word');
  gate.process(block(0.001, 6000));
  assert.equal(gate.open, false);
  const noise = block(0.001, 24000);
  gate.process(noise);
  assert.ok(noise.at(-1) < 0.00001);
});

test('disabling the gate resumes audio without an abrupt sample jump', () => {
  const gate = new NoiseGate(48000);
  gate.configure({ enabled: true, threshold: 0.1 });
  gate.process(block(0.01));
  gate.configure({ enabled: false, threshold: 0 });
  const voice = block(0.2, 2400);
  gate.process(voice);
  assert.ok(voice[0] < 0.01);
  assert.ok(voice.at(-1) > 0.199);
});

test('invalid thresholds cannot poison the output with NaN', () => {
  const gate = new NoiseGate(48000);
  gate.configure({ enabled: true, threshold: NaN });
  const voice = block(0.2);
  gate.process(voice);
  assert.ok(voice.every(Number.isFinite));
  assert.equal(gate.enabled, false);
});

test('enabled gate timing is independent of capture block size', () => {
  const input = new Float32Array(48000);
  for (let i = 113; i < 14137; i += 1) input[i] = 0.15 * Math.sin(i * 0.035);
  for (let i = 24059; i < 36007; i += 1) input[i] = 0.12 * Math.sin(i * 0.041);
  const run = (size) => {
    const gate = new NoiseGate(48000), result = input.slice();
    gate.configure({ enabled: true, threshold: 0.03 });
    for (let i = 0; i < result.length; i += size) gate.process(result.subarray(i, i + size));
    return result;
  };
  assert.deepEqual(run(128), run(1024));
  assert.deepEqual(run(128), run(173));
});
