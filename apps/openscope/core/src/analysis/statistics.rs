// Statistics of a series of readings: histogram, drift (least-squares
// slope) and the overlapping Allan deviation.

#[derive(Debug, Clone, PartialEq)]
pub struct Histogram {
    pub min: f64,
    pub max: f64,
    /// Bin width (1 for a constant series).
    pub width: f64,
    pub counts: Vec<usize>,
    pub mean: f64,
    /// Sample standard deviation (n - 1).
    pub std: f64,
    pub n: usize,
}

impl Histogram {
    /// Bins by the Freedman–Diaconis rule, between 5 and 60 of them, unless
    /// `bins` is not 0. None for no values.
    pub fn new(values: &[f64], bins: usize) -> Option<Self> {
        let n = values.len();
        if n == 0 {
            return None;
        }
        let mut sorted = values.to_vec();
        sorted.sort_by(|a, b| a.total_cmp(b));
        let lo = sorted[0];
        let hi = sorted[n - 1];
        let mut count = bins;
        if count == 0 {
            let q = |p: f64| sorted[(n - 1).min((p * (n - 1) as f64).floor() as usize)];
            let iqr = q(0.75) - q(0.25);
            let w = 2.0 * iqr / (n as f64).cbrt();
            let c = if w > 0.0 { ((hi - lo) / w).ceil() } else { (n as f64).sqrt().ceil() };
            count = if c.is_finite() { c.min(1e6) as usize } else { 60 };
        }
        count = if hi > lo { count.clamp(5, 60) } else { 1 };
        let width = if hi > lo { (hi - lo) / count as f64 } else { 1.0 };
        let mut counts = vec![0; count];
        for &v in values {
            let x = ((v - lo) / width).floor();
            counts[if x.is_finite() { x.min((count - 1) as f64).max(0.0) as usize } else { 0 }] += 1;
        }
        let mean = values.iter().sum::<f64>() / n as f64;
        let sq: f64 = values.iter().map(|v| (v - mean) * (v - mean)).sum();
        Some(Histogram {
            min: lo,
            max: hi,
            width,
            counts,
            mean,
            std: if n > 1 { (sq / (n - 1) as f64).sqrt() } else { 0.0 },
            n,
        })
    }
}

/// y = intercept + slope · x by least squares; r2 = coefficient of determination.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct LinearFit {
    pub slope: f64,
    pub intercept: f64,
    pub r2: f64,
}

impl LinearFit {
    /// None below two points or when all x are equal.
    pub fn new(xs: &[f64], ys: &[f64]) -> Option<Self> {
        let n = xs.len().min(ys.len());
        if n < 2 {
            return None;
        }
        let (mut sx, mut sy) = (0.0, 0.0);
        for k in 0..n {
            sx += xs[k];
            sy += ys[k];
        }
        let mx = sx / n as f64;
        let my = sy / n as f64;
        let (mut sxx, mut sxy, mut syy) = (0.0, 0.0, 0.0);
        for k in 0..n {
            sxx += (xs[k] - mx) * (xs[k] - mx);
            sxy += (xs[k] - mx) * (ys[k] - my);
            syy += (ys[k] - my) * (ys[k] - my);
        }
        if sxx == 0.0 {
            return None;
        }
        let slope = sxy / sxx;
        Some(LinearFit { slope, intercept: my - slope * mx, r2: if syy > 0.0 { sxy * sxy / (sxx * syy) } else { 1.0 } })
    }
}

/// Drift of readings over time: slope per second, minute and hour.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Drift {
    pub per_s: f64,
    pub per_min: f64,
    pub per_hour: f64,
    pub r2: f64,
}

impl Drift {
    /// `times` in milliseconds.
    pub fn new(times: &[f64], values: &[f64]) -> Option<Self> {
        let t0 = *times.first()?;
        let xs: Vec<f64> = times.iter().map(|t| (t - t0) / 1000.0).collect();
        let fit = LinearFit::new(&xs, values)?;
        Some(Drift { per_s: fit.slope, per_min: fit.slope * 60.0, per_hour: fit.slope * 3600.0, r2: fit.r2 })
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct AllanPoint {
    /// Averaging time, s.
    pub tau: f64,
    pub adev: f64,
    /// Number of differences averaged.
    pub terms: usize,
}

/// Overlapping Allan deviation of equally spaced readings `y` (period `tau0`
/// s) for averaging times tau = m·tau0, m = 1, 2, 4, … while at least
/// `min_terms` differences remain (the app uses tau0 = 1, min_terms = 3).
pub fn allan_deviation(y: &[f64], tau0: f64, min_terms: usize) -> Vec<AllanPoint> {
    let n = y.len();
    let mut x = vec![0.0; n + 1]; // cumulative sums
    for k in 0..n {
        x[k + 1] = x[k] + y[k];
    }
    let mut out = Vec::new();
    let mut m = 1;
    while n as i64 - 2 * m as i64 + 1 >= min_terms as i64 {
        let terms = n - 2 * m + 1;
        let mut s = 0.0;
        for j in 0..terms {
            let d = x[j + 2 * m] - 2.0 * x[j + m] + x[j];
            s += d * d;
        }
        out.push(AllanPoint { tau: m as f64 * tau0, adev: (s / (2.0 * (m * m) as f64 * terms as f64)).sqrt(), terms });
        m *= 2;
    }
    out
}

/// Typical spacing of sample times (ms in, seconds out): the median of the differences.
pub fn median_step(times: &[f64]) -> Option<f64> {
    if times.len() < 2 {
        return None;
    }
    let mut d: Vec<f64> = times.windows(2).map(|w| w[1] - w[0]).collect();
    d.sort_by(|a, b| a.total_cmp(b));
    Some(d[d.len() / 2] / 1000.0)
}

/// Smallest value as Swift's `min()` finds it (a NaN only wins when first).
pub(crate) fn seq_min(values: &[f64]) -> Option<f64> {
    let (&first, rest) = values.split_first()?;
    Some(rest.iter().fold(first, |m, &v| if v < m { v } else { m }))
}

/// Largest value as Swift's `max()` finds it.
pub(crate) fn seq_max(values: &[f64]) -> Option<f64> {
    let (&first, rest) = values.split_first()?;
    Some(rest.iter().fold(first, |m, &v| if m < v { v } else { m }))
}
