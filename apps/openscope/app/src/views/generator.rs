// Signal generator: waveform, frequency, amplitude, duty and the output,
// presets, the servo tester and the arbitrary-waveform upload (LTspice PWL or
// CSV -> ARB:LOAD on firmware u9).
use crate::model::Model;
use crate::theme::{self, chip, chip_width, panel, panel_with};
use crate::views::widget::format_hz;
use crate::l;
use eframe::egui::{self, RichText};
use egui_plot::{Line, Plot, PlotPoints};
use openscope_core::analysis::pwl::{self, PwlPoint};
use openscope_core::analysis::servo;
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::GenState;
use openscope_core::protocol::units;
use std::time::Instant;

pub struct GeneratorState {
    wave: String,
    freq: String,
    unit: f64,
    amp: f64,
    duty: f64,
    /// The meter's generator state the fields were last loaded from.
    loaded: Option<GenState>,
    seen_connected: bool,
    servo_pulse: f64,
    servo_on: bool,
    servo_sweep: Option<Instant>,
    servo_next: Instant,
    arb_name: String,
    arb_points: Vec<PwlPoint>,
    arb_n: usize,
    arb_freq_from_file: bool,
    arb_save: bool,
    arb_progress: Option<f64>,
    arb_progress_shared: std::sync::Arc<std::sync::Mutex<f64>>,
}

impl Default for GeneratorState {
    fn default() -> Self {
        GeneratorState {
            wave: "SINE".into(),
            freq: "1".into(),
            unit: 1e3,
            amp: 3.3,
            duty: 50.0,
            loaded: None,
            seen_connected: false,
            servo_pulse: servo::CENTER_MS,
            servo_on: false,
            servo_sweep: None,
            servo_next: Instant::now(),
            arb_name: String::new(),
            arb_points: Vec::new(),
            arb_n: pwl::ARB_DEFAULT,
            arb_freq_from_file: true,
            arb_save: false,
            arb_progress: None,
            arb_progress_shared: Default::default(),
        }
    }
}

const PRESETS: [(&str, &str, f64, f64, f64); 6] = [
    ("1 kHz SINE 1 Vpp", "SINE", 1000.0, 1.0, 50.0),
    ("50 Hz SINE", "SINE", 50.0, 3.3, 50.0),
    ("10 kHz SQUARE", "SQUARE", 10_000.0, 3.3, 50.0),
    ("PWM 25 kHz 30 %", "SQUARE", 25_000.0, 3.3, 30.0),
    ("1 MHz SINE", "SINE", 1_000_000.0, 3.3, 50.0),
    ("NOISE", "NOISE", 1000.0, 3.3, 50.0),
];

impl GeneratorState {
    fn set_freq(&mut self, hz: f64) {
        self.unit = if hz >= 1e6 {
            1e6
        } else if hz >= 1e3 {
            1e3
        } else {
            1.0
        };
        self.freq = units::trimmed(hz / self.unit);
    }

    fn load(&mut self, g: &GenState) {
        self.wave = g.wave.clone();
        self.set_freq(g.freq_hz);
        self.amp = g.amp_volts;
        self.duty = g.duty_percent as f64;
        self.loaded = Some(g.clone());
    }
}

/// Sends the commands in order, stops at the first error; `done` on success.
fn run_all(model: &Model, commands: Vec<String>, done: impl FnOnce(&mut Model) + Send + 'static) {
    let s = model.session.clone();
    model.spawn(
        async move {
            for c in commands {
                s.send(&c).await?;
            }
            Ok::<(), openscope_core::Error>(())
        },
        move |m, r| match r {
            Ok(()) => done(m),
            Err(e) => m.flash(&e.to_string(), true),
        },
    );
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    // load the meter's settings once per connection, and after each change
    if model.st.connected() != model.generator.seen_connected {
        model.generator.seen_connected = model.st.connected();
        if model.st.connected() {
            model.refresh_device_state();
        }
    }
    if let Some(g) = model.gen.clone() {
        if model.generator.loaded.as_ref() != Some(&g) {
            model.generator.load(&g);
        }
    }
    servo_tick(model);
    let side = 330.0;
    ui.horizontal_top(|ui| {
        ui.vertical(|ui| {
            ui.set_width((ui.available_width() - side - 14.0).max(500.0));
            waveform(ui, model);
            ui.add_space(6.0);
            settings(ui, model);
            ui.add_space(6.0);
            arb(ui, model);
        });
        ui.add_space(6.0);
        ui.vertical(|ui| {
            ui.set_width(side);
            servo_panel(ui, model);
            ui.add_space(6.0);
            panel(ui, Some(l!("Підказка", "Hint")), |ui| {
                ui.label(
                    RichText::new(l!(
                        "Зміни застосовуються кнопкою «Застосувати». Вихід генератора — роз’єм GEN на приладі; амплітуда від піку до піку до 3.3 В. Під час розгортки Bode генератор зайнятий.",
                        "Changes apply with “Apply”. The output is the GEN socket; amplitude peak to peak up to 3.3 V. The generator is busy during a Bode sweep."
                    ))
                    .color(theme::secondary(ui)),
                );
            });
        });
    });
}

fn waveform(ui: &mut egui::Ui, model: &mut Model) {
    let summary = model
        .gen
        .as_ref()
        .map(|g| format!("{} · {} · {:.1} Vpp", g.wave, format_hz(g.freq_hz), g.amp_volts))
        .unwrap_or_default();
    panel_with(
        ui,
        Some(l!("Форма", "Waveform")),
        |ui| {
            ui.label(RichText::new(summary).small().color(theme::secondary(ui)));
        },
        |ui| {
            let w = chip_width(ui, 8);
            for row in cmd::WAVES.chunks(8) {
                ui.horizontal(|ui| {
                    for wave in row {
                        if chip(ui, wave, None, model.generator.wave == *wave, theme::VIOLET, w).clicked() {
                            model.generator.wave = wave.to_string();
                        }
                    }
                });
            }
        },
    );
}

fn settings(ui: &mut egui::Ui, model: &mut Model) {
    let connected = model.st.connected();
    panel(ui, Some(l!("Параметри", "Settings")), |ui| {
        ui.add_enabled_ui(connected, |ui| {
            let g = &mut model.generator;
            let mut submit = false;
            ui.horizontal(|ui| {
                ui.vertical(|ui| {
                    ui.label(RichText::new(l!("Частота", "Frequency")).small().color(theme::secondary(ui)));
                    ui.horizontal(|ui| {
                        let r = ui.add(egui::TextEdit::singleline(&mut g.freq).font(theme::digits(20.0)).desired_width(130.0));
                        submit |= r.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
                        egui::ComboBox::from_id_salt("gen-unit")
                            .width(70.0)
                            .selected_text(match g.unit {
                                u if u >= 1e6 => "MHz",
                                u if u >= 1e3 => "kHz",
                                _ => "Hz",
                            })
                            .show_ui(ui, |ui| {
                                ui.selectable_value(&mut g.unit, 1.0, "Hz");
                                ui.selectable_value(&mut g.unit, 1e3, "kHz");
                                ui.selectable_value(&mut g.unit, 1e6, "MHz");
                            });
                    });
                });
                ui.add_space(12.0);
                ui.vertical(|ui| {
                    ui.label(RichText::new(l!("Амплітуда, Vpp", "Amplitude, Vpp")).small().color(theme::secondary(ui)));
                    ui.add(egui::Slider::new(&mut g.amp, 0.1..=3.3).step_by(0.1).fixed_decimals(1));
                });
                ui.add_space(12.0);
                ui.vertical(|ui| {
                    ui.label(RichText::new(l!("Заповнення, %", "Duty, %")).small().color(theme::secondary(ui)));
                    let duty_on = ["SQUARE", "TRI", "SINK", "ARB"].contains(&g.wave.as_str());
                    ui.add_enabled(duty_on, egui::Slider::new(&mut g.duty, 1.0..=100.0).step_by(1.0).fixed_decimals(0));
                });
            });
            ui.horizontal(|ui| {
                let apply = egui::Button::new(RichText::new(l!("Застосувати", "Apply")).strong()).fill(theme::VIOLET);
                if ui.add(apply).clicked() || submit || ui.input(|i| i.modifiers.command && i.key_pressed(egui::Key::Enter)) {
                    apply_settings(model);
                }
                let out = model.gen.as_ref().is_some_and(|g| g.output);
                let text = if out { l!("Вихід увімк.", "Output on") } else { l!("Вихід вимк.", "Output off") };
                let color = if out { theme::GREEN } else { theme::secondary(ui) };
                if ui.add(egui::Button::new(RichText::new(format!("⏻ {text}")).color(color))).clicked() {
                    model.run_refresh(cmd::gen_out(!out));
                }
            });
            ui.separator();
            ui.horizontal_wrapped(|ui| {
                for (name, wave, hz, amp, duty) in PRESETS {
                    if ui.small_button(name).clicked() {
                        let g = &mut model.generator;
                        g.wave = wave.into();
                        g.set_freq(hz);
                        g.amp = amp;
                        g.duty = duty;
                        apply_settings(model);
                    }
                }
            });
        });
    });
}

fn apply_settings(model: &mut Model) {
    let g = &model.generator;
    let Ok(f) = g.freq.trim().replace(',', ".").parse::<f64>() else {
        model.flash(l!("Частота — число", "Frequency must be a number"), true);
        return;
    };
    let hz = f * g.unit;
    if !(1.0..=2_000_000.0).contains(&hz) || f <= 0.0 {
        model.flash(l!("Частота 1 Гц … 2 МГц", "Frequency 1 Hz … 2 MHz"), true);
        return;
    }
    let commands = vec![cmd::gen_wave(&g.wave), cmd::gen_freq(hz), cmd::gen_amp(g.amp), cmd::gen_duty(g.duty)];
    run_all(model, commands, |m| {
        m.refresh_device_state();
        m.flash(l!("Застосовано", "Applied"), false);
    });
}

fn servo_panel(ui: &mut egui::Ui, model: &mut Model) {
    let connected = model.st.connected();
    let mut toggled = None;
    let mut on = model.generator.servo_on;
    panel_with(
        ui,
        Some(l!("Тестер серво", "Servo tester")),
        |ui| {
            if ui.add_enabled_ui(connected, |ui| theme::switch(ui, &mut on)).inner.changed() {
                toggled = Some(on);
            }
        },
        |ui| {
            ui.add_enabled_ui(connected, |ui| {
                let g = &mut model.generator;
                let mut apply = false;
                ui.horizontal(|ui| {
                    let r = ui.add(egui::Slider::new(&mut g.servo_pulse, servo::MIN_MS..=servo::MAX_MS).step_by(0.01).show_value(false));
                    apply |= r.drag_stopped() || (r.changed() && !r.dragged());
                    ui.label(RichText::new(format!("{:.2} ms", g.servo_pulse)).font(theme::digits(16.0)));
                });
                ui.horizontal(|ui| {
                    for (label, ms) in [("1.0 ms", 1.0), (l!("центр", "center"), servo::CENTER_MS), ("2.0 ms", 2.0)] {
                        if ui.small_button(label).clicked() {
                            g.servo_pulse = ms;
                            apply = true;
                        }
                    }
                    let mut sweep = g.servo_sweep.is_some();
                    if ui.toggle_value(&mut sweep, l!("качання", "sweep")).changed() {
                        g.servo_sweep = sweep.then(Instant::now);
                    }
                });
                if let Some(s) = servo::settings(g.servo_pulse) {
                    ui.label(
                        RichText::new(format!(
                            "{} Hz · {} % · {:.0} µs (±{:.0} µs)",
                            s.freq_hz,
                            s.duty,
                            s.pulse_ms * 1000.0,
                            s.error_us
                        ))
                        .small()
                        .color(theme::secondary(ui)),
                    );
                }
                ui.label(
                    RichText::new(l!(
                        "Імпульс 0.5–2.5 мс; частота кадрів 40–60 Гц підбирається так, щоб імпульс був точним при цілому заповненні. Сигнал серво — з GEN, мінус — спільний.",
                        "Pulse 0.5–2.5 ms; the frame rate (40–60 Hz) is chosen so the pulse is exact with a whole-percent duty. Servo signal from GEN, common ground."
                    ))
                    .small()
                    .color(theme::secondary(ui)),
                );
                if apply {
                    servo_apply(model);
                }
            });
        },
    );
    if let Some(on) = toggled {
        model.generator.servo_on = on;
        if on {
            servo_apply(model);
        }
        model.run_refresh(cmd::gen_out(on));
    }
}

fn servo_apply(model: &Model) {
    let g = &model.generator;
    if !g.servo_on {
        return;
    }
    let Some(s) = servo::settings(g.servo_pulse) else { return };
    run_all(
        model,
        vec![cmd::gen_wave("SQUARE"), cmd::gen_freq(s.freq_hz as f64), cmd::gen_duty(s.duty as f64)],
        |_| {},
    );
}

/// The servo sweep: a new pulse every 200 ms.
fn servo_tick(model: &mut Model) {
    let Some(t0) = model.generator.servo_sweep else { return };
    if Instant::now() < model.generator.servo_next {
        return;
    }
    model.generator.servo_next = Instant::now() + std::time::Duration::from_millis(200);
    model.generator.servo_pulse = servo::sweep_pulse(t0.elapsed().as_secs_f64());
    servo_apply(model);
    model.ctx.request_repaint_after(std::time::Duration::from_millis(200));
}

fn arb(ui: &mut egui::Ui, model: &mut Model) {
    if model.generator.arb_progress.is_some() {
        model.generator.arb_progress = Some(*model.generator.arb_progress_shared.lock().unwrap());
    }
    let values = if model.generator.arb_points.is_empty() {
        Vec::new()
    } else {
        pwl::resample(&model.generator.arb_points, model.generator.arb_n)
    };
    let bytes = pwl::to_arb_bytes(&values).bytes;
    panel(ui, Some(l!("Довільна форма (ARB)", "Arbitrary waveform (ARB)")), |ui| {
        ui.label(
            RichText::new(l!(
                "LTspice PWL або CSV (один стовпець — відліки, два — час і значення) → буфер ARB генератора. Потрібна прошивка u9.",
                "LTspice PWL or CSV (one column: samples, two: time and value) → the generator's ARB buffer. Needs firmware u9."
            ))
            .small()
            .color(theme::secondary(ui)),
        );
        ui.horizontal_top(|ui| {
            let pts: Vec<[f64; 2]> = bytes.iter().enumerate().map(|(i, b)| [i as f64, *b as f64]).collect();
            let empty = pts.is_empty();
            ui.vertical(|ui| {
                ui.set_width((ui.available_width() - 230.0).max(200.0));
                Plot::new("arb-preview")
                    .height(110.0)
                    .include_y(0.0)
                    .include_y(255.0)
                    .show_axes(false)
                    .show_background(false)
                    .show_grid(false)
                    .allow_drag(false)
                    .allow_zoom(false)
                    .allow_scroll(false)
                    .show(ui, |p| {
                        if !empty {
                            p.line(Line::new("arb", PlotPoints::from(pts)).color(theme::VIOLET));
                        }
                    });
                if empty {
                    ui.label(RichText::new(l!("Виберіть файл", "Choose a file")).color(theme::secondary(ui)));
                }
            });
            ui.vertical(|ui| {
                let g = &mut model.generator;
                egui::ComboBox::from_label(l!("Точок", "Points")).selected_text(g.arb_n.to_string()).show_ui(ui, |ui| {
                    for n in [256, 512, 1024, 2048] {
                        ui.selectable_value(&mut g.arb_n, n, n.to_string());
                    }
                });
                ui.checkbox(&mut g.arb_freq_from_file, l!("частота з файлу", "frequency from the file"));
                ui.checkbox(&mut g.arb_save, l!("зберегти на диск приладу", "save to the meter's drive"));
            });
        });
        ui.horizontal(|ui| {
            if ui.button(l!("Файл…", "File…")).clicked() {
                pick(model);
            }
            ui.label(RichText::new(&model.generator.arb_name).small().color(theme::secondary(ui)));
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                let g = &model.generator;
                let can = !g.arb_points.is_empty() && model.st.caps.u9 && g.arb_progress.is_none();
                if ui.add_enabled(can, egui::Button::new(RichText::new(l!("Завантажити", "Upload")).strong())).clicked() {
                    upload(model, bytes.clone());
                }
                if let Some(p) = model.generator.arb_progress {
                    ui.add(egui::ProgressBar::new(p as f32).desired_width(100.0));
                    ui.ctx().request_repaint_after(std::time::Duration::from_millis(100));
                }
            });
        });
    });
}

fn pick(model: &mut Model) {
    let Some(path) = rfd::FileDialog::new().add_filter("PWL / CSV", &["pwl", "csv", "txt"]).pick_file() else { return };
    let text = match std::fs::read_to_string(&path) {
        Ok(t) => t,
        Err(e) => return model.flash(&e.to_string(), true),
    };
    let csv = path.extension().is_some_and(|e| e.eq_ignore_ascii_case("csv"));
    match if csv { pwl::from_csv(&text) } else { pwl::from_pwl(&text) } {
        Ok(points) => {
            model.generator.arb_points = points;
            model.generator.arb_name = path.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default();
        }
        Err(e) => model.flash(&e.to_string(), true),
    }
}

fn upload(model: &mut Model, bytes: Vec<u8>) {
    let g = &mut model.generator;
    g.arb_progress = Some(0.0);
    *g.arb_progress_shared.lock().unwrap() = 0.0;
    let shared = g.arb_progress_shared.clone();
    let save = g.arb_save;
    let freq = if g.arb_freq_from_file { pwl::period_of(&g.arb_points).filter(|p| *p > 0.0) } else { None };
    let s = model.session.clone();
    let ctx = model.ctx.clone();
    model.spawn(
        async move {
            let progress = move |p: f64| {
                *shared.lock().unwrap() = p;
                ctx.request_repaint();
            };
            let saved = s.upload_arb(&bytes, save, Some(&progress)).await?;
            if let Some(period) = freq {
                s.send(&cmd::gen_freq((1.0 / period).clamp(1.0, 2_000_000.0))).await?;
            }
            Ok::<String, openscope_core::Error>(saved)
        },
        |m, r| {
            m.generator.arb_progress = None;
            match r {
                Ok(saved) => {
                    let mut text = l!("Форму завантажено", "Waveform uploaded").to_string();
                    if !saved.is_empty() {
                        text += &format!(" · {saved}");
                    }
                    m.flash(&text, false);
                    m.refresh_device_state();
                }
                Err(e) => m.flash(&e.to_string(), true),
            }
        },
    );
}
