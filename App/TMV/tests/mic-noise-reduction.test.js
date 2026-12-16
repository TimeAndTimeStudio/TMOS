import test from 'node:test';
import assert from 'node:assert/strict';
import { MicProcessor } from '../public/mic-processor.js';

test('TMS microphone noise reduction processes frames without non-finite samples', () => {
  const processor = new MicProcessor(48000, { noiseSuppression: true, gain: 1, nearVoice: 40 });
  const frame = new Float32Array(128);
  for (let block = 0; block < 32; block += 1) {
    for (let i = 0; i < frame.length; i += 1) {
      const sample = block * frame.length + i;
      frame[i] = Math.sin((sample / 48000) * Math.PI * 2 * 220) * 0.15;
    }
    processor.process(frame);
    assert.ok(frame.every(Number.isFinite));
  }
  processor.destroy();
});
