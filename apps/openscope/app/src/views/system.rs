// TODO: port apps/macos/Sources/OpenScope/Views (System section).
use crate::model::Model;
use eframe::egui;

/// What the section keeps between frames (stored in `Model`).
#[derive(Default)]
pub struct SystemState {}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    let _ = model;
    ui.label("System");
}
