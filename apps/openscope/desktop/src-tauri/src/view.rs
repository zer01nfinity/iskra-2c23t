// What the backend tells the UI: the session state and readings as JSON
// shapes the Vue side renders directly (camelCase keys).
use openscope_core::analysis::meter::{describe_reading, MeterAux};
use openscope_core::protocol::replies::{MeterReading, SystemInfo};
use openscope_core::session::{ConnState, SessionState};
use openscope_core::snapshot::unix_ms;
use serde::Serialize;
use std::time::SystemTime;

#[derive(Debug, Clone, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct IdnView {
    pub model: String,
    pub hw: String,
    pub version: String,
}

#[derive(Debug, Clone, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct CapsView {
    pub meas_all: bool,
    pub bootloader: bool,
    pub raw_and_sys: bool,
    pub u8: bool,
    pub u9: bool,
}

/// The connection and the meter, sent as the "state" event on every change.
#[derive(Debug, Clone, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct StateView {
    /// "off" | "connecting" | "on"
    pub state: &'static str,
    pub demo: bool,
    pub idn: Option<IdnView>,
    pub caps: CapsView,
    pub screen: String,
    pub system: Option<SystemInfo>,
    pub streaming: bool,
    pub port: String,
    pub last_error: Option<String>,
    pub rate: f64,
}

impl StateView {
    pub fn from(s: &SessionState) -> StateView {
        StateView {
            state: match s.state {
                ConnState::Off => "off",
                ConnState::Connecting => "connecting",
                ConnState::On => "on",
            },
            demo: s.demo,
            idn: s.idn.as_ref().map(|i| IdnView {
                model: i.model.clone(),
                hw: i.hw.clone(),
                version: i.version.clone(),
            }),
            caps: CapsView {
                meas_all: s.caps.meas_all,
                bootloader: s.caps.bootloader,
                raw_and_sys: s.caps.raw_and_sys,
                u8: s.caps.u8,
                u9: s.caps.u9,
            },
            screen: s.screen.clone(),
            system: s.system.clone(),
            streaming: s.streaming,
            port: s.port_path.clone(),
            last_error: s.last_error.clone(),
            rate: (s.rate * 10.0).round() / 10.0,
        }
    }
}

/// What the meter view draws for a reading (title, big value, unit, the line
/// under it, an alert, the colour). Texts that need translating are keys.
#[derive(Debug, Clone, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct DisplayView {
    pub title: String,
    pub text: String,
    pub unit: String,
    /// i18n key of the line under the value, or "db" with `dbv`/`dbu`.
    pub aux: Option<String>,
    pub dbv: Option<f64>,
    pub dbu: Option<f64>,
    /// i18n key of the alert ("notDmm", "hvDanger", ...).
    pub alert: Option<String>,
    /// "warn" | "danger"
    pub alert_level: Option<&'static str>,
    /// "" | "ok" | "warn" | "danger" | "held"
    pub tone: &'static str,
}

#[derive(Debug, Clone, Serialize, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct ReadingView {
    pub reading: MeterReading,
    pub display: DisplayView,
    /// Milliseconds since 1970.
    pub t: i64,
    /// Value in base units, if numeric.
    pub v: Option<f64>,
    pub base: String,
}

impl ReadingView {
    pub fn from(r: &MeterReading, t: SystemTime) -> ReadingView {
        let d = describe_reading(r);
        let (dbv, dbu) = match d.aux {
            Some(MeterAux::Db { dbv, dbu }) => (Some(dbv), Some(dbu)),
            _ => (None, None),
        };
        ReadingView {
            display: DisplayView {
                title: d.title.clone(),
                text: d.text.clone(),
                unit: d.unit.clone(),
                aux: d.aux.as_ref().map(|a| a.key().to_string()),
                dbv,
                dbu,
                alert: d.alert.map(|a| a.key.as_str().to_string()),
                alert_level: d.alert.map(|a| a.level.as_str()),
                tone: d.tone.as_str(),
            },
            v: r.base_value(),
            base: r.base_unit(),
            reading: r.clone(),
            t: unix_ms(t),
        }
    }
}
