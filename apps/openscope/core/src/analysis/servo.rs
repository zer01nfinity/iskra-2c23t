// Servo tester on the generator's square wave. The firmware takes the duty
// cycle in whole percent, which at 50 Hz is a 0.2 ms step; trimming the frame
// rate as well (servos accept 40..60 Hz) gets the pulse within a few µs.
use super::js_format;

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct ServoSettings {
    pub freq_hz: i64,
    /// Whole percent.
    pub duty: i64,
    /// The pulse that is produced, ms.
    pub pulse_ms: f64,
    /// |produced - wanted|, µs.
    pub error_us: f64,
}

pub const MIN_MS: f64 = 0.5;
pub const MAX_MS: f64 = 2.5;
pub const CENTER_MS: f64 = 1.5;

/// Generator frequency and duty for a pulse width (clamped to 0.5..2.5 ms),
/// between 40 and 60 Hz, preferring 50 Hz.
pub fn settings(pulse_ms: f64) -> Option<ServoSettings> {
    settings_in(pulse_ms, 40, 60, 50)
}

/// `settings` with another frame-rate range. None only when no whole-percent
/// duty fits between `min_hz` and `max_hz`.
pub fn settings_in(pulse_ms: f64, min_hz: i64, max_hz: i64, prefer_hz: i64) -> Option<ServoSettings> {
    let p = MIN_MS.max(MAX_MS.min(pulse_ms));
    let mut best: Option<(ServoSettings, f64)> = None;
    for duty in 1..=15 {
        // pulse = duty/100 · 1000/f ms  ->  f = 10·duty / pulse
        let f = js_format::round(10.0 * duty as f64 / p) as i64;
        if f < min_hz || f > max_hz {
            continue;
        }
        let got = 10.0 * duty as f64 / f as f64;
        let err = (got - p).abs() * 1000.0;
        let score = err + (f - prefer_hz).abs() as f64 * 0.05; // ties: closest to 50 Hz
        if best.as_ref().is_none_or(|b| score < b.1) {
            best = Some((ServoSettings { freq_hz: f, duty, pulse_ms: got, error_us: err }, score));
        }
    }
    best.map(|b| b.0)
}

/// Back-and-forth sweep position (ms) at `t` seconds: 1..2 ms over 4 s.
pub fn sweep_pulse(t: f64) -> f64 {
    sweep_pulse_with(t, 4.0, 1.0, 2.0)
}

/// Back-and-forth sweep between `lo` and `hi` ms with a period of `period_s`.
pub fn sweep_pulse_with(t: f64, period_s: f64, lo: f64, hi: f64) -> f64 {
    let phase = (t % period_s) / period_s;
    let tri = if phase < 0.5 { phase * 2.0 } else { 2.0 - phase * 2.0 };
    lo + (hi - lo) * tri
}
