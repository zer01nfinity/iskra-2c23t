// Threshold alarms on the multimeter reading: low / high limits in base units
// (V, A, Ω, F, °C) with hysteresis, so a value sitting on a limit does not
// toggle on every reading. Pure: returns events, the view plays sounds.
use super::meter::MeterSample;
use regex::Regex;
use serde::{Deserialize, Serialize};
use std::sync::OnceLock;

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct AlarmConfig {
    pub enabled: bool,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub low: Option<f64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub high: Option<f64>,
    /// Of the larger |limit|.
    pub hysteresis_pct: f64,
    /// Only readings of this base unit are checked ("" = any).
    pub base: String,
}

impl Default for AlarmConfig {
    fn default() -> Self {
        AlarmConfig { enabled: false, low: None, high: None, hysteresis_pct: 1.0, base: String::new() }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub enum AlarmState {
    #[default]
    Ok,
    Low,
    High,
}

impl AlarmState {
    pub fn as_str(self) -> &'static str {
        match self {
            AlarmState::Ok => "ok",
            AlarmState::Low => "low",
            AlarmState::High => "high",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Alarm {
    config: AlarmConfig,
    state: AlarmState,
}

impl Alarm {
    pub fn new(config: AlarmConfig) -> Self {
        Alarm { config, state: AlarmState::Ok }
    }

    pub fn config(&self) -> &AlarmConfig {
        &self.config
    }

    pub fn state(&self) -> AlarmState {
        self.state
    }

    /// Replaces the settings; changing them re-arms the alarm.
    pub fn set_config(&mut self, config: AlarmConfig) {
        self.config = config;
        self.state = AlarmState::Ok;
    }

    /// Edits the settings in place (like the JS `configure(patch)`) and re-arms.
    pub fn configure(&mut self, change: impl FnOnce(&mut AlarmConfig)) {
        change(&mut self.config);
        self.state = AlarmState::Ok;
    }

    /// Returns the new state when it changes, else None.
    pub fn update(&mut self, sample: Option<&MeterSample>) -> Option<AlarmState> {
        self.update_value(sample.map(|s| s.v), sample.map(|s| s.base.as_str()))
    }

    /// `v` None (no reading) or another quantity than `config.base` clears the alarm.
    pub fn update_value(&mut self, v: Option<f64>, base: Option<&str>) -> Option<AlarmState> {
        let c = &self.config;
        let (Some(v), Some(base)) = (v, base) else { return self.set(AlarmState::Ok) };
        if !c.enabled || !(c.base.is_empty() || base == c.base) {
            return self.set(AlarmState::Ok);
        }
        let span = c.low.unwrap_or(0.0).abs().max(c.high.unwrap_or(0.0).abs()).max(1e-12);
        let h = span * c.hysteresis_pct / 100.0;
        let (low, high) = (c.low, c.high);
        match self.state {
            AlarmState::High => match high {
                Some(high) if v >= high - h => None,
                _ => self.set(if low.is_some_and(|l| v < l) { AlarmState::Low } else { AlarmState::Ok }),
            },
            AlarmState::Low => match low {
                Some(low) if v <= low + h => None,
                _ => self.set(if high.is_some_and(|hi| v > hi) { AlarmState::High } else { AlarmState::Ok }),
            },
            AlarmState::Ok => {
                if high.is_some_and(|hi| v > hi) {
                    return self.set(AlarmState::High);
                }
                if low.is_some_and(|l| v < l) {
                    return self.set(AlarmState::Low);
                }
                None
            }
        }
    }

    fn set(&mut self, s: AlarmState) -> Option<AlarmState> {
        if s == self.state {
            return None;
        }
        self.state = s;
        Some(s)
    }
}

/// "4.7k", "10m", "1.5", "2,5", "2M" -> number (SI prefixes, µ/u for micro;
/// case matters: m milli, M mega). For the alarm limit fields.
pub fn parse_si(text: Option<&str>) -> Option<f64> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"^\s*(-?[0-9]+(?:[.,][0-9]+)?)\s*([pnuµmkMG]?)\s*$").unwrap());
    let m = re.captures(text.unwrap_or(""))?;
    let f = match &m[2] {
        "p" => 1e-12,
        "n" => 1e-9,
        "u" | "µ" => 1e-6,
        "m" => 1e-3,
        "" => 1.0,
        "k" => 1e3,
        "M" => 1e6,
        "G" => 1e9,
        _ => return None,
    };
    let v: f64 = m[1].replace(',', ".").parse().ok()?;
    Some(v * f)
}
