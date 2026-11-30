// Pass/fail mask test: a band of ± tolerance around a learned waveform,
// widened by `slack` samples in time so jitter does not fail it.
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct WaveMask {
    pub lo: Vec<f64>,
    pub hi: Vec<f64>,
    pub tol_mv: f64,
    pub slack: i64,
}

impl WaveMask {
    /// Learns a mask from one capture (millivolts); the app uses slack 2.
    pub fn learn(samples: &[f64], tol_mv: f64, slack: i64) -> Self {
        let n = samples.len();
        let s = slack.max(0) as usize;
        let mut lo = vec![0.0; n];
        let mut hi = vec![0.0; n];
        for i in 0..n {
            let mut a = f64::INFINITY;
            let mut b = f64::NEG_INFINITY;
            for &x in &samples[i.saturating_sub(s)..=(n - 1).min(i + s)] {
                a = a.min(x);
                b = b.max(x);
            }
            lo[i] = a - tol_mv;
            hi[i] = b + tol_mv;
        }
        WaveMask { lo, hi, tol_mv, slack }
    }

    /// Checks one capture against the mask.
    pub fn check(&self, samples: &[f64]) -> MaskResult {
        let mut violations = 0;
        let mut first = None;
        for (i, ((&x, &lo), &hi)) in samples.iter().zip(&self.lo).zip(&self.hi).enumerate() {
            if x < lo || x > hi {
                violations += 1;
                first.get_or_insert(i);
            }
        }
        MaskResult { violations, first }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct MaskResult {
    pub violations: usize,
    /// Index of the first sample outside the mask (JS: -1 when none).
    pub first: Option<usize>,
}

impl MaskResult {
    pub fn pass(&self) -> bool {
        self.violations == 0
    }
}

/// Runs the mask over successive captures and counts passes and failures.
#[derive(Debug, Clone, PartialEq, Default)]
pub struct MaskTester {
    mask: Option<WaveMask>,
    passed: usize,
    failed: usize,
    last: Option<MaskResult>,
}

impl MaskTester {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn mask(&self) -> Option<&WaveMask> {
        self.mask.as_ref()
    }

    pub fn passed(&self) -> usize {
        self.passed
    }

    pub fn failed(&self) -> usize {
        self.failed
    }

    pub fn last(&self) -> Option<&MaskResult> {
        self.last.as_ref()
    }

    pub fn reset(&mut self) {
        *self = Self::default();
    }

    /// Learns a new mask (the app uses slack 2) and clears the counts.
    pub fn learn(&mut self, samples: &[f64], tol_mv: f64, slack: i64) {
        self.mask = Some(WaveMask::learn(samples, tol_mv, slack));
        self.passed = 0;
        self.failed = 0;
        self.last = None;
    }

    /// None until a mask was learned.
    pub fn check(&mut self, samples: &[f64]) -> Option<MaskResult> {
        let r = self.mask.as_ref()?.check(samples);
        self.last = Some(r);
        if r.pass() {
            self.passed += 1;
        } else {
            self.failed += 1;
        }
        Some(r)
    }
}
