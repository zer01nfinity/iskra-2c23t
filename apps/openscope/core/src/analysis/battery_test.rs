// Battery discharge test from the reading stream.
//   current mode: the meter measures the discharge current (A / mA range);
//                 Wh uses the nominal cell voltage.
//   load mode:    the meter measures the cell voltage across a known load
//                 resistor; I = V / R, P = V² / R, and the test stops at the
//                 cut-off voltage.
// Charge and energy are integrated with trapezoids on the sample times; a gap
// longer than `max_gap_s` (cable out, meter off) is not bridged.
use super::js_format;
use super::meter::MeterSample;
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
pub enum BatteryMode {
    #[default]
    Load,
    Current,
}

impl BatteryMode {
    pub const ALL: [BatteryMode; 2] = [BatteryMode::Load, BatteryMode::Current];

    pub fn as_str(self) -> &'static str {
        match self {
            BatteryMode::Load => "load",
            BatteryMode::Current => "current",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct BatteryConfig {
    pub mode: BatteryMode,
    pub load_ohm: f64,
    pub nominal_v: f64,
    pub cutoff_v: f64,
    pub max_gap_s: f64,
    /// Readings at or below the cut-off needed in a row to stop.
    pub confirm: usize,
}

impl Default for BatteryConfig {
    fn default() -> Self {
        BatteryConfig {
            mode: BatteryMode::Load,
            load_ohm: 10.0,
            nominal_v: 3.7,
            cutoff_v: 3.0,
            max_gap_s: 10.0,
            confirm: 3,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct BatteryRow {
    /// ms
    pub t: f64,
    pub volts: f64,
    pub amps: f64,
    pub watts: f64,
    /// Totals so far.
    pub m_ah: f64,
    pub wh: f64,
}

#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum BatteryError {
    #[error("load resistance must be > 0")]
    BadLoad,
}

/// Why a test ended.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum BatteryEnd {
    Stopped,
    Cutoff,
}

impl BatteryEnd {
    pub fn as_str(self) -> &'static str {
        match self {
            BatteryEnd::Stopped => "stopped",
            BatteryEnd::Cutoff => "cutoff",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct BatteryTest {
    config: BatteryConfig,
    active: bool,
    done: Option<BatteryEnd>,
    start: Option<f64>,
    last: Option<BatteryRow>,
    m_ah: f64,
    wh: f64,
    rows: VecDeque<BatteryRow>,
    skipped: usize,
    below_count: usize,
    min_v: Option<f64>,
}

impl BatteryTest {
    pub const MAX_ROWS: usize = 1_000_000;

    pub fn new(config: BatteryConfig) -> Self {
        BatteryTest { config, ..Default::default() }
    }

    pub fn config(&self) -> &BatteryConfig {
        &self.config
    }

    pub fn active(&self) -> bool {
        self.active
    }

    /// Why the last test ended; None while running or before the first one.
    pub fn done(&self) -> Option<BatteryEnd> {
        self.done
    }

    /// Start time, ms.
    pub fn start(&self) -> Option<f64> {
        self.start
    }

    pub fn last(&self) -> Option<&BatteryRow> {
        self.last.as_ref()
    }

    /// Charge so far, mAh.
    pub fn m_ah(&self) -> f64 {
        self.m_ah
    }

    /// Energy so far, Wh.
    pub fn wh(&self) -> f64 {
        self.wh
    }

    pub fn rows(&self) -> &VecDeque<BatteryRow> {
        &self.rows
    }

    /// Readings of another quantity (ignored).
    pub fn skipped(&self) -> usize {
        self.skipped
    }

    pub fn below_count(&self) -> usize {
        self.below_count
    }

    pub fn min_v(&self) -> Option<f64> {
        self.min_v
    }

    pub fn reset(&mut self) {
        *self = BatteryTest::new(self.config.clone());
    }

    /// Changes the settings; refused (false) while a test runs.
    pub fn configure(&mut self, config: BatteryConfig) -> bool {
        if self.active {
            return false;
        }
        self.config = config;
        true
    }

    /// Edits the settings in place (like the JS `configure(patch)`); refused while running.
    pub fn configure_with(&mut self, change: impl FnOnce(&mut BatteryConfig)) -> bool {
        let mut c = self.config.clone();
        change(&mut c);
        self.configure(c)
    }

    /// `now` in ms.
    pub fn begin(&mut self, now: f64) -> Result<(), BatteryError> {
        if self.config.mode == BatteryMode::Load && (self.config.load_ohm <= 0.0 || self.config.load_ohm.is_nan()) {
            return Err(BatteryError::BadLoad);
        }
        self.reset();
        self.active = true;
        self.start = Some(now);
        Ok(())
    }

    pub fn stop(&mut self, reason: BatteryEnd) {
        if !self.active {
            return;
        }
        self.active = false;
        self.done = Some(reason);
    }

    /// Adds a reading (`t` ms, `v` in base units). Returns `Cutoff` when the
    /// test just ended at the cut-off voltage.
    pub fn add(&mut self, t: f64, v: f64, base: &str) -> Option<BatteryEnd> {
        if !self.active {
            return None;
        }
        let c = self.config.clone();
        let (volts, amps) = if c.mode == BatteryMode::Current {
            if base != "A" {
                self.skipped += 1;
                return None;
            }
            (c.nominal_v, v.abs())
        } else {
            if base != "V" {
                self.skipped += 1;
                return None;
            }
            (v, v / c.load_ohm)
        };
        let watts = volts * amps;
        if let Some(prev) = self.last {
            let dt = (t - prev.t) / 1000.0;
            if dt > 0.0 && dt <= c.max_gap_s {
                self.m_ah += (prev.amps + amps) / 2.0 * dt * 1000.0 / 3600.0;
                self.wh += (prev.watts + watts) / 2.0 * dt / 3600.0;
            }
        }
        let row = BatteryRow { t, volts, amps, watts, m_ah: self.m_ah, wh: self.wh };
        self.last = Some(row);
        self.rows.push_back(row);
        if self.rows.len() > Self::MAX_ROWS {
            self.rows.pop_front();
        }
        if c.mode == BatteryMode::Load {
            self.min_v = Some(self.min_v.map_or(volts, |m| m.min(volts)));
            self.below_count = if volts <= c.cutoff_v { self.below_count + 1 } else { 0 };
            if self.below_count >= c.confirm {
                self.stop(BatteryEnd::Cutoff);
                return Some(BatteryEnd::Cutoff);
            }
        }
        None
    }

    pub fn add_sample(&mut self, sample: Option<&MeterSample>) -> Option<BatteryEnd> {
        let s = sample?;
        self.add(s.t, s.v, &s.base)
    }

    /// Seconds since the start (up to the last reading once stopped).
    pub fn elapsed_s(&self, now: f64) -> f64 {
        let Some(start) = self.start else { return 0.0 };
        let end = if self.active { now } else { self.last.map_or(start, |r| r.t) };
        ((end - start) / 1000.0).max(0.0)
    }

    /// time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh
    pub fn csv(&self) -> String {
        let mut out = String::from("time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh\n");
        let t0 = self.start.unwrap_or(0.0);
        for r in &self.rows {
            let cells = [
                js_format::iso_timestamp_ms(r.t),
                js_format::fixed((r.t - t0) / 1000.0, 1),
                js_format::fixed(r.volts, 4),
                js_format::fixed(r.amps, 5),
                js_format::fixed(r.watts, 5),
                js_format::fixed(r.m_ah, 3),
                js_format::fixed(r.wh, 5),
            ];
            out.push_str(&cells.join(","));
            out.push('\n');
        }
        out
    }

    /// 3723.9 -> "01:02:03"
    pub fn hms(seconds: f64) -> String {
        let s = if seconds.is_finite() { seconds.clamp(-1e15, 1e15).floor() as i64 } else { 0 };
        format!("{:02}:{:02}:{:02}", s / 3600, (s % 3600) / 60, s % 60)
    }
}
