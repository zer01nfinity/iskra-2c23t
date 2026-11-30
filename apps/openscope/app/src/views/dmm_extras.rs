// Multimeter tools: histogram and Allan deviation charts, component sorting
// (firmware u9), threshold alarms, the CSV recorder and the battery test.
use crate::model::{Model, Sample};
use crate::theme::{self, panel, panel_with};
use crate::l;
use eframe::egui::{self, RichText};
use egui_plot::{Bar, BarChart, Line, Plot, PlotPoints, Points};
use openscope_core::analysis::alarm::{parse_si, AlarmState};
use openscope_core::analysis::battery_test::{BatteryEnd, BatteryMode, BatteryTest};
use openscope_core::analysis::recorder::Recorder;
use openscope_core::analysis::statistics::{allan_deviation, median_step, Drift, Histogram};
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::SortState;
use openscope_core::protocol::units;
use std::time::SystemTime;

pub struct ExtrasState {
    sort: Option<SortState>,
    eseries: String,
    breaks: String,
    tol: String,
    sort_seen: String,
    low: String,
    high: String,
    note: String,
    mode: BatteryMode,
    load: f64,
    cutoff: f64,
}

impl Default for ExtrasState {
    fn default() -> Self {
        ExtrasState {
            sort: None,
            eseries: String::new(),
            breaks: String::new(),
            tol: "5".into(),
            sort_seen: String::new(),
            low: "4.9".into(),
            high: "5.1".into(),
            note: String::new(),
            mode: BatteryMode::Load,
            load: 10.0,
            cutoff: 3.0,
        }
    }
}

fn now_ms() -> f64 {
    openscope_core::snapshot::unix_ms(SystemTime::now()) as f64
}

fn same_base(samples: &[Sample]) -> (String, Vec<&Sample>) {
    let base = samples.last().map(|s| s.base.clone()).unwrap_or_default();
    let s = samples.iter().filter(|s| s.base == base).collect();
    (base, s)
}

pub fn histogram(ui: &mut egui::Ui, samples: &[Sample]) {
    let (base, s) = same_base(samples);
    let values: Vec<f64> = s.iter().map(|s| s.v).collect();
    let Some(h) = Histogram::new(&values, 0) else {
        ui.label(RichText::new(l!("Замало показань", "Not enough readings")).color(theme::secondary(ui)));
        return;
    };
    let bars: Vec<Bar> = h
        .counts
        .iter()
        .enumerate()
        .map(|(i, n)| Bar::new(h.min + (i as f64 + 0.5) * h.width, *n as f64).width(h.width * 0.9).fill(theme::AMBER))
        .collect();
    let b2 = base.clone();
    Plot::new("histogram")
        .height(280.0)
        .allow_drag(false)
        .allow_zoom(false)
        .allow_scroll(false)
        .x_axis_formatter(move |m, _| units::si4(Some(m.value), &b2))
        .show(ui, |p| p.bar_chart(BarChart::new("n", bars)));
    ui.label(
        RichText::new(format!(
            "n = {}   μ = {}   σ = {}",
            h.n,
            units::si4(Some(h.mean), &base),
            units::si4(Some(h.std), &base)
        ))
        .small()
        .color(theme::secondary(ui)),
    );
}

pub fn allan(ui: &mut egui::Ui, samples: &[Sample]) {
    let (base, s) = same_base(samples);
    let times: Vec<f64> = s.iter().map(|s| s.t / 1000.0).collect();
    let values: Vec<f64> = s.iter().map(|s| s.v).collect();
    let tau0 = median_step(&times).unwrap_or(1.0);
    let pts = allan_deviation(&values, tau0, 3);
    if pts.is_empty() {
        ui.label(
            RichText::new(l!("Замало показань для девіації Аллана", "Not enough readings for the Allan deviation"))
                .color(theme::secondary(ui)),
        );
        return;
    }
    // log-log: plot the logarithms, label with the values
    let xy: Vec<[f64; 2]> = pts.iter().filter(|p| p.adev > 0.0).map(|p| [p.tau.log10(), p.adev.log10()]).collect();
    let b2 = base.clone();
    Plot::new("allan")
        .height(280.0)
        .allow_drag(false)
        .allow_zoom(false)
        .allow_scroll(false)
        .x_axis_formatter(|m, _| format!("{} s", units::g_format(10f64.powf(m.value), 2)))
        .y_axis_formatter(move |m, _| units::si(Some(10f64.powf(m.value)), &b2, 2, false))
        .show(ui, |p| {
            p.line(Line::new("σ", PlotPoints::from(xy.clone())).color(theme::AMBER));
            p.points(Points::new("σ", PlotPoints::from(xy)).color(theme::AMBER).radius(3.0));
        });
    let mut line = format!("σ(τ)   τ₀ {}", units::si4(Some(tau0), "s"));
    if let Some(d) = Drift::new(&times, &values) {
        line += &format!("   {}{}/{}", l!("дрейф ", "drift "), units::si4(Some(d.per_hour), &base), l!("год", "h"));
    }
    ui.label(RichText::new(line).small().color(theme::secondary(ui)));
}

pub fn panels(ui: &mut egui::Ui, model: &mut Model) {
    if model.st.caps.u9 {
        ui.add_space(6.0);
        sorting(ui, model);
    }
    ui.add_space(6.0);
    alarms(ui, model);
    ui.add_space(6.0);
    recorder(ui, model);
    ui.add_space(6.0);
    battery(ui, model);
}

/// Component sorting on the meter (u9): tolerance around the REL reference,
/// the nearest E24 / E96 value, the continuity break counter.
fn sorting(ui: &mut egui::Ui, model: &mut Model) {
    let value = model.st.reading.as_ref().map(|r| r.value.clone()).unwrap_or_default();
    if value != model.dmm_extras.sort_seen {
        model.dmm_extras.sort_seen = value;
        refresh_sort(model);
    }
    panel(ui, Some(l!("Сортування деталей", "Component sorting")), |ui| {
        let x = &mut model.dmm_extras;
        let before = x.tol.clone();
        egui::ComboBox::from_label(l!("Допуск", "Tolerance"))
            .selected_text(if x.tol == "OFF" { l!("вимк", "off").to_string() } else { format!("{} %", x.tol) })
            .show_ui(ui, |ui| {
                for t in ["OFF", "0.5", "1", "2", "5", "10", "20"] {
                    let label = if t == "OFF" { l!("вимк", "off").to_string() } else { format!("{t} %") };
                    ui.selectable_value(&mut x.tol, t.to_string(), label);
                }
            });
        if x.tol != before {
            let tol = x.tol.clone();
            model.run_then(cmd::tolerance(&tol), |m, _| refresh_sort(m));
        }
        let x = &model.dmm_extras;
        match &x.sort {
            Some(sort) if sort.verdict != "NONE" => {
                ui.horizontal(|ui| {
                    let (text, fill) = match sort.verdict.as_str() {
                        "PASS" => (l!("ГОДЕН", "PASS"), theme::GREEN),
                        "LOW" => (l!("МАЛО", "LOW"), theme::RED),
                        _ => (l!("БАГАТО", "HIGH"), theme::RED),
                    };
                    egui::Frame::new().fill(fill).corner_radius(5).inner_margin(egui::Margin::symmetric(10, 3)).show(ui, |ui| {
                        ui.label(RichText::new(text).strong().color(egui::Color32::BLACK));
                    });
                    ui.label(RichText::new(format!("Δ {}", sort.deviation.as_deref().unwrap_or("—"))).font(theme::digits(16.0)));
                });
            }
            _ => {
                ui.label(
                    RichText::new(l!(
                        "Увімкніть REL на еталонній деталі, потім прикладайте інші.",
                        "Turn REL on with a good part, then probe the others."
                    ))
                    .small()
                    .color(theme::secondary(ui)),
                );
            }
        }
        if !x.eseries.is_empty() {
            ui.label(RichText::new(&x.eseries).font(theme::digits(13.0)));
        }
        if !x.breaks.is_empty() {
            ui.label(RichText::new(format!("{}{}", l!("Обриви: ", "Breaks: "), x.breaks)).font(theme::digits(13.0)));
        }
    });
}

fn refresh_sort(model: &mut Model) {
    if !model.st.connected() {
        return;
    }
    let s = model.session.clone();
    model.spawn(
        async move {
            let sort = s.send(cmd::TOLERANCE_QUERY).await.ok().and_then(|t| SortState::parse(&t));
            let e = s.send(cmd::ESERIES).await.unwrap_or_else(|_| "NONE".into());
            let b = s.send(cmd::BREAKS).await.unwrap_or_else(|_| "NONE".into());
            (sort, e, b)
        },
        |m, (sort, e, b)| {
            let x = &mut m.dmm_extras;
            x.sort = sort;
            x.eseries = if e == "NONE" { String::new() } else { e.replace('=', " ") };
            x.breaks = if b == "NONE" { String::new() } else { b };
        },
    );
}

fn alarms(ui: &mut egui::Ui, model: &mut Model) {
    let mut enabled = model.alarm.config().enabled;
    let mut toggled = false;
    let mut changed = false;
    panel_with(
        ui,
        Some(l!("Пороги", "Alarms")),
        |ui| {
            toggled = ui.add(egui::Checkbox::without_text(&mut enabled)).changed();
        },
        |ui| {
            let x = &mut model.dmm_extras;
            ui.horizontal(|ui| {
                for (label, text, hint) in [(l!("нижче за", "below"), &mut x.low, "4.9"), (l!("вище за", "above"), &mut x.high, "5.1")] {
                    ui.vertical(|ui| {
                        ui.label(RichText::new(label).small().color(theme::secondary(ui)));
                        let r = ui.add(egui::TextEdit::singleline(text).hint_text(hint).desired_width(120.0));
                        changed |= r.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
                    });
                }
            });
            let s = &mut model.settings;
            let mut save = false;
            ui.horizontal(|ui| {
                save |= ui.checkbox(&mut s.alarm_sound, l!("звук", "sound")).changed();
                save |= ui.checkbox(&mut s.alarm_notify, l!("сповіщення", "notification")).changed();
            });
            if save {
                s.save();
            }
            if model.alarm.config().enabled {
                let (text, color) = match model.alarm.state() {
                    AlarmState::Ok => (l!("у межах", "within limits"), theme::GREEN),
                    AlarmState::Low => (l!("НИЖЧЕ", "LOW"), theme::RED),
                    AlarmState::High => (l!("ВИЩЕ", "HIGH"), theme::RED),
                };
                ui.label(RichText::new(text).strong().size(16.0).color(color));
                ui.label(
                    RichText::new(l!(
                        "Префікси: 4.9, 10k, 250m · величина береться з поточного показання.",
                        "Prefixes: 4.9, 10k, 250m · the quantity follows the current reading."
                    ))
                    .small()
                    .color(theme::secondary(ui)),
                );
            }
        },
    );
    if changed || toggled {
        let base = model.st.reading.as_ref().map(|r| r.base_unit()).unwrap_or_default();
        let (low, high) = (parse_si(Some(&model.dmm_extras.low)), parse_si(Some(&model.dmm_extras.high)));
        model.alarm.configure(|c| {
            c.enabled = enabled;
            c.low = low;
            c.high = high;
            c.base = base;
        });
    }
}

fn recorder(ui: &mut egui::Ui, model: &mut Model) {
    let mut save = None;
    panel(ui, Some(l!("Запис", "Recording")), |ui| {
        let r = &mut model.recorder;
        ui.horizontal(|ui| {
            let (text, color) = if r.active() { (l!("■ Стоп", "■ Stop"), theme::RED) } else { (l!("● Записати", "● Record"), ui.visuals().text_color()) };
            if ui.button(RichText::new(text).color(color)).clicked() {
                r.toggle(now_ms());
            }
            ui.label(
                RichText::new(format!("{} {} · {}", r.count(), l!("точок", "points"), BatteryTest::hms(r.duration_s() as f64)))
                    .small()
                    .color(theme::secondary(ui)),
            );
        });
        let x = &mut model.dmm_extras;
        ui.horizontal(|ui| {
            let resp = ui.add(egui::TextEdit::singleline(&mut x.note).hint_text(l!("нотатка", "note")).desired_width(180.0));
            let enter = resp.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
            if (ui.add_enabled(r.active(), egui::Button::new(l!("Мітка", "Mark"))).clicked() || enter) && r.mark(&x.note) {
                x.note.clear();
            }
        });
        ui.horizontal(|ui| {
            let any = r.count() > 0;
            if ui.add_enabled(any, egui::Button::new(l!("Зберегти CSV", "Save CSV"))).clicked() {
                save = Some((r.csv(), format!("openscope-{}.csv", Recorder::file_stamp(SystemTime::now()))));
            }
            if ui.add_enabled(any, egui::Button::new(l!("Очистити", "Clear"))).clicked() {
                r.clear(now_ms());
            }
        });
    });
    if let Some((csv, name)) = save {
        model.save_file(csv.into_bytes(), &name, &["csv"]);
    }
}

fn battery(ui: &mut egui::Ui, model: &mut Model) {
    let mut save = false;
    let mut error = None;
    panel(ui, Some(l!("Тест розряду батареї", "Battery discharge test")), |ui| {
        let b = &mut model.battery;
        let x = &mut model.dmm_extras;
        ui.add_enabled_ui(!b.active(), |ui| {
            ui.horizontal(|ui| {
                ui.selectable_value(&mut x.mode, BatteryMode::Load, l!("напруга на R", "voltage on R"));
                ui.selectable_value(&mut x.mode, BatteryMode::Current, l!("струм (A)", "current (A)"));
            });
            ui.horizontal(|ui| {
                if x.mode == BatteryMode::Load {
                    ui.label(RichText::new("R, Ω").color(theme::secondary(ui)));
                    ui.add(egui::DragValue::new(&mut x.load).speed(0.1).range(0.1..=10_000.0));
                }
                ui.label(RichText::new(l!("відсічка, В", "cut-off, V")).color(theme::secondary(ui)));
                ui.add(egui::DragValue::new(&mut x.cutoff).speed(0.01).range(0.1..=60.0));
            });
        });
        ui.horizontal(|ui| {
            let (text, color) = if b.active() { (l!("Стоп", "Stop"), theme::RED) } else { (l!("Почати", "Start"), ui.visuals().text_color()) };
            if ui.button(RichText::new(text).color(color)).clicked() {
                if b.active() {
                    b.stop(BatteryEnd::Stopped);
                } else {
                    let (mode, load, cutoff) = (x.mode, x.load, x.cutoff);
                    b.configure_with(|c| {
                        c.mode = mode;
                        c.load_ohm = load;
                        c.cutoff_v = cutoff;
                    });
                    if let Err(e) = b.begin(now_ms()) {
                        error = Some(e.to_string());
                    }
                }
            }
            if ui.add_enabled(!b.rows().is_empty(), egui::Button::new("CSV")).clicked() {
                save = true;
            }
        });
        if b.start().is_some() {
            egui::Grid::new("battery").num_columns(2).spacing([14.0, 3.0]).show(ui, |ui| {
                let mut row = |k: &str, v: String| {
                    ui.label(RichText::new(k).color(theme::secondary(ui)));
                    ui.label(RichText::new(v).font(theme::digits(13.0)));
                    ui.end_row();
                };
                row("mAh", format!("{:.1}", b.m_ah()));
                row("Wh", format!("{:.3}", b.wh()));
                if let Some(last) = b.last() {
                    row("U", units::si4(Some(last.volts), "V"));
                    row("I", units::si4(Some(last.amps), "A"));
                }
                row(l!("час", "time"), BatteryTest::hms(b.elapsed_s(now_ms())));
            });
            if b.done() == Some(BatteryEnd::Cutoff) {
                ui.label(RichText::new(l!("Досягнуто відсічки", "Cut-off reached")).color(theme::GREEN));
            }
        }
    });
    if let Some(e) = error {
        model.flash(&e, true);
    }
    if save {
        let csv = model.battery.csv();
        model.save_file(csv.into_bytes(), "battery.csv", &["csv"]);
    }
}
