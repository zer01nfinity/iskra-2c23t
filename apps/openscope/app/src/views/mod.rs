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
    egui::Panel::left("sections")
        .show_separator_line(false)
        .resizable(false)
        .exact_size(190.0)
        .frame(egui::Frame::new().fill(theme::SIDEBAR_BG).inner_margin(egui::Margin {
            left: 10,
            right: 10,
            top: if cfg!(target_os = "macos") { 52 } else { 12 }, // under the traffic lights
            bottom: 10,
        }))
        .show(ui, |ui| sidebar(ui, model));
    // on macOS this row sits in the (transparent) title bar, like a unified toolbar
    egui::Panel::top("toolbar")
        .show_separator_line(false)
        .exact_size(if cfg!(target_os = "macos") { 52.0 } else { 44.0 })
        .frame(egui::Frame::new().fill(theme::WINDOW_BG).inner_margin(egui::Margin { left: 16, right: 16, top: 0, bottom: 0 }))
        .show(ui, |ui| toolbar(ui, model));
    egui::CentralPanel::default()
        .frame(egui::Frame::new().fill(theme::WINDOW_BG).inner_margin(egui::Margin { left: 16, right: 16, top: 6, bottom: 12 }))
        .show(ui, |ui| {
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
    for s in Section::ALL {
        let on = model.section() == s;
        let (rect, resp) = ui.allocate_exact_size(egui::vec2(ui.available_width(), 28.0), egui::Sense::click());
        if on {
            ui.painter().rect_filled(rect, 6, theme::SIDEBAR_SEL);
        } else if resp.hovered() {
            ui.painter().rect_filled(rect, 6, egui::Color32::from_white_alpha(8));
        }
        let fg = if on { theme::TEXT } else { egui::Color32::from_rgb(0xd8, 0xd8, 0xdc) };
        let icon_color = if on { s.accent() } else { theme::TEXT_WEAK };
        ui.painter().text(rect.left_center() + egui::vec2(12.0, 0.0), egui::Align2::LEFT_CENTER, s.icon(), egui::FontId::proportional(15.0), icon_color);
        ui.painter().text(rect.left_center() + egui::vec2(36.0, 0.0), egui::Align2::LEFT_CENTER, s.title(), egui::FontId::proportional(13.5), fg);
        if resp.on_hover_cursor(egui::CursorIcon::PointingHand).clicked() {
            model.set_section(s);
        }
        ui.add_space(2.0);
    }
    ui.with_layout(Layout::bottom_up(Align::Min), |ui| {
        ui.add_space(8.0);
        let mut demo = model.settings.demo;
        if theme::labeled_switch(ui, &mut demo, l!("Демо-прилад", "Demo meter")).changed() {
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
                ui.label(RichText::new(format!("{} {}", idn.model, idn.hw)).font(theme::bold(11.5)));
            }
            None => {
                ui.label(RichText::new(l!("Шукаю прилад…", "Looking for the meter…")).small().color(theme::secondary(ui)));
            }
        }
        ui.separator();
    });
}

fn toolbar(ui: &mut egui::Ui, model: &mut Model) {
    // the empty toolbar moves the window, like a title bar
    let bg = ui.interact(ui.max_rect(), ui.scope_id().with("drag"), egui::Sense::click_and_drag());
    if bg.drag_started() {
        ui.ctx().send_viewport_cmd(egui::ViewportCommand::StartDrag);
    }
    if bg.double_clicked() {
        let max = ui.ctx().input(|i| i.viewport().maximized.unwrap_or(false));
        ui.ctx().send_viewport_cmd(egui::ViewportCommand::Maximized(!max));
    }
    ui.horizontal_centered(|ui| {
        ui.label(RichText::new(model.section().title()).font(theme::bold(15.0)));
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
