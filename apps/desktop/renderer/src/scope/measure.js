// Waveform measurements on one channel (millivolts, uniform sample period).

export function measure(samples, sampleNs) {
  const n = samples.length;
  if (!n) return null;
  let min = Infinity;
  let max = -Infinity;
  let sum = 0;
  let sq = 0;
  for (const v of samples) {
    if (v < min) min = v;
    if (v > max) max = v;
    sum += v;
    sq += v * v;
  }
  const mean = sum / n;
  const out = { min, max, vpp: max - min, mean, rms: Math.sqrt(sq / n), freqHz: null, duty: null };
  if (out.vpp <= 0) return out;
  // Rising crossings of the mid level with 10 % hysteresis.
  const mid = (max + min) / 2;
  const hyst = out.vpp * 0.1;
  let armed = samples[0] < mid - hyst;
  const rises = [];
  let high = 0;
  for (let i = 0; i < n; i++) {
    const v = samples[i];
    if (v > mid) high += 1;
    if (armed && v >= mid + hyst) {
      // interpolate where the signal crossed `mid`
      let j = i;
      while (j > 0 && samples[j - 1] >= mid) j--;
      const a = samples[Math.max(0, j - 1)];
      const b = samples[j];
      rises.push(j - 1 + (b !== a ? (mid - a) / (b - a) : 0.5));
      armed = false;
    } else if (!armed && v <= mid - hyst) {
      armed = true;
    }
  }
  if (rises.length >= 2) {
    const period = (rises[rises.length - 1] - rises[0]) / (rises.length - 1);
    out.freqHz = 1e9 / (period * sampleNs);
    out.duty = (high / n) * 100;
  }
  return out;
}
