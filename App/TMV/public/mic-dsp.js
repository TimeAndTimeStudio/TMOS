// Shared DSP used by the native Node audio capture service.
export class NoiseGate {
  constructor(rate) {
    this.rate = rate;
    this.attack = Math.exp(-1 / (0.003 * rate));
    this.release = Math.exp(-1 / (0.1 * rate));
    this.enabled = false;
    this.threshold = 0;
    this.envelope = 1;
    this.hold = 0;
    this.open = true;
    this.levelWindow = new Float64Array(128);
    this.levelOffset = 0;
    this.levelPower = 0;
  }

  configure({ enabled, threshold }) {
    const wasEnabled = this.enabled;
    this.threshold = Number.isFinite(threshold) ? Math.max(0, Math.min(1, threshold)) : 0;
    this.enabled = Boolean(enabled) && this.threshold > 0;
    if (this.enabled && !wasEnabled) {
      this.envelope = 0; this.hold = 0; this.open = false;
      this.levelWindow.fill(0); this.levelOffset = 0; this.levelPower = 0;
    }
  }

  process(samples) {
    if (!samples.length) return samples;
    // A rolling 128-sample detector has the same timing for every capture block
    // size. Input-block RMS previously cut different words on the fallback path.
    for (let i = 0; i < samples.length; i += 1) {
      const sample = Number.isFinite(samples[i]) ? samples[i] : 0;
      const previous = this.levelWindow[this.levelOffset];
      this.levelWindow[this.levelOffset] = sample * sample;
      this.levelPower = Math.max(0, this.levelPower + sample * sample - previous);
      this.levelOffset = (this.levelOffset + 1) % this.levelWindow.length;
      const rms = Math.sqrt(this.levelPower / this.levelWindow.length);
      if (!this.enabled) { this.open = true; this.hold = 0; }
      else if (rms >= this.threshold) { this.open = true; this.hold = Math.round(this.rate * 0.2); }
      else {
        this.hold = Math.max(0, this.hold - 1);
        this.open = this.open && (this.hold > 0 || rms >= this.threshold * 0.65);
      }
      const target = this.open ? 1 : 0;
      const coefficient = target > this.envelope ? this.attack : this.release;
      this.envelope += (target - this.envelope) * (1 - coefficient);
      samples[i] = sample * this.envelope;
    }
    return samples;
  }
}
