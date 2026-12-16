// Map RMS amplitude to a readable audio meter: -60 dBFS at 0%, 0 dBFS at 100%.
export function audioLevelPercent(rms) {
  if (!Number.isFinite(rms) || rms <= 0) return 0;
  return Math.max(0, Math.min(100, (20 * Math.log10(rms) + 60) / 60 * 100));
}
