// Waveform measurements on one channel (millivolts, uniform sample period).

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct WaveMeasurements {
    pub min: f64,
    pub max: f64,
    pub vpp: f64,
    pub mean: f64,
    pub rms: f64,
    /// None unless at least two rising edges were found.
    pub freq_hz: Option<f64>,
    /// Percent of samples above the mid level; None like `freq_hz`.
    pub duty: Option<f64>,
}

impl WaveMeasurements {
    /// Min, max, Vpp, mean, RMS and, for a periodic signal, frequency and duty
    /// cycle. None for an empty capture.
    pub fn new(samples: &[f64], sample_ns: f64) -> Option<Self> {
        let n = samples.len();
        if n == 0 {
            return None;
        }
        let mut lo = f64::INFINITY;
        let mut hi = f64::NEG_INFINITY;
        let (mut sum, mut sq) = (0.0, 0.0);
        for &v in samples {
            if v < lo {
                lo = v;
            }
            if v > hi {
                hi = v;
            }
            sum += v;
            sq += v * v;
        }
        let mut out = WaveMeasurements {
            min: lo,
            max: hi,
            vpp: hi - lo,
            mean: sum / n as f64,
            rms: (sq / n as f64).sqrt(),
            freq_hz: None,
            duty: None,
        };
        if out.vpp <= 0.0 || out.vpp.is_nan() {
            return Some(out);
        }
        // Rising crossings of the mid level with 10 % hysteresis.
        let mid = (hi + lo) / 2.0;
        let hyst = out.vpp * 0.1;
        let mut armed = samples[0] < mid - hyst;
        let mut rises: Vec<f64> = Vec::new();
        let mut high = 0;
        for (i, &v) in samples.iter().enumerate() {
            if v > mid {
                high += 1;
            }
            if armed && v >= mid + hyst {
                // interpolate where the signal crossed `mid`
                let mut j = i;
                while j > 0 && samples[j - 1] >= mid {
                    j -= 1;
                }
                let a = samples[j.saturating_sub(1)];
                let b = samples[j];
                rises.push(j as f64 - 1.0 + if b != a { (mid - a) / (b - a) } else { 0.5 });
                armed = false;
            } else if !armed && v <= mid - hyst {
                armed = true;
            }
        }
        if rises.len() >= 2 {
            let period = (rises[rises.len() - 1] - rises[0]) / (rises.len() - 1) as f64;
            out.freq_hz = Some(1e9 / (period * sample_ns));
            out.duty = Some(high as f64 / n as f64 * 100.0);
        }
        Some(out)
    }
}
