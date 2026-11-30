// What to show for a reading: big value, unit, the line below it and alerts.
// Pure: returns i18n keys (`key`), the views translate them.
use crate::protocol::replies::MeterReading;
use crate::protocol::units;
use serde::{Deserialize, Serialize};

/// Short titles of the meter modes, as on the scope's screen (MODE_TITLE).
pub const METER_MODE_TITLES: [(&str, &str); 13] = [
    ("AUTO", "AUTO"),
    ("DCV", "DC V"),
    ("ACV", "AC V"),
    ("RES", "Ω"),
    ("DIODE", "DIODE"),
    ("CAP", "CAP"),
    ("LIVE", "LIVE"),
    ("CONT", "CONT"),
    ("TEMP", "TEMP"),
    ("AC10A", "AC 10A"),
    ("DC10A", "DC 10A"),
    ("ACMA", "AC mA"),
    ("DCMA", "DC mA"),
];

/// Title of a meter mode ("AC10A" -> "AC 10A"), None for an unknown mode.
pub fn meter_mode_title(mode: &str) -> Option<&'static str> {
    METER_MODE_TITLES.iter().find(|(m, _)| *m == mode).map(|(_, t)| *t)
}

/// What a diode-mode voltage says about the part (thresholds of src/meter.c).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum DiodeClass {
    Short,
    Schottky,
    Silicon,
    Double,
    Led,
    High,
    Open,
}

impl DiodeClass {
    pub const ALL: [DiodeClass; 7] = [
        DiodeClass::Short,
        DiodeClass::Schottky,
        DiodeClass::Silicon,
        DiodeClass::Double,
        DiodeClass::Led,
        DiodeClass::High,
        DiodeClass::Open,
    ];

    /// Same thresholds as src/meter.c (mV upper bounds).
    const LIMITS: [(f64, DiodeClass); 5] = [
        (100.0, DiodeClass::Short),
        (450.0, DiodeClass::Schottky),
        (950.0, DiodeClass::Silicon),
        (1400.0, DiodeClass::Double),
        (3600.0, DiodeClass::Led),
    ];

    pub fn from_volts(volts: f64) -> Self {
        let mv = volts.abs() * 1000.0;
        Self::LIMITS.iter().find(|(lim, _)| mv < *lim).map_or(DiodeClass::High, |(_, c)| *c)
    }

    /// i18n key.
    pub fn key(self) -> &'static str {
        match self {
            DiodeClass::Short => "d_short",
            DiodeClass::Schottky => "d_schottky",
            DiodeClass::Silicon => "d_si",
            DiodeClass::Double => "d_double",
            DiodeClass::Led => "d_led",
            DiodeClass::High => "d_high",
            DiodeClass::Open => "d_open",
        }
    }
}

/// The line under the value.
#[derive(Debug, Clone, Copy, PartialEq)]
pub enum MeterAux {
    /// AC voltage in dBV (re 1 V) and dBu (re 0.7746 V).
    Db {
        dbv: f64,
        dbu: f64,
    },
    Diode(DiodeClass),
    /// Live-wire probe: a phase conductor was found (or not).
    Live(bool),
    /// "OPEN" outside diode mode.
    Overload,
    /// "OL".
    BeyondRange,
}

impl MeterAux {
    /// i18n key ("db", "d_si", "live_yes", ...).
    pub fn key(&self) -> &'static str {
        match self {
            MeterAux::Db { .. } => "db",
            MeterAux::Diode(c) => c.key(),
            MeterAux::Live(true) => "live_yes",
            MeterAux::Live(false) => "live_no",
            MeterAux::Overload => "overload",
            MeterAux::BeyondRange => "beyondRange",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum AlertLevel {
    Warn,
    Danger,
}

impl AlertLevel {
    pub fn as_str(self) -> &'static str {
        match self {
            AlertLevel::Warn => "warn",
            AlertLevel::Danger => "danger",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum MeterAlertKey {
    NotDmm,
    LiveYes,
    HvDanger,
    HvWarn,
}

impl MeterAlertKey {
    /// i18n key.
    pub fn as_str(self) -> &'static str {
        match self {
            MeterAlertKey::NotDmm => "notDmm",
            MeterAlertKey::LiveYes => "live_yes",
            MeterAlertKey::HvDanger => "hvDanger",
            MeterAlertKey::HvWarn => "hvWarn",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct MeterAlert {
    pub key: MeterAlertKey,
    pub level: AlertLevel,
}

/// Colour of the big value.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub enum MeterTone {
    #[default]
    Plain,
    Ok,
    Warn,
    Danger,
    Held,
}

impl MeterTone {
    pub fn as_str(self) -> &'static str {
        match self {
            MeterTone::Plain => "",
            MeterTone::Ok => "ok",
            MeterTone::Warn => "warn",
            MeterTone::Danger => "danger",
            MeterTone::Held => "held",
        }
    }
}

/// Everything the meter view draws for one reading.
#[derive(Debug, Clone, PartialEq)]
pub struct MeterDisplay {
    pub title: String,
    pub text: String,
    pub unit: String,
    pub aux: Option<MeterAux>,
    pub alert: Option<MeterAlert>,
    pub tone: MeterTone,
}

impl MeterDisplay {
    /// A display with only a title: "----", no unit, no aux line.
    pub fn titled(title: &str) -> Self {
        MeterDisplay {
            title: title.to_string(),
            text: "----".into(),
            unit: String::new(),
            aux: None,
            alert: None,
            tone: MeterTone::Plain,
        }
    }

    /// Title, value text, unit, aux line, alert and tone for a reading.
    pub fn from_reading(r: &MeterReading) -> Self {
        let title = meter_mode_title(&r.mode).unwrap_or(if r.mode.is_empty() { "—" } else { &r.mode });
        let mut out = Self::titled(title);
        if !r.dmm {
            out.alert = Some(MeterAlert { key: MeterAlertKey::NotDmm, level: AlertLevel::Warn });
            return out;
        }
        let numeric = units::is_numeric(&r.value);
        let info = units::info(&r.unit);
        let v = if numeric { units::to_base(&r.value, &r.unit) } else { None };
        out.text = if r.value.is_empty() { "----".into() } else { r.value.clone() };
        out.unit = if numeric { info.text.clone() } else { String::new() };

        if r.mode == "LIVE" {
            let live = !r.value.is_empty() && r.value != "L1UE";
            out.text = if live { "LIVE" } else { "----" }.into();
            out.aux = Some(MeterAux::Live(live));
            if live {
                out.alert = Some(MeterAlert { key: MeterAlertKey::LiveYes, level: AlertLevel::Danger });
                out.tone = MeterTone::Danger;
            }
            return out;
        }
        if r.value == "OPEN" || r.value == "OL" {
            out.aux = Some(if r.mode == "DIODE" {
                MeterAux::Diode(DiodeClass::Open)
            } else if r.value == "OL" {
                MeterAux::BeyondRange
            } else {
                MeterAux::Overload
            });
            out.tone = if r.mode == "DIODE" { MeterTone::Plain } else { MeterTone::Warn };
            return out;
        }
        let Some(v) = v else { return out };

        if r.mode == "ACV" && info.base == "V" && v > 0.0 {
            out.aux = Some(MeterAux::Db { dbv: 20.0 * v.log10(), dbu: 20.0 * (v / 0.7746).log10() });
        }
        if r.mode == "DIODE" && info.base == "V" {
            let cls = DiodeClass::from_volts(v);
            out.aux = Some(MeterAux::Diode(cls));
            if cls == DiodeClass::Short {
                out.tone = MeterTone::Ok;
            }
        }
        if r.mode == "DIODE" && info.base == "Ω" && v <= 50.0 {
            out.aux = Some(MeterAux::Diode(DiodeClass::Short));
            out.tone = MeterTone::Ok;
        }
        match hazard_of(r, &info.base, Some(v)) {
            2 => {
                out.alert = Some(MeterAlert { key: MeterAlertKey::HvDanger, level: AlertLevel::Danger });
                out.tone = MeterTone::Danger;
            }
            1 => out.alert = Some(MeterAlert { key: MeterAlertKey::HvWarn, level: AlertLevel::Warn }),
            _ => {}
        }
        if r.flags.hold && out.tone == MeterTone::Plain {
            out.tone = MeterTone::Held;
        }
        out
    }
}

/// Title, value text, unit, aux line, alert and tone for a reading.
pub fn describe_reading(r: &MeterReading) -> MeterDisplay {
    MeterDisplay::from_reading(r)
}

/// Local fallback for firmware without the W/D flags.
fn hazard_of(r: &MeterReading, base: &str, v: Option<f64>) -> i64 {
    if r.flags.hazard != 0 {
        return r.flags.hazard;
    }
    let Some(v) = v.filter(|_| base == "V" && !r.flags.rel) else { return 0 };
    let a = v.abs();
    if (r.mode == "DCV" && a >= 60.0) || (r.mode != "DCV" && a >= 30.0) {
        return 2;
    }
    i64::from(a >= 30.0)
}

/// One numeric reading for the trend, the recorder, alarms and the battery
/// test. `t` is in milliseconds since 1970 (or any monotonic millisecond clock).
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct MeterSample {
    pub t: f64,
    /// Value in base units.
    pub v: f64,
    /// V, A, Ω, F, °C
    pub base: String,
    /// The value as the meter showed it ("4.700").
    #[serde(default)]
    pub raw: String,
    /// Display unit of `raw` ("kΩ").
    #[serde(default)]
    pub unit: String,
    #[serde(default)]
    pub mode: String,
    #[serde(default)]
    pub rel: bool,
    /// Recorder marker text, written into the CSV "note" column.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub note: Option<String>,
}

impl MeterSample {
    /// A bare sample (no display text, mode or flags).
    pub fn new(t: f64, v: f64, base: &str) -> Self {
        MeterSample {
            t,
            v,
            base: base.to_string(),
            raw: String::new(),
            unit: String::new(),
            mode: String::new(),
            rel: false,
            note: None,
        }
    }

    /// A sample, or None when the reading is not a live number (held values
    /// are not new samples).
    pub fn from_reading(r: &MeterReading, t: f64) -> Option<Self> {
        if !r.dmm || r.flags.hold {
            return None;
        }
        let v = units::to_base(&r.value, &r.unit)?;
        let info = units::info(&r.unit);
        Some(MeterSample {
            t,
            v,
            base: info.base,
            raw: r.value.clone(),
            unit: info.text,
            mode: r.mode.clone(),
            rel: r.flags.rel,
            note: None,
        })
    }
}
