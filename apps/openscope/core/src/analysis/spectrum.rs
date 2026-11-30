// Magnitude spectrum of a real signal: Hann window, radix-2 FFT, amplitude
// in dBV (0 dBV = 1 V amplitude sine) per bin.
use std::f64::consts::PI;

/// In-place radix-2 FFT; both slices must have the same power-of-two length.
pub fn fft_in_place(re: &mut [f64], im: &mut [f64]) {
    let n = re.len();
    if n <= 1 || im.len() != n {
        return;
    }
    let mut j = 0;
    for i in 1..n {
        let mut bit = n >> 1;
        while j & bit != 0 {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if i < j {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= n {
        let ang = -2.0 * PI / len as f64;
        let (wr, wi) = (ang.cos(), ang.sin());
        let mut i = 0;
        while i < n {
            let (mut cr, mut ci) = (1.0, 0.0);
            for k in 0..len / 2 {
                let a = i + k;
                let b = a + len / 2;
                let tr = re[b] * cr - im[b] * ci;
                let ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                let nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
            i += len;
        }
        len <<= 1;
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct SpectrumPeak {
    pub hz: f64,
    pub db: f64,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Spectrum {
    /// Width of one bin in Hz.
    pub bin_hz: f64,
    /// dBV per bin, n/2 bins from DC.
    pub db: Vec<f64>,
    /// Highest bin above DC.
    pub peak: SpectrumPeak,
}

impl Spectrum {
    /// `samples_mv`: one channel in millivolts. Uses the largest power of two
    /// that fits; None below 16 samples.
    pub fn new(samples_mv: &[f64], sample_ns: f64) -> Option<Self> {
        let mut n = 1;
        while n * 2 <= samples_mv.len() {
            n *= 2;
        }
        if n < 16 {
            return None;
        }
        let mut re = vec![0.0; n];
        let mut im = vec![0.0; n];
        let mut mean = 0.0;
        for v in &samples_mv[..n] {
            mean += v;
        }
        mean /= n as f64;
        let mut wsum = 0.0;
        for (i, x) in re.iter_mut().enumerate() {
            let w = 0.5 - 0.5 * (2.0 * PI * i as f64 / (n - 1) as f64).cos();
            wsum += w;
            *x = (samples_mv[i] - mean) / 1000.0 * w;
        }
        fft_in_place(&mut re, &mut im);
        let bin_hz = 1e9 / (sample_ns * n as f64);
        let mut db = vec![0.0; n / 2];
        let mut peak = SpectrumPeak { hz: 0.0, db: f64::NEG_INFINITY };
        for k in 0..n / 2 {
            let amp = 2.0 * re[k].hypot(im[k]) / wsum;
            db[k] = 20.0 * amp.max(1e-9).log10();
            if k > 0 && db[k] > peak.db {
                peak = SpectrumPeak { hz: k as f64 * bin_hz, db: db[k] };
            }
        }
        Some(Spectrum { bin_hz, db, peak })
    }
}
