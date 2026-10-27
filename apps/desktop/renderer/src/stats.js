// Statistics of a series of readings: histogram, drift (least-squares
// slope) and the overlapping Allan deviation.

// Bins by the Freedman–Diaconis rule, between 5 and 60 of them.
export function histogram(values, { bins = 0 } = {}) {
  const n = values.length;
  if (!n) return null;
  const sorted = Float64Array.from(values).sort();
  const min = sorted[0];
  const max = sorted[n - 1];
  let count = bins;
  if (!count) {
    const q = (p) => sorted[Math.min(n - 1, Math.floor(p * (n - 1)))];
    const iqr = q(0.75) - q(0.25);
    const width = (2 * iqr) / Math.cbrt(n);
    count = width > 0 ? Math.ceil((max - min) / width) : Math.ceil(Math.sqrt(n));
  }
  count = max > min ? Math.max(5, Math.min(60, count)) : 1;
  const width = max > min ? (max - min) / count : 1;
  const counts = new Uint32Array(count);
  for (const v of values) counts[Math.min(count - 1, Math.floor((v - min) / width))] += 1;
  let mean = 0;
  for (const v of values) mean += v;
  mean /= n;
  let sq = 0;
  for (const v of values) sq += (v - mean) ** 2;
  return { min, max, width, counts, mean, std: n > 1 ? Math.sqrt(sq / (n - 1)) : 0, n };
}

// y = a + b·x by least squares; r2 = coefficient of determination.
export function linearFit(xs, ys) {
  const n = Math.min(xs.length, ys.length);
  if (n < 2) return null;
  let sx = 0;
  let sy = 0;
  for (let k = 0; k < n; k++) {
    sx += xs[k];
    sy += ys[k];
  }
  const mx = sx / n;
  const my = sy / n;
  let sxx = 0;
  let sxy = 0;
  let syy = 0;
  for (let k = 0; k < n; k++) {
    sxx += (xs[k] - mx) ** 2;
    sxy += (xs[k] - mx) * (ys[k] - my);
    syy += (ys[k] - my) ** 2;
  }
  if (sxx === 0) return null;
  const slope = sxy / sxx;
  return { slope, intercept: my - slope * mx, r2: syy > 0 ? (sxy * sxy) / (sxx * syy) : 1 };
}

// Drift of readings over time: slope per second, minute and hour.
// times in milliseconds.
export function drift(times, values) {
  const t0 = times[0];
  const fit = linearFit(Array.from(times, (t) => (t - t0) / 1000), values);
  if (!fit) return null;
  return { perS: fit.slope, perMin: fit.slope * 60, perHour: fit.slope * 3600, r2: fit.r2 };
}

// Overlapping Allan deviation of equally spaced readings `y` (period tau0 s)
// for averaging times tau = m·tau0, m = 1, 2, 4, … while at least
// `minTerms` differences remain.
export function allanDeviation(y, tau0 = 1, { minTerms = 3 } = {}) {
  const n = y.length;
  const x = new Float64Array(n + 1);   // cumulative sums
  for (let k = 0; k < n; k++) x[k + 1] = x[k] + y[k];
  const out = [];
  for (let m = 1; n - 2 * m + 1 >= minTerms; m *= 2) {
    let s = 0;
    const terms = n - 2 * m + 1;
    for (let j = 0; j < terms; j++) {
      const d = x[j + 2 * m] - 2 * x[j + m] + x[j];
      s += d * d;
    }
    out.push({ tau: m * tau0, adev: Math.sqrt(s / (2 * m * m * terms)), terms });
  }
  return out;
}

// Typical spacing of sample times (ms -> s), the median of the differences.
export function medianStep(times) {
  if (times.length < 2) return null;
  const d = [];
  for (let k = 1; k < times.length; k++) d.push(times[k] - times[k - 1]);
  d.sort((a, b) => a - b);
  return d[Math.floor(d.length / 2)] / 1000;
}
