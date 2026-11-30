// TODO: port apps/macos/Sources/OpenScope/Views (Generator section).
use crate::model::Model;
use eframe::egui;

/// What the section keeps between frames (stored in `Model`).
#[derive(Default)]
pub struct GeneratorState {}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    let _ = model;
    ui.label("Generator");
}
