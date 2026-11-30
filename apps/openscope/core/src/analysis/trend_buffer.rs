// Time series of samples (t, v) with a fixed capacity (ring buffer). Times
// are increasing, so a time window is found by binary search.
use super::meter::MeterSample;

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct TrendPoint {
    pub t: f64,
    pub v: f64,
}

/// A log marker drawn on the chart.
#[derive(Debug, Clone, PartialEq)]
pub struct TrendMark {
    pub t: f64,
    pub text: String,
}

/// Min / max of the samples falling in one pixel column.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct TrendColumn {
    /// Time of the last sample in the column.
    pub t: f64,
    pub lo: f64,
    pub hi: f64,
    pub first: f64,
    pub last: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct TrendColumns {
    pub cols: Vec<TrendColumn>,
    /// Overall range (infinite when empty).
    pub min: f64,
    pub max: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct TrendBuffer {
    capacity: usize,
    ts: Vec<f64>,
    vs: Vec<f64>,
    /// Index of the oldest sample.
    head: usize,
    count: usize,
    base: String,
    marks: Vec<TrendMark>,
}

impl Default for TrendBuffer {
    fn default() -> Self {
        Self::new(100_000)
    }
}

impl TrendBuffer {
    pub const MAX_MARKS: usize = 500;

    pub fn new(capacity: usize) -> Self {
        let capacity = capacity.max(1);
        TrendBuffer {
            capacity,
            ts: vec![0.0; capacity],
            vs: vec![0.0; capacity],
            head: 0,
            count: 0,
            base: String::new(),
            marks: Vec::new(),
        }
    }

    pub fn capacity(&self) -> usize {
        self.capacity
    }

    /// Number of samples held.
    pub fn len(&self) -> usize {
        self.count
    }

    pub fn is_empty(&self) -> bool {
        self.count == 0
    }

    /// Unit family of the series (V, Ω, ...).
    pub fn base(&self) -> &str {
        &self.base
    }

    pub fn marks(&self) -> &[TrendMark] {
        &self.marks
    }

    pub fn clear(&mut self, base: &str) {
        self.head = 0;
        self.count = 0;
        self.base = base.to_string();
        self.marks.clear();
    }

    pub fn mark(&mut self, t: f64, text: &str) {
        self.marks.push(TrendMark { t, text: text.to_string() });
        if self.marks.len() > Self::MAX_MARKS {
            self.marks.remove(0);
        }
    }

    /// Starts a new series when the unit family changes (V -> Ω).
    pub fn push(&mut self, t: f64, v: f64, base: &str) {
        if base != self.base {
            self.clear(base);
        }
        let i = (self.head + self.count) % self.capacity;
        self.ts[i] = t;
        self.vs[i] = v;
        if self.count < self.capacity {
            self.count += 1;
        } else {
            self.head = (self.head + 1) % self.capacity;
        }
    }

    pub fn push_sample(&mut self, sample: &MeterSample) {
        self.push(sample.t, sample.v, &sample.base);
    }

    /// The k-th sample, oldest first.
    pub fn at(&self, k: usize) -> TrendPoint {
        let i = (self.head + k) % self.capacity;
        TrendPoint { t: self.ts[i], v: self.vs[i] }
    }

    pub fn first(&self) -> Option<TrendPoint> {
        (self.count > 0).then(|| self.at(0))
    }

    pub fn last(&self) -> Option<TrendPoint> {
        (self.count > 0).then(|| self.at(self.count - 1))
    }

    /// All samples, oldest first.
    pub fn points(&self) -> Vec<TrendPoint> {
        (0..self.count).map(|k| self.at(k)).collect()
    }

    /// Index of the first sample with t >= t0.
    pub fn lower_bound(&self, t0: f64) -> usize {
        let (mut lo, mut hi) = (0, self.count);
        while lo < hi {
            let mid = (lo + hi) >> 1;
            if self.at(mid).t < t0 {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        lo
    }

    /// Min/max per pixel column between t0 and t1, so drawing costs O(width)
    /// whatever the number of samples.
    pub fn columns(&self, t0: f64, t1: f64, width: usize) -> TrendColumns {
        let mut cols: Vec<TrendColumn> = Vec::new();
        let mut lo = f64::INFINITY;
        let mut hi = f64::NEG_INFINITY;
        let span = (t1 - t0).max(1.0);
        let w = width.max(1);
        let mut col_index: i64 = -1;
        let mut k = self.lower_bound(t0);
        while k < self.count {
            let p = self.at(k);
            if p.t > t1 {
                break;
            }
            let c = ((w - 1) as i64).min(((p.t - t0) / span * w as f64).floor() as i64);
            match cols.last_mut() {
                Some(col) if c == col_index => {
                    if p.v < col.lo {
                        col.lo = p.v;
                    }
                    if p.v > col.hi {
                        col.hi = p.v;
                    }
                    col.last = p.v;
                    col.t = p.t;
                }
                _ => {
                    cols.push(TrendColumn { t: p.t, lo: p.v, hi: p.v, first: p.v, last: p.v });
                    col_index = c;
                }
            }
            if p.v < lo {
                lo = p.v;
            }
            if p.v > hi {
                hi = p.v;
            }
            k += 1;
        }
        TrendColumns { cols, min: lo, max: hi }
    }

    /// Sample nearest to time t (for the hover tooltip).
    pub fn nearest(&self, t: f64) -> Option<TrendPoint> {
        if self.count == 0 {
            return None;
        }
        let k = self.lower_bound(t);
        if k == 0 {
            return Some(self.at(0));
        }
        if k >= self.count {
            return Some(self.at(self.count - 1));
        }
        let a = self.at(k - 1);
        let b = self.at(k);
        Some(if t - a.t <= b.t - t { a } else { b })
    }
}
