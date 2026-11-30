// The big reading: value, unit, title and tone, shared by the multimeter
// section and the tray widget.
// TEMP: local stand-in for openscope_core::analysis::meter until it lands.
use crate::theme;
use eframe::egui::Color32;
use openscope_core::protocol::replies::MeterReading;
use openscope_core::protocol::units;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum MeterTone {
    Plain,
    Ok,
    Warn,
    Danger,
    Held,
}

#[derive(Debug, Clone)]
pub struct MeterDisplay {
    pub title: String,
    pub text: String,
    pub unit: String,
    pub tone: MeterTone,
}

pub fn mode_title(mode: &str) -> String {
    match mode {
        "DCV" => "DC V",
        "ACV" => "AC V",
        "RES" => "Ω",
        "AC10A" => "AC 10A",
        "DC10A" => "DC 10A",
        "ACMA" => "AC mA",
        "DCMA" => "DC mA",
        "" => "—",
        m => m,
    }
    .to_string()
}

pub fn describe(r: &MeterReading) -> MeterDisplay {
    let mut out =
        MeterDisplay { title: mode_title(&r.mode), text: "----".into(), unit: String::new(), tone: MeterTone::Plain };
    if !r.dmm {
        return out;
    }
    let numeric = units::is_numeric(&r.value);
    out.text = if r.value.is_empty() { "----".into() } else { r.value.clone() };
    out.unit = if numeric { units::info(&r.unit).text } else { String::new() };
    if r.flags.hazard == 2 {
        out.tone = MeterTone::Danger;
    }
    if r.flags.hold && out.tone == MeterTone::Plain {
        out.tone = MeterTone::Held;
    }
    out
}

pub fn tone_color(tone: Option<MeterTone>, normal: Color32, weak: Color32) -> Color32 {
    match tone {
        Some(MeterTone::Danger) => theme::RED,
        Some(MeterTone::Warn) => theme::YELLOW,
        Some(MeterTone::Held) => weak,
        Some(MeterTone::Ok) => theme::GREEN,
        _ => normal,
    }
}

/// "HOLD REL LOCK" for the flags that are on.
pub fn flags_text(r: &MeterReading) -> String {
    let f = &r.flags;
    [(f.hold, "HOLD"), (f.rel, "REL"), (f.lock, "LOCK")]
        .iter()
        .filter(|(on, _)| *on)
        .map(|(_, t)| *t)
        .collect::<Vec<_>>()
        .join(" ")
}
