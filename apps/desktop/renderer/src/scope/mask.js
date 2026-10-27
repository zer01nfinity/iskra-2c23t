// Pass/fail mask test: a band of ± tolerance around a learned waveform,
// widened by `slack` samples in time so jitter does not fail it.

export function learnMask(samples, { tolMv, slack = 2 }) {
  const n = samples.length;
  const lo = new Float64Array(n);
  const hi = new Float64Array(n);
  for (let i = 0; i < n; i++) {
    let a = Infinity;
    let b = -Infinity;
    for (let j = Math.max(0, i - slack); j <= Math.min(n - 1, i + slack); j++) {
      a = Math.min(a, samples[j]);
      b = Math.max(b, samples[j]);
    }
    lo[i] = a - tolMv;
    hi[i] = b + tolMv;
  }
  return { lo, hi, tolMv, slack };
}

// Returns {pass, violations, first} for one capture.
export function checkMask(mask, samples) {
  const n = Math.min(mask.lo.length, samples.length);
  let violations = 0;
  let first = -1;
  for (let i = 0; i < n; i++) {
    if (samples[i] < mask.lo[i] || samples[i] > mask.hi[i]) {
      violations += 1;
      if (first < 0) first = i;
    }
  }
  return { pass: violations === 0, violations, first };
}

export class MaskTester {
  constructor() {
    this.reset();
  }

  reset() {
    this.mask = null;
    this.passed = 0;
    this.failed = 0;
    this.last = null;
  }

  learn(samples, opts) {
    this.mask = learnMask(samples, opts);
    this.passed = 0;
    this.failed = 0;
    this.last = null;
  }

  check(samples) {
    if (!this.mask) return null;
    this.last = checkMask(this.mask, samples);
    if (this.last.pass) this.passed += 1;
    else this.failed += 1;
    return this.last;
  }
}
