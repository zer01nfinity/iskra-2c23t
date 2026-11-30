// Oscilloscope: live capture (WAVE?), signal / spectrum / Bode / XY & V-I /
// power / bus decoder views, measurements, pass-fail mask, reference
// waveforms and exports (CSV, LTspice PWL).
//
// Snapshot options (like the Swift app): `--live` starts the live capture,
// `--scope=signal|spectrum|bode|xy|power|decoder` picks the view.
#[path = "scope_panels.rs"]
mod panels;
#[path = "scope_plot.rs"]
mod plot;

use crate::model::Model;
use crate::theme::{self, chip, chip_width, panel};
use crate::l;
use eframe::egui::{self, Align, Layout, RichText};
use openscope_core::analysis::bus_decoder::{self, DecodedFrame, Parity, SpiOptions, UartOptions};
use openscope_core::analysis::mask::MaskTester;
use openscope_core::analysis::references::RefStore;
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::{BodePoint, WaveCapture};
use openscope_core::protocol::units;
use std::time::{Duration, Instant};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ScopeMode {
    #[default]
    Signal,
    Spectrum,
    Bode,
    Xy,
    Power,
    Decoder,
}

impl ScopeMode {
    pub const ALL: [ScopeMode; 6] =
        [ScopeMode::Signal, ScopeMode::Spectrum, ScopeMode::Bode, ScopeMode::Xy, ScopeMode::Power, ScopeMode::Decoder];

    pub fn title(self) -> &'static str {
        match self {
            ScopeMode::Signal => l!("Сигнал", "Signal"),
            ScopeMode::Spectrum => l!("Спектр", "Spectrum"),
            ScopeMode::Bode => "Bode",
            ScopeMode::Xy => "XY / V-I",
            ScopeMode::Power => l!("Потужність", "Power"),
            ScopeMode::Decoder => l!("Декодер", "Decoder"),
        }
    }

    fn from_arg(s: &str) -> Option<ScopeMode> {
        Some(match s {
            "signal" => ScopeMode::Signal,
            "spectrum" => ScopeMode::Spectrum,
            "bode" => ScopeMode::Bode,
            "xy" => ScopeMode::Xy,
            "power" => ScopeMode::Power,
            "decoder" => ScopeMode::Decoder,
            _ => return None,
        })
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum BusKind {
    #[default]
    Uart,
    I2c,
    Spi,
}

impl BusKind {
    pub const ALL: [BusKind; 3] = [BusKind::Uart, BusKind::I2c, BusKind::Spi];

    pub fn name(self) -> &'static str {
        match self {
            BusKind::Uart => "UART",
            BusKind::I2c => "I²C",
            BusKind::Spi => "SPI",
        }
    }
}

/// What the section keeps between frames (stored in `Model`).
pub struct ScopeState {
    pub mode: ScopeMode,
    pub capture: Option<WaveCapture>,
    pub csv: Option<Vec<u8>>,
    pub bode: Vec<BodePoint>,
    pub live: bool,
    pub show: [bool; 2],
    pub mask: MaskTester,
    pub mask_tol: f64,
    pub refs: RefStore,
    pub shunt_ohm: f64,
    pub probe: f64,
    /// 100 Ω shunt -> 10 mA per volt.
    pub amps_per_volt: f64,
    pub bus: BusKind,
    /// 0 = auto.
    pub uart_baud: i64,
    pub baud_text: String,
    pub uart_invert: bool,
    pub uart_parity: Parity,
    pub spi_mode: i64,
    pub decoded: Vec<DecodedFrame>,
    pub decoded_baud: Option<i64>,
    // the live loop and device syncing
    busy: bool,
    next_at: Option<Instant>,
    misses: u32,
    was_live: bool,
    demo_sent: Option<&'static str>,
    run_key: Option<(bool, String)>,
    started: bool,
}

impl Default for ScopeState {
    fn default() -> Self {
        ScopeState {
            mode: ScopeMode::Signal,
            capture: None,
            csv: None,
            bode: Vec::new(),
            live: false,
            show: [true, true],
            mask: MaskTester::new(),
            mask_tol: 100.0,
            refs: RefStore::new(),
            shunt_ohm: 100.0,
            probe: 1.0,
            amps_per_volt: 0.01,
            bus: BusKind::Uart,
            uart_baud: 0,
            baud_text: String::new(),
            uart_invert: false,
            uart_parity: Parity::None,
            spi_mode: 0,
            decoded: Vec::new(),
            decoded_baud: None,
            busy: false,
            next_at: None,
            misses: 0,
            was_live: false,
            demo_sent: None,
            run_key: None,
            started: false,
        }
    }
}

impl ScopeState {
    /// Mask check (signal view) and bus decoding (decoder view) of the capture.
    pub fn analyse(&mut self) {
        let Some(c) = &self.capture else { return };
        if self.mode == ScopeMode::Signal && self.mask.mask().is_some() {
            self.mask.check(&c.ch1);
        }
        if self.mode == ScopeMode::Decoder {
            match self.bus {
                BusKind::Uart => {
                    let o = UartOptions { baud: self.uart_baud, invert: self.uart_invert, parity: self.uart_parity, levels: None };
                    let d = bus_decoder::decode_uart(&c.ch1, c.sample_ns, &o);
                    self.decoded = d.frames;
                    self.decoded_baud = d.baud;
                }
                BusKind::I2c => {
                    self.decoded = bus_decoder::decode_i2c(&c.ch1, &c.ch2, None);
                    self.decoded_baud = None;
                }
                BusKind::Spi => {
                    self.decoded = bus_decoder::decode_spi(&c.ch1, &c.ch2, &SpiOptions::mode(self.spi_mode, false)).frames;
                    self.decoded_baud = None;
                }
            }
        }
    }

    fn set_capture(&mut self, w: WaveCapture, csv: Vec<u8>) {
        self.capture = Some(w);
        self.csv = Some(csv);
        self.analyse();
    }

    /// The demo meter feeds whatever the selected view needs.
    fn demo_signal(&self) -> &'static str {
        match self.mode {
            ScopeMode::Xy => "VI",
            ScopeMode::Power => "POWER",
            ScopeMode::Decoder => match self.bus {
                BusKind::Uart => "UART",
                BusKind::I2c => "I2C",
                BusKind::Spi => "SPI",
            },
            _ => "WAVE",
        }
    }
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    start(model);
    sync(model);
    live_tick(model);
    if model.st.connected() && ui.ctx().input_mut(|i| i.consume_key(egui::Modifiers::COMMAND, egui::Key::R)) {
        capture_once(model);
    }

    let side = 330.0;
    ui.horizontal_top(|ui| {
        let left = (ui.available_width() - side - 14.0).max(420.0);
        ui.vertical(|ui| {
            ui.set_width(left);
            toolbar(ui, model);
            ui.add_space(2.0);
            let decoded = model.scope.mode == ScopeMode::Decoder && !model.scope.decoded.is_empty();
            let reserve = if decoded { 150.0 } else { 8.0 };
            let height = (ui.clip_rect().bottom() - ui.cursor().top() - reserve).max(420.0);
            plot::show(ui, &model.scope, egui::vec2(left, height));
            if decoded {
                ui.add_space(2.0);
                panel(ui, Some(l!("Кадри", "Frames")), |ui| {
                    let text = bus_decoder::frames_text(&model.scope.decoded);
                    ui.add(egui::Label::new(RichText::new(text).font(theme::digits(12.5))).wrap().selectable(true));
                });
            }
        });
        ui.add_space(6.0);
        ui.vertical(|ui| {
            ui.set_width(side);
            panels::measurements(ui, &model.scope);
            ui.add_space(6.0);
            match model.scope.mode {
                ScopeMode::Xy => panels::vi(ui, model),
                ScopeMode::Power => panels::power(ui, model),
                ScopeMode::Decoder => panels::decoder(ui, model),
                ScopeMode::Bode => bode_panel(ui, model),
                _ => {}
            }
            if model.scope.mode == ScopeMode::Signal {
                panels::mask(ui, &mut model.scope);
                ui.add_space(6.0);
                panels::refs(ui, model);
            }
            ui.add_space(6.0);
            panels::export(ui, model);
        });
    });
}

/// First frame: the snapshot options.
fn start(model: &mut Model) {
    if model.scope.started {
        return;
    }
    model.scope.started = true;
    let args: Vec<String> = std::env::args().collect();
    if args.iter().any(|a| a == "--live") {
        model.scope.live = true;
    }
    if let Some(m) = args.iter().find_map(|a| a.strip_prefix("--scope=")).and_then(ScopeMode::from_arg) {
        set_mode(model, m);
    }
}

pub(super) fn set_mode(model: &mut Model, m: ScopeMode) {
    if model.scope.mode == m {
        return;
    }
    model.scope.mode = m;
    if m == ScopeMode::Bode {
        load_bode(model);
    }
    model.scope.analyse();
}

/// RUN state when the meter's screen changes; the demo signal for the view.
fn sync(model: &mut Model) {
    let connected = model.st.connected();
    let key = (connected, model.st.screen.clone());
    if model.scope.run_key.as_ref() != Some(&key) {
        model.scope.run_key = Some(key);
        refresh_run(model);
    }
    if !(connected && model.st.demo) {
        model.scope.demo_sent = None;
        return;
    }
    let want = model.scope.demo_signal();
    if model.scope.demo_sent != Some(want) {
        model.scope.demo_sent = Some(want);
        model.run(format!("DEMO:SIGNAL {want}"));
    }
}

fn refresh_run(model: &mut Model) {
    if !model.st.connected() || model.st.screen != "SCOPE" {
        model.scope_running = None;
        return;
    }
    let s = model.session.clone();
    model.spawn(async move { s.send(cmd::SCOPE_RUN_QUERY).await }, |m, r| {
        m.scope_running = Some(r.is_ok_and(|r| r == "1"));
    });
}

fn ensure_scope_screen(model: &Model) {
    if model.st.screen != "SCOPE" {
        model.run(cmd::set_screen("SCOPE"));
    }
}

fn capture_once(model: &mut Model) {
    ensure_scope_screen(model);
    let s = model.session.clone();
    model.spawn(async move { s.wave().await }, |m, r| match r {
        Ok((w, csv)) => m.scope.set_capture(w, csv),
        Err(e) => m.flash(&e.to_string(), true),
    });
}

/// One WAVE? at a time, 150 ms apart, while Live is on (and the section open).
fn live_tick(model: &mut Model) {
    let active = model.scope.live && model.st.connected();
    if active && !model.scope.was_live {
        ensure_scope_screen(model);
        model.scope.misses = 0;
    }
    model.scope.was_live = active;
    if !active || model.scope.busy {
        return;
    }
    let now = Instant::now();
    if let Some(at) = model.scope.next_at.filter(|at| *at > now) {
        model.ctx.request_repaint_after(at - now);
        return;
    }
    model.scope.busy = true;
    let s = model.session.clone();
    model.spawn(async move { s.wave().await }, |m, r| {
        m.scope.busy = false;
        m.scope.next_at = Some(Instant::now() + Duration::from_millis(150));
        m.ctx.request_repaint_after(Duration::from_millis(150));
        match r {
            Ok((w, csv)) => {
                if m.scope.live {
                    m.scope.set_capture(w, csv);
                }
                m.scope.misses = 0;
            }
            Err(e) => {
                m.scope.misses += 1; // no frame yet after a settings change
                if m.scope.misses > 12 {
                    m.scope.live = false;
                    m.flash(&e.to_string(), true);
                }
            }
        }
    });
}

fn load_bode(model: &mut Model) {
    let s = model.session.clone();
    model.spawn(async move { s.bode().await }, |m, r| match r {
        Ok((points, _)) => m.scope.bode = points,
        Err(e) => m.flash(&e.to_string(), true),
    });
}

fn bode_corner(p: &[BodePoint]) -> Option<f64> {
    let first = p.first()?;
    p.iter().find(|x| x.db <= first.db - 3.0).map(|x| x.hz)
}

pub(super) fn format_hz(hz: f64) -> String {
    units::si(Some(hz), "Hz", 6, false)
}

pub(super) fn caption(ui: &mut egui::Ui, text: &str) {
    let color = theme::secondary(ui);
    ui.add(egui::Label::new(RichText::new(text).small().color(color)).wrap());
}

fn toolbar(ui: &mut egui::Ui, model: &mut Model) {
    let connected = model.st.connected();
    panel(ui, None, |ui| {
        ui.add_enabled_ui(connected, |ui| {
            ui.horizontal(|ui| {
                let w = chip_width(ui, ScopeMode::ALL.len());
                for m in ScopeMode::ALL {
                    if chip(ui, m.title(), None, model.scope.mode == m, theme::CYAN, w).clicked() {
                        set_mode(model, m);
                    }
                }
            });
            ui.horizontal(|ui| {
                ui.checkbox(&mut model.scope.show[0], RichText::new("CH1").color(theme::CH1));
                ui.checkbox(&mut model.scope.show[1], RichText::new("CH2").color(theme::CH2));
                if let Some(c) = &model.scope.capture {
                    let text = format!("{} × {}", c.ch1.len(), units::si4(Some(c.sample_ns * 1e-9), "s"));
                    ui.label(RichText::new(text).font(theme::digits(11.0)).color(theme::secondary(ui)));
                }
                ui.with_layout(Layout::right_to_left(Align::Center), |ui| {
                    if ui.button(l!("Захопити", "Capture")).on_hover_text("⌘R").clicked() {
                        capture_once(model);
                    }
                    let live = model.scope.live;
                    let text = RichText::new(l!("Наживо", "Live")).color(if live { egui::Color32::BLACK } else { ui.visuals().text_color() });
                    let mut b = egui::Button::new(text);
                    if live {
                        b = b.fill(theme::GREEN);
                    }
                    if ui.add(b).clicked() {
                        model.scope.live = !live;
                    }
                    let stopped = model.scope_running == Some(false);
                    let on_scope = model.st.screen == "SCOPE";
                    let label = if stopped { "▶ RUN" } else { "■ STOP" };
                    if ui.add_enabled(on_scope, egui::Button::new(label)).clicked() {
                        model.run_then(cmd::scope_run(stopped), |m, _| refresh_run(m));
                    }
                });
            });
        });
    });
}

fn bode_panel(ui: &mut egui::Ui, model: &mut Model) {
    panel(ui, Some("Bode"), |ui| {
        if ui.button(l!("Оновити з приладу", "Reload from the meter")).clicked() {
            load_bode(model);
        }
        if let Some(f3) = bode_corner(&model.scope.bode) {
            ui.label(RichText::new(format!("{}{}", l!("−3 дБ ≈ ", "−3 dB ≈ "), format_hz(f3))).font(theme::digits(15.0)));
        }
        caption(
            ui,
            l!(
                "Розгортку запускають на приладі: CH1 довго → ГРАФІК BODE.",
                "Start the sweep on the meter: hold CH1 → BODE PLOT."
            ),
        );
    });
}
