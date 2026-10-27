// Time series of samples {t, v} with a fixed capacity (ring buffer). Times are
// increasing, so a time window is found by binary search.
export class TrendBuffer {
  constructor(capacity = 100000) {
    this.capacity = capacity;
    this.t = new Float64Array(capacity);
    this.v = new Float64Array(capacity);
    this.head = 0;   // index of the oldest sample
    this.size = 0;
    this.base = '';
    this.marks = [];   // {t, text}: log markers drawn on the chart
  }

  clear(base = '') {
    this.head = 0;
    this.size = 0;
    this.base = base;
    this.marks = [];
  }

  mark(t, text) {
    this.marks.push({ t, text });
    if (this.marks.length > 500) this.marks.shift();
  }

  // Starts a new series when the unit family changes (V -> Ω).
  push(t, v, base) {
    if (base !== this.base) this.clear(base);
    const i = (this.head + this.size) % this.capacity;
    this.t[i] = t;
    this.v[i] = v;
    if (this.size < this.capacity) this.size += 1;
    else this.head = (this.head + 1) % this.capacity;
  }

  at(k) {
    const i = (this.head + k) % this.capacity;
    return { t: this.t[i], v: this.v[i] };
  }

  get length() {
    return this.size;
  }

  first() {
    return this.size ? this.at(0) : null;
  }

  last() {
    return this.size ? this.at(this.size - 1) : null;
  }

  // Index of the first sample with t >= t0.
  lowerBound(t0) {
    let lo = 0;
    let hi = this.size;
    while (lo < hi) {
      const mid = (lo + hi) >> 1;
      if (this.at(mid).t < t0) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }

  // Min/max per pixel column between t0 and t1, so drawing costs O(width)
  // whatever the number of samples. Returns [{t, lo, hi, first, last}] plus
  // the overall range.
  columns(t0, t1, width) {
    const cols = [];
    let min = Infinity;
    let max = -Infinity;
    const span = Math.max(1, t1 - t0);
    let col = null;
    let colIndex = -1;
    for (let k = this.lowerBound(t0); k < this.size; k++) {
      const { t, v } = this.at(k);
      if (t > t1) break;
      const c = Math.min(width - 1, Math.floor(((t - t0) / span) * width));
      if (c !== colIndex) {
        col = { t, lo: v, hi: v, first: v, last: v };
        cols.push(col);
        colIndex = c;
      } else {
        if (v < col.lo) col.lo = v;
        if (v > col.hi) col.hi = v;
        col.last = v;
        col.t = t;
      }
      if (v < min) min = v;
      if (v > max) max = v;
    }
    return { cols, min, max };
  }

  // Sample nearest to time t (for the hover tooltip).
  nearest(t) {
    if (!this.size) return null;
    const k = this.lowerBound(t);
    if (k <= 0) return this.at(0);
    if (k >= this.size) return this.at(this.size - 1);
    const a = this.at(k - 1);
    const b = this.at(k);
    return t - a.t <= b.t - t ? a : b;
  }
}
