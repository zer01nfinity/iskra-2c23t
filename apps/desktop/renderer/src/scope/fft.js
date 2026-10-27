// Magnitude spectrum of a real signal: Hann window, radix-2 FFT, amplitude
// in dBV (0 dBV = 1 V amplitude sine) per bin.

export function fftInPlace(re, im) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      [re[i], re[j]] = [re[j], re[i]];
      [im[i], im[j]] = [im[j], im[i]];
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (-2 * Math.PI) / len;
    const wr = Math.cos(ang);
    const wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1;
      let ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k;
        const b = a + len / 2;
        const tr = re[b] * cr - im[b] * ci;
        const ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr;
        im[b] = im[a] - ti;
        re[a] += tr;
        im[a] += ti;
        const nr = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = nr;
      }
    }
  }
}

// samplesMv: channel in millivolts. Returns {binHz, db: Float64Array(n/2), peak: {hz, db}}.
export function spectrum(samplesMv, sampleNs) {
  let n = 1;
  while (n * 2 <= samplesMv.length) n *= 2;
  if (n < 16) return null;
  const re = new Float64Array(n);
  const im = new Float64Array(n);
  let mean = 0;
  for (let i = 0; i < n; i++) mean += samplesMv[i];
  mean /= n;
  let wsum = 0;
  for (let i = 0; i < n; i++) {
    const w = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (n - 1));
    wsum += w;
    re[i] = ((samplesMv[i] - mean) / 1000) * w;
  }
  fftInPlace(re, im);
  const db = new Float64Array(n / 2);
  const binHz = 1e9 / (sampleNs * n);
  let peak = { hz: 0, db: -Infinity };
  for (let k = 0; k < n / 2; k++) {
    const amp = (2 * Math.hypot(re[k], im[k])) / wsum;
    db[k] = 20 * Math.log10(Math.max(amp, 1e-9));
    if (k > 0 && db[k] > peak.db) peak = { hz: k * binHz, db: db[k] };
  }
  return { binHz, db, peak };
}
