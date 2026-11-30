// The main window: sections in a sidebar (with the device line and the demo
// switch at its foot), a toolbar with the connection and the language, and
// the open section.
pub mod dmm;
pub mod dmm_extras;
pub mod generator;
pub mod panel;
pub mod reading;
pub mod scope;
pub mod system;
pub mod tests;
pub mod widget;

use crate::app::message_bar;
use crate::model::{Model, Section};
use crate::theme;
use crate::{i18n, l};
use eframe::egui::{self, Align, Layout, RichText};

pub fn main_ui(ui: &mut egui::Ui, model: &mut Model) {
    let ctx = ui.ctx().clone();
    // ⌘1…⌘6 / Ctrl+1…6
    for (i, s) in Section::ALL.into_iter().enumerate() {
        let key = egui::Key::from_name(&(i + 1).to_string()).unwrap();
        if ctx.input_mut(|inp| inp.consume_key(egui::Modifiers::COMMAND, key)) {
            model.set_section(s);
        }
    }
    egui::Panel::left("sections").resizable(false).exact_size(200.0).show(ui, |ui| sidebar(ui, model));
    egui::Panel::top("toolbar").show(ui, |ui| toolbar(ui, model));
    egui::CentralPanel::default().show(ui, |ui| {
        egui::ScrollArea::vertical().auto_shrink([false, false]).show(ui, |ui| match model.section() {
            Section::Dmm => dmm::ui(ui, model),
            Section::Scope => scope::ui(ui, model),
            Section::Gen => generator::ui(ui, model),
            Section::Panel => panel::ui(ui, model),
            Section::Tests => tests::ui(ui, model),
            Section::System => system::ui(ui, model),
        });
        message_bar(ui, model);
    });
}

fn sidebar(ui: &mut egui::Ui, model: &mut Model) {
    ui.add_space(10.0);
    ui.with_layout(Layout::top_down_justified(Align::Min), |ui| {
        ui.spacing_mut().button_padding = egui::vec2(10.0, 7.0);
        for s in Section::ALL {
            let on = model.section() == s;
            let text = RichText::new(format!("{}   {}", s.icon(), s.title())).size(14.0);
            if ui.add(egui::Button::selectable(on, text)).clicked() {
                model.set_section(s);
            }
        }
    });
    ui.with_layout(Layout::bottom_up(Align::Min), |ui| {
        ui.add_space(8.0);
        let mut demo = model.settings.demo;
        if ui.checkbox(&mut demo, l!("Демо-прилад", "Demo meter")).changed() {
            model.set_demo(demo);
        }
        if let (Some(sys), true) = (&model.st.system, model.st.connected()) {
            let color = if sys.battery_pct <= 15 { theme::RED } else { theme::secondary(ui) };
            ui.label(
                RichText::new(format!("🔋 {}%{}", sys.battery_pct, if sys.charging { " ⚡" } else { "" }))
                    .small()
                    .color(color),
            );
        }
        match &model.st.idn {
            Some(idn) => {
                ui.label(RichText::new(&idn.version).small().color(theme::secondary(ui)));
                ui.label(RichText::new(format!("{} {}", idn.model, idn.hw)).small().strong());
            }
            None => {
                ui.label(RichText::new(l!("Шукаю прилад…", "Looking for the meter…")).small().color(theme::secondary(ui)));
            }
        }
        ui.separator();
    });
}

fn toolbar(ui: &mut egui::Ui, model: &mut Model) {
    ui.horizontal(|ui| {
        ui.add_space(6.0);
        ui.label(RichText::new(model.section().title()).size(18.0).strong());
        ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
            let current = i18n::code();
            egui::ComboBox::from_id_salt("language")
                .selected_text(format!("🌐 {}", crate::app::language_name(current)))
                .show_ui(ui, |ui| {
                    for (code, name, _) in i18n::languages() {
                        if ui.selectable_label(*code == current, *name).clicked() {
                            model.set_lang(code);
                        }
                    }
                })
                .response
                .on_hover_text(l!("Мова", "Language"));
            theme::badge(ui, model.conn(), model.conn_text());
        });
    });
    ui.add_space(4.0);
}
