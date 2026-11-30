// Multimeter: the big reading, the functions, HOLD / REL / range, the meter's
// statistics, the trend (and histogram / Allan deviation), alarms and the
// recorder.
use super::reading;
use crate::model::{Model, Sample};
use crate::theme::{self, chip, chip_width, panel, panel_with};
use crate::{i18n, l};
use eframe::egui::{self, Align, Layout, RichText};
use egui_plot::{Line, Plot, PlotPoints};
use openscope_core::protocol::commands as cmd;
use openscope_core::analysis::meter::{AlertLevel, MeterAlertKey};
use openscope_core::protocol::units;

struct MeterMode {
    id: &'static str,
    symbol: &'static str,
    subtitle: fn() -> &'static str,
}

const MODES: [MeterMode; 12] = [
    MeterMode { id: "AUTO", symbol: "AUTO", subtitle: || l!("авто", "auto") },
    MeterMode { id: "DCV", symbol: "V⎓", subtitle: || l!("пост. U", "DC volts") },
    MeterMode { id: "ACV", symbol: "V∿", subtitle: || l!("змін. U", "AC volts") },
    MeterMode { id: "RES", symbol: "Ω", subtitle: || l!("опір", "ohms") },
    MeterMode { id: "DIODE", symbol: "▶|", subtitle: || l!("діод", "diode") },
    MeterMode { id: "CAP", symbol: "⊣⊢", subtitle: || l!("ємність", "capacitance") },
    MeterMode { id: "LIVE", symbol: "L", subtitle: || l!("фаза", "live wire") },
    MeterMode { id: "TEMP", symbol: "°C", subtitle: || l!("темп.", "temperature") },
    MeterMode { id: "DCMA", symbol: "mA⎓", subtitle: || l!("пост. mA", "DC mA") },
    MeterMode { id: "ACMA", symbol: "mA∿", subtitle: || l!("змін. mA", "AC mA") },
    MeterMode { id: "DC10A", symbol: "10A⎓", subtitle: || l!("пост. 10A", "DC 10 A") },
    MeterMode { id: "AC10A", symbol: "10A∿", subtitle: || l!("змін. 10A", "AC 10 A") },
];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ChartKind {
    #[default]
    Trend,
    Histogram,
    Allan,
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    let side = 330.0;
    ui.horizontal_top(|ui| {
        let left = (ui.available_width() - side - 14.0).max(400.0);
        ui.vertical(|ui| {
            ui.set_width(left);
            readout(ui, model);
            ui.add_space(6.0);
            chart(ui, model);
        });
        ui.add_space(6.0);
        ui.vertical(|ui| {
            ui.set_width(side);
            functions(ui, model);
            ui.add_space(6.0);
            controls(ui, model);
            ui.add_space(6.0);
            stats(ui, model);
            super::dmm_extras::panels(ui, model);
        });
    });
}

fn readout(ui: &mut egui::Ui, model: &Model) {
    let st = &model.st;
    let r = if st.connected() { st.reading.clone() } else { None };
    let d = r.as_ref().map(reading::describe);
    let top = ui.cursor().min;
    panel(ui, None, |ui| {
        ui.horizontal(|ui| {
            ui.label(RichText::new(d.as_ref().map_or("—", |d| d.title.as_str())).font(theme::digits(28.0)).color(theme::AMBER));
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                let text = if r.as_ref().is_some_and(|r| r.flags.lock) {
                    l!("ДІАПАЗОН ЗАФІКСОВАНО", "RANGE LOCKED")
                } else {
                    l!("АВТОДІАПАЗОН", "AUTO RANGE")
                };
                ui.label(RichText::new(text).font(theme::bold(11.0)).color(theme::secondary(ui)).extra_letter_spacing(1.0));
            });
        });
        if let Some(alert) = d.as_ref().and_then(|d| d.alert.clone()) {
            let fill = if alert.level == AlertLevel::Danger { theme::RED } else { theme::YELLOW };
            let text = RichText::new(i18n::key_text(alert.key.as_str())).strong().color(egui::Color32::BLACK);
            if ui.add(egui::Button::new(text).fill(fill)).clicked() && alert.key == MeterAlertKey::NotDmm {
                model.run(cmd::set_screen("DMM"));
            }
        }
        ui.allocate_ui_with_layout(egui::vec2(ui.available_width(), 140.0), Layout::right_to_left(Align::Center), |ui| {
            ui.label(RichText::new(d.as_ref().map_or("", |d| d.unit.as_str())).font(theme::bold(44.0)).color(theme::AMBER));
            let color = reading::tone_color(d.as_ref().map(|d| d.tone), ui.visuals().strong_text_color(), theme::secondary(ui));
            ui.label(RichText::new(d.as_ref().map_or("----", |d| d.text.as_str())).font(theme::digits(110.0)).color(color));
        });
        ui.horizontal(|ui| {
            if let Some(aux) = reading::aux_text(d.as_ref().and_then(|d| d.aux.as_ref())) {
                ui.label(RichText::new(aux).color(theme::CYAN));
            }
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                ui.label(
                    RichText::new(i18n::fill(l!("%.1f вим./с", "%.1f rdg/s"), &[&st.rate])).small().color(theme::secondary(ui)),
                );
            });
        });
    });
    let rect = egui::Rect::from_min_max(top, egui::pos2(top.x + 10.0, ui.min_rect().bottom()));
    theme::accent_bar(ui, rect, theme::AMBER);
}

fn functions(ui: &mut egui::Ui, model: &Model) {
    let mode = model.st.reading.as_ref().map(|r| r.mode.clone()).unwrap_or_default();
    let connected = model.st.connected();
    panel(ui, Some(l!("Функція", "Function")), |ui| {
        ui.add_enabled_ui(connected, |ui| {
            let w = chip_width(ui, 4);
            for row in MODES.chunks(4) {
                ui.horizontal(|ui| {
                    for m in row {
                        if chip(ui, m.symbol, Some((m.subtitle)()), mode == m.id, theme::AMBER, w).clicked() {
                            model.run(cmd::set_mode(m.id));
                        }
                    }
                });
            }
        });
    });
}

fn controls(ui: &mut egui::Ui, model: &Model) {
    let f = model.st.reading.as_ref().map(|r| r.flags.clone()).unwrap_or_default();
    let connected = model.st.connected();
    panel(ui, Some(l!("Керування", "Controls")), |ui| {
        ui.add_enabled_ui(connected, |ui| {
            let w = chip_width(ui, 3);
            ui.horizontal(|ui| {
                if chip(ui, l!("ФІКСАЦІЯ", "HOLD"), None, f.hold, theme::CYAN, w).clicked() {
                    model.run(cmd::flag("HOLD", !f.hold));
                }
                if chip(ui, l!("ВІДНОСНО", "REL"), None, f.rel, theme::CYAN, w).clicked() {
                    model.run(cmd::flag("REL", !f.rel));
                }
                if chip(ui, l!("ДІАПАЗОН", "RANGE"), None, f.lock, theme::CYAN, w).clicked() {
                    model.run(cmd::flag("LOCK", !f.lock));
                }
            });
        });
    });
}

fn stats(ui: &mut egui::Ui, model: &Model) {
    let s = model.st.reading.as_ref().and_then(|r| r.stats.clone());
    let unit = s.as_ref().map(|s| units::info(&s.unit).text).unwrap_or_default();
    let connected = model.st.connected();
    panel_with(
        ui,
        Some(l!("Статистика", "Statistics")),
        |ui| {
            if ui.add_enabled(connected, egui::Button::new(RichText::new(l!("скинути", "reset")).small().color(theme::LINK)).frame(false)).clicked() {
                model.run(cmd::STATS_RESET);
            }
        },
        |ui| {
            egui::Grid::new("stats").num_columns(4).spacing([14.0, 6.0]).show(ui, |ui| {
                let v = |x: Option<&String>| x.map_or("—".to_string(), |x| format!("{x} {unit}"));
                stat(ui, l!("МІН", "MIN"), &v(s.as_ref().map(|s| &s.min)));
                stat(ui, l!("СЕР", "AVG"), &v(s.as_ref().map(|s| &s.avg)));
                ui.end_row();
                stat(ui, l!("МАКС", "MAX"), &v(s.as_ref().map(|s| &s.max)));
                stat(ui, "N", &s.as_ref().map_or("—".to_string(), |s| s.count.to_string()));
                ui.end_row();
            });
        },
    );
}

fn stat(ui: &mut egui::Ui, label: &str, value: &str) {
    ui.label(RichText::new(label).small().color(theme::secondary(ui)));
    ui.with_layout(Layout::right_to_left(Align::Center), |ui| ui.label(RichText::new(value).font(theme::digits(17.0))));
}

/// Trend of the readings with a time window.
fn chart(ui: &mut egui::Ui, model: &mut Model) {
    panel(ui, None, |ui| {
        ui.horizontal(|ui| {
            let kinds = [
                (ChartKind::Trend, l!("Тренд", "Trend")),
                (ChartKind::Histogram, l!("Гістограма", "Histogram")),
                (ChartKind::Allan, l!("Аллан", "Allan")),
            ];
            theme::segmented(ui, &mut model.dmm.chart, &kinds, 280.0);
            ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                if model.dmm.chart == ChartKind::Trend {
                    let windows = [(30.0, "30 c"), (120.0, l!("2 хв", "2 min")), (600.0, l!("10 хв", "10 min")), (0.0, l!("усе", "all"))];
                    theme::segmented(ui, &mut model.dmm.window, &windows, 240.0);
                }
            });
        });
        match model.dmm.chart {
            ChartKind::Trend => trend(ui, visible(&model.samples, model.dmm.window)),
            ChartKind::Histogram => super::dmm_extras::histogram(ui, &model.samples),
            ChartKind::Allan => super::dmm_extras::allan(ui, &model.samples),
        }
    });
}

fn visible(all: &[Sample], window: f64) -> &[Sample] {
    let Some(last) = all.last() else { return all };
    if window <= 0.0 {
        return all;
    }
    let from = last.t - window * 1000.0;
    let start = all.partition_point(|s| s.t < from);
    &all[start..]
}

/// Min/max per bucket so spikes survive when thousands of points are shown.
fn decimate(s: &[Sample], n: usize) -> Vec<[f64; 2]> {
    if s.len() <= n * 2 {
        return s.iter().map(|p| [p.t / 1000.0, p.v]).collect();
    }
    let step = s.len() as f64 / n as f64;
    let mut out = Vec::with_capacity(n * 2);
    let mut i = 0.0;
    while (i as usize) < s.len() {
        let chunk = &s[i as usize..((i + step) as usize).min(s.len())];
        let lo = chunk.iter().min_by(|a, b| a.v.total_cmp(&b.v));
        let hi = chunk.iter().max_by(|a, b| a.v.total_cmp(&b.v));
        if let (Some(lo), Some(hi)) = (lo, hi) {
            let (a, b) = if lo.t < hi.t { (lo, hi) } else { (hi, lo) };
            out.push([a.t / 1000.0, a.v]);
            out.push([b.t / 1000.0, b.v]);
        }
        i += step;
    }
    out
}

fn trend(ui: &mut egui::Ui, samples: &[Sample]) {
    let base = samples.last().map(|s| s.base.clone()).unwrap_or_default();
    let same: Vec<Sample> = samples.iter().filter(|s| s.base == base).cloned().collect();
    let pts = decimate(&same, 1200);
    if pts.is_empty() {
        ui.allocate_ui_with_layout(egui::vec2(ui.available_width(), 300.0), Layout::centered_and_justified(egui::Direction::TopDown), |ui| {
            ui.label(RichText::new(l!("Немає показань", "No readings yet")).color(theme::secondary(ui)));
        });
        return;
    }
    // a steady value still gets a readable axis
    let (lo, hi) = pts.iter().fold((f64::MAX, f64::MIN), |(a, b), p| (a.min(p[1]), b.max(p[1])));
    let pad = ((hi - lo) * 0.08).max(hi.abs() * 0.002).max(1e-12);
    let base2 = base.clone();
    Plot::new("trend")
        .height(ui.available_height().max(300.0))
        .show_background(false)
        .allow_drag(false)
        .allow_zoom(false)
        .allow_scroll(false)
        .allow_boxed_zoom(false)
        .show_x(false)
        .show_grid(egui::Vec2b::new(false, true))
        .grid_spacing(40.0..=160.0)
        .include_y(lo - pad)
        .include_y(hi + pad)
        .y_axis_min_width(64.0)
        .y_axis_formatter(move |m, _| units::si(Some(m.value), &base2, 4, false))
        .x_axis_formatter(|m, _| {
            chrono::DateTime::from_timestamp_millis((m.value * 1000.0) as i64)
                .map(|t| t.with_timezone(&chrono::Local).format("%H:%M:%S").to_string())
                .unwrap_or_default()
        })
        .show(ui, |p| {
            p.line(Line::new("v", PlotPoints::from(pts)).color(theme::AMBER).width(2.0));
        });
}
