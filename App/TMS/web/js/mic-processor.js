import { NoiseGate } from './mic-dsp.js';
import { VoiceDenoiser } from './voice-denoiser.js';

// Both capture implementations use exactly the same denoise/gain/gate order.
export class MicProcessor {
  constructor(rate, { noiseSuppression = false, gain = 1, nearVoice = 40 } = {}) {
    this.denoiser = noiseSuppression ? new VoiceDenoiser(rate, { nearVoice }) : null;
    this.gate = new NoiseGate(rate);
    this.gain = gain;
    this.currentGain = gain;
    this.gainSmoothing = 1 - Math.exp(-1 / (rate * 0.015));
    this.limiterGain = 1;
    this.limiterRelease = 1 - Math.exp(-1 / (rate * 0.08));
    this.level = 0;
    this.open = !this.denoiser;
  }
  configure(data) {
    if (Number.isFinite(data.nearVoice)) this.denoiser?.configure({ nearVoice: data.nearVoice });
    if (Number.isFinite(data.gain)) this.gain = Math.max(0, Math.min(4, data.gain));
    if ('threshold' in data) this.gate.configure(data);
  }
  process(samples) {
    this.denoiser?.process(samples);
    for (let i = 0; i < samples.length; i += 1) {
      this.currentGain += (this.gain - this.currentGain) * this.gainSmoothing;
      samples[i] *= this.currentGain;
    }
    this.gate.process(samples);
    let power = 0;
    for (let i = 0; i < samples.length; i += 1) {
      const peakGain = Math.min(1, 0.95 / Math.max(0.000001, Math.abs(samples[i])));
      this.limiterGain = peakGain < this.limiterGain ? peakGain
        : this.limiterGain + (1 - this.limiterGain) * this.limiterRelease;
      samples[i] = Math.max(-0.95, Math.min(0.95, samples[i] * this.limiterGain));
      power += samples[i] ** 2;
    }
    this.level = Math.sqrt(power / Math.max(1, samples.length));
    this.open = (!this.denoiser || this.denoiser.open) && this.gate.open;
    return samples;
  }
  destroy() { this.denoiser?.destroy(); }
}
