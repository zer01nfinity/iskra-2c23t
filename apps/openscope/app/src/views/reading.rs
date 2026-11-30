// The big reading: value, unit, title and tone, shared by the multimeter
// section and the tray widget.
use crate::theme;
use eframe::egui::Color32;
pub use openscope_core::analysis::meter::{describe_reading as describe, MeterAux, MeterTone};
use openscope_core::protocol::replies::MeterReading;

/// The line under the value: dBV/dBu, diode class, live wire, overload.
pub fn aux_text(aux: Option<&MeterAux>) -> Option<String> {
    match aux? {
        MeterAux::Db { dbv, dbu } => Some(format!("{dbv:.2} dBV   {dbu:.2} dBu")),
        a => Some(crate::i18n::key_text(a.key())),
    }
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
