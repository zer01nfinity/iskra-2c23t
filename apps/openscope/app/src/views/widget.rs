// The tray widget (like PrintFarm): connection, battery, the reading and
// quick controls — screen, meter mode and flags, generator, scope RUN/STOP,
// the meter's own data logger.
use super::reading;
use crate::model::Model;
use crate::theme::{self, chip, chip_width};
use crate::l;
use eframe::egui::{self, Align, Layout, RichText};
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::units;
use openscope_core::session::LogAction;
use regex::Regex;
use std::sync::OnceLock;

#[derive(Default)]
pub struct Widget {
    freq: String,
    seen: (bool, String),
}

#[derive(Default)]
pub struct Actions {
    pub open_main: bool,
    pub quit: bool,
}

pub fn format_hz(hz: f64) -> String {
    units::si(Some(hz), "Hz", 6, false)
}

const MODES: [(&str, &str); 8] = [
    ("DCV", "V⎓"),
    ("ACV", "V~"),
    ("RES", "Ω"),
    ("DIODE", "▶|"),
    ("CAP", "⊣⊢"),
    ("TEMP", "°C"),
    ("DCMA", "mA"),
    ("AUTO", "AUTO"),
];

impl Widget {
    pub fn refresh(&mut self, model: &mut Model) {
        model.refresh_device_state();
    }

    pub fn ui(&mut self, ui: &mut egui::Ui, model: &mut Model) -> Actions {
        let key = (model.st.connected(), model.st.screen.clone());
        if key != self.seen {
            self.seen = key;
            model.refresh_device_state();
        }
        let mut actions = Actions::default();
        let st = model.st.clone();
        ui.horizontal(|ui| {
            ui.label(RichText::new("∿ OpenScope").size(13.5).strong());
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                theme::badge(ui, model.conn(), model.conn_text());
            });
        });
        if let Some(idn) = &st.idn {
            let mut line = format!("{} {} · {}", idn.model, idn.hw, idn.version);
            if let Some(sys) = &st.system {
                line += &format!(" · {}%{}", sys.battery_pct, if sys.charging { " ⚡" } else { "" });
            }
            ui.label(RichText::new(line).small().color(theme::secondary(ui)));
        }
        self.reading(ui, model);
        if st.connected() {
            ui.separator();
            self.screens(ui, model);
            if st.screen == "DMM" {
                self.dmm(ui, model);
            }
            self.generator(ui, model);
            self.quick(ui, model);
        } else {
            ui.label(
                RichText::new(l!(
                    "Увімкніть прилад і під’єднайте USB — програма знайде його сама.",
                    "Switch the meter on and plug it in — the app finds it by itself."
                ))
                .color(theme::secondary(ui)),
            );
        }
        ui.separator();
        ui.horizontal(|ui| {
            let link = |t: &str| egui::Button::new(RichText::new(t).color(theme::AMBER)).frame(false);
            if ui.add(link(l!("Відкрити OpenScope", "Open OpenScope"))).clicked() {
                actions.open_main = true;
            }
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                if ui.add(link(l!("Вийти", "Quit"))).clicked() {
                    actions.quit = true;
                }
            });
        });
        actions
    }

    fn reading(&self, ui: &mut egui::Ui, model: &Model) {
        let st = &model.st;
        let r = if st.connected() { st.reading.as_ref() } else { None };
        let d = r.map(reading::describe);
        let resp = egui::Frame::new()
            .fill(theme::WINDOW_BG)
            .corner_radius(10)
            .inner_margin(egui::Margin { left: 14, right: 10, top: 8, bottom: 6 })
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    ui.label(RichText::new(d.as_ref().map_or("—", |d| d.title.as_str())).font(theme::bold(11.0)).color(theme::AMBER));
                    ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                        if let Some(r) = r {
                            ui.label(RichText::new(reading::flags_text(r)).font(theme::bold(10.5)).color(theme::CYAN));
                        }
                    });
                });
                ui.allocate_ui_with_layout(egui::vec2(ui.available_width(), 48.0), Layout::right_to_left(Align::Max), |ui| {
                    ui.label(RichText::new(d.as_ref().map_or("", |d| d.unit.as_str())).font(theme::bold(17.0)).color(theme::AMBER));
                    let color = reading::tone_color(d.as_ref().map(|d| d.tone), theme::TEXT, theme::secondary(ui));
                    ui.label(RichText::new(d.as_ref().map_or("----", |d| d.text.as_str())).font(theme::digits(38.0)).color(color));
                });
                if r.is_some_and(|r| !r.dmm) {
                    ui.label(RichText::new(l!("на приладі інший екран", "another screen on the meter")).small().color(theme::CYAN));
                }
            })
            .response;
        theme::accent_bar(ui, resp.rect.translate(egui::vec2(3.0, -4.0)).expand2(egui::vec2(0.0, 0.0)), theme::AMBER);
    }

    fn screens(&self, ui: &mut egui::Ui, model: &Model) {
        let mut screen = model.st.screen.clone();
        let options = [
            ("DMM".to_string(), l!("Мультиметр", "Meter")),
            ("SCOPE".to_string(), l!("Осцилограф", "Scope")),
            ("GEN".to_string(), l!("Генератор", "Generator")),
        ];
        if theme::segmented(ui, &mut screen, &options, ui.available_width()) {
            model.run(cmd::set_screen(&screen));
        }
    }

    fn dmm(&self, ui: &mut egui::Ui, model: &Model) {
        let r = model.st.reading.clone();
        let w = chip_width(ui, 4);
        for row in MODES.chunks(4) {
            ui.horizontal(|ui| {
                for (mode, title) in row {
                    if chip(ui, title, None, r.as_ref().is_some_and(|r| r.mode == *mode), theme::AMBER, w).clicked() {
                        model.run(cmd::set_mode(mode));
                    }
                }
            });
        }
        let f = r.map(|r| r.flags).unwrap_or_default();
        ui.horizontal(|ui| {
            if chip(ui, "HOLD", None, f.hold, theme::CYAN, w).clicked() {
                model.run(cmd::flag("HOLD", !f.hold));
            }
            if chip(ui, "REL", None, f.rel, theme::CYAN, w).clicked() {
                model.run(cmd::flag("REL", !f.rel));
            }
            if chip(ui, l!("ДІАПАЗОН", "RANGE"), None, f.lock, theme::CYAN, w).clicked() {
                model.run(cmd::flag("LOCK", !f.lock));
            }
            if chip(ui, l!("СКИНУТИ", "RESET"), None, false, theme::CYAN, w).clicked() {
                model.run(cmd::STATS_RESET);
            }
        });
    }

    fn generator(&mut self, ui: &mut egui::Ui, model: &mut Model) {
        let mut head = l!("Генератор", "Generator").to_string();
        if let Some(g) = &model.gen {
            head += &format!("  {} · {} · {:.1} V", g.wave, format_hz(g.freq_hz), g.amp_volts);
        }
        ui.label(RichText::new(head).small().color(theme::secondary(ui)));
        ui.horizontal(|ui| {
            let out = model.gen.as_ref().is_some_and(|g| g.output);
            if chip(ui, l!("ВИХІД", "OUTPUT"), None, out, theme::VIOLET, 80.0).clicked() {
                model.run_refresh(cmd::gen_out(!out));
            }
            let wave = model.gen.as_ref().map_or("SINE".to_string(), |g| g.wave.clone());
            egui::ComboBox::from_id_salt("widget-wave").width(84.0).selected_text(&wave).show_ui(ui, |ui| {
                for w in ["SINE", "SQUARE", "TRI", "SAW", "NOISE", "DC"] {
                    if ui.selectable_label(wave == w, w).clicked() {
                        model.run_refresh(cmd::gen_wave(w));
                    }
                }
            });
            let resp = ui.add(egui::TextEdit::singleline(&mut self.freq).hint_text("1k").desired_width(70.0));
            let enter = resp.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            if ui.button("OK").clicked() || enter {
                self.apply_freq(model);
            }
        });
    }

    fn quick(&mut self, ui: &mut egui::Ui, model: &mut Model) {
        let n = usize::from(model.st.screen == "SCOPE") + usize::from(model.st.caps.u8);
        let w = chip_width(ui, n.max(1));
        ui.horizontal(|ui| {
            if model.st.screen == "SCOPE" {
                let run = model.scope_running == Some(true);
                if chip(ui, if run { "▶ RUN" } else { "■ STOP" }, None, run, theme::CYAN, w).clicked() {
                    model.run_refresh(cmd::scope_run(!run));
                }
            }
            if model.st.caps.u8 {
                let active = model.log.as_ref().is_some_and(|l| l.active);
                let title = if active {
                    format!("● REC {}", model.log.as_ref().map_or(0, |l| l.samples))
                } else {
                    l!("ЗАПИС", "LOG").to_string()
                };
                if chip(ui, &title, None, active, theme::RED, w).clicked() {
                    let s = model.session.clone();
                    model.spawn(
                        async move { s.device_log(if active { LogAction::Stop } else { LogAction::Start(1) }).await },
                        |m, _| m.refresh_device_state(),
                    );
                }
            }
        });
    }

    fn apply_freq(&mut self, model: &mut Model) {
        let f = self.freq.trim().to_string();
        if f.is_empty() {
            return;
        }
        static RE: OnceLock<Regex> = OnceLock::new();
        let re = RE.get_or_init(|| Regex::new(r"^\d{1,7}(\.\d{1,3})?[kKM]?$").unwrap());
        if !re.is_match(&f) {
            model.flash(l!("частота: 1…2000000, можна 1k, 2.5M", "frequency: 1…2000000, 1k, 2.5M allowed"), true);
            return;
        }
        model.run_refresh(format!("GEN:FREQ {f}"));
    }
}

