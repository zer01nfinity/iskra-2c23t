// Side panels of the oscilloscope: measurements, V-I curve tracer, power,
// bus decoder, pass / fail mask, references and exports.
use super::{caption, format_hz, BusKind, ScopeState};
use crate::l;
use crate::model::Model;
use crate::theme::{self, chip, chip_width, panel};
use eframe::egui::{self, Align, Color32, Layout, RichText};
use openscope_core::analysis::bus_decoder::Parity;
use openscope_core::analysis::power::PowerAnalysis;
use openscope_core::analysis::pwl;
use openscope_core::analysis::references::RefSlot;
use openscope_core::analysis::vi_curve::{ViKind, ViSummary, XyPairs};
use openscope_core::analysis::wave_measurements::WaveMeasurements;
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::units;
use openscope_core::transport::demo::SIGNALS;

fn volts(mv: f64) -> String {
    units::si4(Some(mv / 1000.0), "V")
}

pub fn measurements(ui: &mut egui::Ui, st: &ScopeState) {
    let m = |k: usize| {
        st.capture.as_ref().and_then(|c| WaveMeasurements::new(if k == 0 { &c.ch1 } else { &c.ch2 }, c.sample_ns))
    };
    let m = [m(0), m(1)];
    let get = |f: &dyn Fn(&WaveMeasurements) -> Option<String>| -> [String; 2] {
        [0, 1].map(|k| m[k].as_ref().and_then(f).unwrap_or_else(|| "—".into()))
    };
    panel(ui, Some(l!("Вимірювання", "Measurements")), |ui| {
        ui.spacing_mut().item_spacing.y = 5.0;
        let strong = ui.visuals().strong_text_color();
        row(ui, "", [("CH1".into(), theme::CH1), ("CH2".into(), theme::CH2)], true);
        let rows: [(&str, [String; 2]); 7] = [
            ("Vpp", get(&|w| Some(volts(w.vpp)))),
            ("Vrms", get(&|w| Some(volts(w.rms)))),
            (l!("Середнє", "Mean"), get(&|w| Some(volts(w.mean)))),
            (l!("Мін", "Min"), get(&|w| Some(volts(w.min)))),
            (l!("Макс", "Max"), get(&|w| Some(volts(w.max)))),
            (l!("Частота", "Freq"), get(&|w| w.freq_hz.map(format_hz))),
            (l!("Заповн.", "Duty"), get(&|w| w.duty.map(|d| format!("{d:.1} %")))),
        ];
        for (name, [a, b]) in rows {
            row(ui, name, [(a, strong), (b, strong)], false);
        }
    });
}

/// Label on the left, two values right-aligned in equal columns.
fn row(ui: &mut egui::Ui, name: &str, values: [(String, Color32); 2], bold: bool) {
    ui.horizontal(|ui| {
        let font = theme::digits(12.0);
        let gap = ui.spacing().item_spacing.x;
        let lw = 82.0;
        let w = ((ui.available_width() - lw - gap * 2.0) / 2.0).floor();
        let secondary = theme::secondary(ui);
        ui.allocate_ui_with_layout(egui::vec2(lw, 16.0), Layout::left_to_right(Align::Center), |ui| {
            ui.set_min_size(egui::vec2(lw, 16.0));
            ui.label(RichText::new(name).font(font.clone()).color(secondary));
        });
        for (text, color) in values {
            ui.allocate_ui_with_layout(egui::vec2(w, 16.0), Layout::right_to_left(Align::Center), |ui| {
                ui.set_min_size(egui::vec2(w, 16.0));
                let mut t = RichText::new(text).font(font.clone()).color(color);
                if bold {
                    t = t.strong();
                }
                ui.label(t);
            });
        }
    });
}

fn number_field(ui: &mut egui::Ui, value: &mut f64, speed: f64) -> egui::Response {
    ui.add(egui::DragValue::new(value).speed(speed).range(0.0..=f64::MAX).max_decimals(4))
}

pub fn vi(ui: &mut egui::Ui, model: &mut Model) {
    let sum = model.scope.capture.as_ref().and_then(|c| {
        let xy = XyPairs::from_channels(&c.ch1, &c.ch2, Some(model.scope.shunt_ohm));
        ViSummary::new(&xy.x, &xy.y)
    });
    panel(ui, Some(l!("Характериограф V-I", "V-I curve tracer")), |ui| {
        ui.horizontal(|ui| {
            ui.label(RichText::new(l!("Шунт, Ω", "Shunt, Ω")).color(theme::secondary(ui)));
            number_field(ui, &mut model.scope.shunt_ohm, 1.0);
        });
        if ui.button(l!("Запустити (синус 50 Гц)", "Start (50 Hz sine)")).clicked() {
            let s = model.session.clone();
            let cmds = [cmd::gen_wave("SINE"), cmd::gen_freq(50.0), cmd::gen_amp(3.3), cmd::gen_out(true)];
            model.spawn(
                async move {
                    let mut err = None;
                    for c in cmds {
                        if let Err(e) = s.send(&c).await {
                            err = Some(e.to_string());
                        }
                    }
                    err
                },
                |m, err| {
                    if let Some(e) = err {
                        m.flash(&e, true);
                    }
                    m.scope.live = true;
                },
            );
        }
        if let Some(sum) = sum {
            ui.label(RichText::new(format!("{}: {}", l!("Тип", "Kind"), ViKind::of(Some(&sum)).as_str())).strong());
            let d = theme::digits(13.0);
            ui.label(RichText::new(format!("R ≈ {}  r² {:.3}", units::si4(Some(sum.ohms), "Ω"), sum.r2)).font(d.clone()));
            if let Some(k) = sum.knee_fwd {
                ui.label(RichText::new(format!("{}{}", l!("Пряме коліно ", "Forward knee "), units::si4(Some(k), "V"))).font(d.clone()));
            }
            if let Some(k) = sum.knee_rev {
                ui.label(RichText::new(format!("{}{}", l!("Зворотне коліно ", "Reverse knee "), units::si4(Some(k), "V"))).font(d));
            }
        }
        caption(
            ui,
            l!(
                "CH1 — напруга на деталі, CH2 — на шунті до землі. Деталь знеструмлена!",
                "CH1 across the part, CH2 across the shunt to ground. The part must be unpowered!"
            ),
        );
    });
}

pub fn power(ui: &mut egui::Ui, model: &mut Model) {
    let st = &mut model.scope;
    let pa = st.capture.as_ref().and_then(|c| PowerAnalysis::new(&c.ch1, &c.ch2, c.sample_ns, st.probe, st.amps_per_volt));
    panel(ui, Some(l!("Потужність CH1 × CH2", "Power CH1 × CH2")), |ui| {
        let secondary = theme::secondary(ui);
        ui.horizontal(|ui| {
            ui.label(RichText::new(l!("Щуп CH1", "CH1 probe")).color(secondary));
            egui::ComboBox::from_id_salt("scope-probe")
                .width(70.0)
                .selected_text(if st.probe == 10.0 { "×10" } else { "×1" })
                .show_ui(ui, |ui| {
                    ui.selectable_value(&mut st.probe, 1.0, "×1");
                    ui.selectable_value(&mut st.probe, 10.0, "×10");
                });
        });
        ui.horizontal(|ui| {
            ui.label(RichText::new(l!("CH2, А/В", "CH2, A/V")).color(secondary));
            number_field(ui, &mut st.amps_per_volt, 0.001);
        });
        if let Some(pa) = pa {
            egui::Grid::new("scope-power").num_columns(2).spacing([14.0, 4.0]).show(ui, |ui| {
                let d = theme::digits(13.0);
                let pf = pa.pf.map_or("—".to_string(), |v| format!("{v:.3}"));
                for (k, v) in [
                    ("P сер", units::si4(Some(pa.p_avg), "W")),
                    ("P пік", units::si4(Some(pa.p_peak), "W")),
                    ("Vrms", units::si4(Some(pa.v_rms), "V")),
                    ("Irms", units::si4(Some(pa.i_rms), "A")),
                    ("S", units::si4(Some(pa.apparent), "VA")),
                    ("PF", pf),
                    (l!("Енергія", "Energy"), units::si4(Some(pa.energy_j), "J")),
                ] {
                    ui.label(RichText::new(k).font(d.clone()).color(secondary));
                    ui.label(RichText::new(v).font(d.clone()));
                    ui.end_row();
                }
            });
        }
    });
}

pub fn decoder(ui: &mut egui::Ui, model: &mut Model) {
    let demo = model.st.demo && model.st.connected();
    let mut changed = false;
    let mut demo_pick: Option<&str> = None;
    {
        let st = &mut model.scope;
        panel(ui, Some(l!("Декодер", "Decoder")), |ui| {
            let secondary = theme::secondary(ui);
            ui.horizontal(|ui| {
                let w = chip_width(ui, BusKind::ALL.len());
                for b in BusKind::ALL {
                    if chip(ui, b.name(), None, st.bus == b, theme::GREEN, w).clicked() && st.bus != b {
                        st.bus = b;
                        changed = true;
                    }
                }
            });
            match st.bus {
                BusKind::Uart => {
                    ui.horizontal(|ui| {
                        ui.label(RichText::new(l!("Швидкість", "Baud")).color(secondary));
                        let edit = egui::TextEdit::singleline(&mut st.baud_text).hint_text(l!("авто", "auto")).desired_width(90.0);
                        if ui.add(edit).changed() {
                            let baud = st.baud_text.trim().parse::<i64>().unwrap_or(0).max(0);
                            if baud != st.uart_baud {
                                st.uart_baud = baud;
                                changed = true;
                            }
                        }
                        if let (Some(b), 0) = (st.decoded_baud, st.uart_baud) {
                            ui.label(RichText::new(format!("≈ {b}")).font(theme::digits(11.0)));
                        }
                    });
                    ui.horizontal(|ui| {
                        ui.label(l!("Парність", "Parity"));
                        let name = |p: Parity| match p {
                            Parity::None => "8N1",
                            Parity::Even => "8E1",
                            Parity::Odd => "8O1",
                        };
                        egui::ComboBox::from_id_salt("scope-parity").selected_text(name(st.uart_parity)).show_ui(ui, |ui| {
                            for p in Parity::ALL {
                                changed |= ui.selectable_value(&mut st.uart_parity, p, name(p)).changed();
                            }
                        });
                    });
                    changed |= ui.checkbox(&mut st.uart_invert, l!("Інверсія", "Inverted")).changed();
                    caption(ui, l!("Дані на CH1.", "Data on CH1."));
                }
                BusKind::I2c => caption(ui, "SCL = CH1, SDA = CH2"),
                BusKind::Spi => {
                    ui.horizontal(|ui| {
                        ui.label("SPI mode");
                        egui::ComboBox::from_id_salt("scope-spi").selected_text(st.spi_mode.to_string()).show_ui(ui, |ui| {
                            for m in 0..4 {
                                changed |= ui.selectable_value(&mut st.spi_mode, m, m.to_string()).changed();
                            }
                        });
                    });
                    caption(ui, "CLK = CH1, MOSI = CH2");
                }
            }
            if ui.button(l!("Декодувати", "Decode")).clicked() {
                changed = true;
            }
            caption(ui, &format!("{} {}", st.decoded.len(), l!("кадрів", "frames")));
            if demo {
                let current = model.session.demo_device().lock().map(|d| d.signal.clone()).unwrap_or_default();
                ui.horizontal(|ui| {
                    ui.label(l!("Демо-сигнал", "Demo signal"));
                    egui::ComboBox::from_id_salt("scope-demo-signal").selected_text(current.as_str()).show_ui(ui, |ui| {
                        for s in SIGNALS {
                            if ui.selectable_label(current == s, s).clicked() {
                                demo_pick = Some(s);
                            }
                        }
                    });
                });
            }
        });
    }
    if changed {
        model.scope.analyse();
    }
    if let Some(s) = demo_pick {
        model.run(format!("DEMO:SIGNAL {s}"));
    }
}

pub fn mask(ui: &mut egui::Ui, st: &mut ScopeState) {
    panel(ui, Some(l!("Маска «годен / брак»", "Pass / fail mask")), |ui| {
        ui.horizontal(|ui| {
            ui.label(RichText::new(l!("Допуск, мВ", "Tolerance, mV")).color(theme::secondary(ui)));
            number_field(ui, &mut st.mask_tol, 1.0);
        });
        ui.horizontal(|ui| {
            if ui.add_enabled(st.capture.is_some(), egui::Button::new(l!("Вчити зразок", "Learn"))).clicked() {
                if let Some(c) = &st.capture {
                    st.mask.learn(&c.ch1, st.mask_tol, 2);
                }
            }
            if ui.button(l!("Скинути", "Reset")).clicked() {
                st.mask.reset();
            }
        });
        if st.mask.mask().is_some() {
            let fail = st.mask.last().is_some_and(|r| !r.pass());
            ui.horizontal(|ui| {
                let (text, color) = if fail { (l!("БРАК", "FAIL"), theme::RED) } else { (l!("ГОДЕН", "PASS"), theme::GREEN) };
                ui.label(RichText::new(text).size(15.0).strong().color(color));
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                    let counts = format!("✓ {}   ✗ {}", st.mask.passed(), st.mask.failed());
                    ui.label(RichText::new(counts).font(theme::digits(13.0)));
                });
            });
        }
    });
}

pub fn refs(ui: &mut egui::Ui, model: &mut Model) {
    let mut export = None;
    let mut import = false;
    {
        let st = &mut model.scope;
        panel(ui, Some(l!("Опорні сигнали", "References")), |ui| {
            ui.horizontal(|ui| {
                for slot in RefSlot::ALL {
                    let b = egui::Button::new(format!("→ REF {}", slot.as_str()));
                    if ui.add_enabled(st.capture.is_some(), b).clicked() {
                        if let Some(c) = &st.capture {
                            st.refs.save(slot, c, "", std::time::SystemTime::now());
                        }
                    }
                }
            });
            ui.horizontal(|ui| {
                ui.checkbox(&mut st.refs.visible, l!("Показувати", "Show"));
                if ui.add_enabled(st.refs.any(), egui::Button::new(l!("Очистити", "Clear"))).clicked() {
                    st.refs.clear(None);
                }
            });
            ui.horizontal(|ui| {
                if ui.add_enabled(st.refs.any(), egui::Button::new(l!("Експорт", "Export"))).clicked() {
                    export = Some(st.refs.json_string());
                }
                if ui.button(l!("Імпорт…", "Import…")).clicked() {
                    import = true;
                }
            });
        });
    }
    if let Some(json) = export {
        model.save_file(json.into_bytes(), "openscope-refs.json", &["json"]);
    }
    if import {
        let Some(path) = rfd::FileDialog::new().add_filter("JSON", &["json"]).pick_file() else { return };
        match std::fs::read(&path) {
            Ok(data) => {
                if let Err(e) = model.scope.refs.load_json(&data) {
                    model.flash(&e.to_string(), true);
                }
            }
            Err(e) => model.flash(&e.to_string(), true),
        }
    }
}

pub fn export(ui: &mut egui::Ui, model: &mut Model) {
    let mut save: Option<(Vec<u8>, String, &[&str])> = None;
    {
        let st = &model.scope;
        panel(ui, Some(l!("Експорт", "Export")), |ui| {
            ui.add_enabled_ui(st.capture.is_some(), |ui| {
                ui.horizontal(|ui| {
                    if ui.button("CSV").clicked() {
                        if let Some(d) = &st.csv {
                            save = Some((d.clone(), "capture.csv".into(), &["csv"]));
                        }
                    }
                    for ch in 0..2 {
                        if ui.button(format!("PWL CH{}", ch + 1)).clicked() {
                            if let Some(c) = &st.capture {
                                let text = pwl::to_pwl(if ch == 0 { &c.ch1 } else { &c.ch2 }, c.sample_ns, 1);
                                save = Some((text.into_bytes(), format!("capture-ch{}.pwl", ch + 1), &["pwl", "txt"]));
                            }
                        }
                    }
                });
            });
            if !st.bode.is_empty() && ui.button("Bode CSV").clicked() {
                let mut text = String::from("freq_hz,gain_db,phase_deg\n");
                for p in &st.bode {
                    text += &format!("{},{},{}\n", p.hz, p.db, p.deg);
                }
                save = Some((text.into_bytes(), "bode.csv".into(), &["csv"]));
            }
            caption(
                ui,
                l!(
                    "PWL — джерело для LTspice / ngspice: V1 in 0 PWL file=capture.pwl",
                    "PWL is a source for LTspice / ngspice: V1 in 0 PWL file=capture.pwl"
                ),
            );
        });
    }
    if let Some((data, name, ext)) = save {
        model.save_file(data, &name, ext);
    }
}
