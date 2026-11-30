// Power from a capture: CH1 = voltage (through a ×1 / ×10 probe), CH2 =
// current as a voltage (shunt or clamp, `amps_per_volt`). Averages are taken
// over whole periods of the voltage when it is periodic.
use super::statistics::{seq_max, seq_min};

#[derive(Debug, Clone, PartialEq)]
pub struct PowerAnalysis {
    /// Instantaneous power per sample, W.
    pub p: Vec<f64>,
    pub p_avg: f64,
    /// Largest |p| (with its sign).
    pub p_peak: f64,
    pub v_rms: f64,
    pub i_rms: f64,
    /// S = Vrms · Irms, VA.
    pub apparent: f64,
    /// Q = sqrt(S² - P²), var.
    pub reactive: f64,
    /// Power factor P / S; None without current.
    pub pf: Option<f64>,
    /// Whole periods averaged over (0: the whole capture).
    pub periods: usize,
    pub freq_hz: Option<f64>,
    /// p_avg over the whole capture, J.
    pub energy_j: f64,
    pub duration_s: f64,
}

/// Rising crossings of the mid level with 5 % hysteresis (sample indices).
fn rising_crossings(v: &[f64]) -> Vec<usize> {
    let (Some(lo), Some(hi)) = (seq_min(v), seq_max(v)) else { return Vec::new() };
    let mid = (lo + hi) / 2.0;
    let h = (hi - lo) * 0.05;
    let mut out = Vec::new();
    let mut armed = v[0] < mid - h;
    for (i, &x) in v.iter().enumerate().skip(1) {
        if armed && x >= mid {
            out.push(i);
            armed = false;
        } else if !armed && x < mid - h {
            armed = true;
        }
    }
    if hi - lo > 0.0 {
        out
    } else {
        Vec::new()
    }
}

impl PowerAnalysis {
    /// `ch1_mv` / `ch2_mv`: millivolts at the channel inputs; `probe` 1 or 10,
    /// `amps_per_volt` 1 for a direct reading. None below two samples.
    pub fn new(ch1_mv: &[f64], ch2_mv: &[f64], sample_ns: f64, probe: f64, amps_per_volt: f64) -> Option<Self> {
        let n = ch1_mv.len().min(ch2_mv.len());
        if n < 2 {
            return None;
        }
        let v: Vec<f64> = ch1_mv[..n].iter().map(|x| x / 1000.0 * probe).collect();
        let i: Vec<f64> = ch2_mv[..n].iter().map(|x| x / 1000.0 * amps_per_volt).collect();
        let p: Vec<f64> = v.iter().zip(&i).map(|(a, b)| a * b).collect();
        let rises = rising_crossings(&v);
        let whole = rises.len() >= 2;
        let a = if whole { rises[0] } else { 0 };
        let b = if whole { rises[rises.len() - 1] } else { n };
        let (mut sp, mut sv2, mut si2) = (0.0, 0.0, 0.0);
        for k in a..b {
            sp += p[k];
            sv2 += v[k] * v[k];
            si2 += i[k] * i[k];
        }
        let mut peak = 0.0_f64;
        for &x in &p {
            if x.abs() > peak.abs() {
                peak = x;
            }
        }
        let m = (b - a) as f64;
        let avg = sp / m;
        let dt = sample_ns / 1e9;
        let v_rms = (sv2 / m).sqrt();
        let i_rms = (si2 / m).sqrt();
        let s = v_rms * i_rms;
        Some(PowerAnalysis {
            p,
            p_avg: avg,
            p_peak: peak,
            v_rms,
            i_rms,
            apparent: s,
            reactive: (s * s - avg * avg).max(0.0).sqrt(),
            pf: (s > 0.0).then(|| avg / s),
            periods: if whole { rises.len() - 1 } else { 0 },
            freq_hz: whole.then(|| (rises.len() - 1) as f64 / (m * dt)),
            energy_j: avg * n as f64 * dt, // over the whole capture
            duration_s: n as f64 * dt,
        })
    }
}
