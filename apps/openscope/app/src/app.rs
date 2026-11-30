// The window structure. eframe's root viewport is the tray widget (a small
// borderless window shown next to the tray icon); the main window is a child
// viewport. eframe keeps running a hidden root's `logic` and runs its UI
// while a child window is open, so the tray stays live when the main window
// is closed, and the main window can be opened again from the widget.
use crate::model::{Model, Section};
use crate::theme;
use crate::tray::{self, Tray};
use crate::views;
use crate::{i18n, l};
use eframe::egui::{self, Align, Color32, Layout, RichText, ViewportBuilder, ViewportCommand, ViewportId};
use std::time::Duration;

pub const WIDGET_SIZE: [f32; 2] = [340.0, 520.0];

/// Command-line options (also used for the documentation screenshots).
#[derive(Debug, Clone, Default)]
pub struct Options {
    pub section: Option<Section>,
    /// --snapshot=<png>: render the main window after `delay` seconds, save it, quit.
    pub snapshot: Option<std::path::PathBuf>,
    pub delay: f64,
    /// --menubar-preview: the widget inside the main window (for screenshots).
    pub widget_preview: bool,
}

impl Options {
    /// Snapshots run without the tray, with the main UI in one window.
    pub fn single_window(&self) -> bool {
        self.snapshot.is_some()
    }
}

/// The widget inside a window, for screenshots of it.
fn widget_preview(ui: &mut egui::Ui, widget: &mut views::widget::Widget, model: &mut Model) {
    egui::CentralPanel::default().frame(egui::Frame::new().fill(egui::Color32::from_gray(40))).show(ui, |ui| {
        let rect = egui::Rect::from_min_size(egui::pos2(30.0, 30.0), egui::vec2(WIDGET_SIZE[0], WIDGET_SIZE[1]));
        ui.scope_builder(egui::UiBuilder::new().max_rect(rect), |ui| widget_frame(ui, |ui| {
            widget.ui(ui, model);
        }));
    });
}

/// The widget's popover look: rounded, a hairline border.
fn widget_frame(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui)) {
    egui::Frame::new()
        .fill(theme::PANEL_BG)
        .stroke(egui::Stroke::new(1.0, egui::Color32::from_white_alpha(24)))
        .corner_radius(12)
        .inner_margin(14)
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            add(ui);
        });
}

pub struct App {
    model: Model,
    tray: Option<Tray>,
    widget: views::widget::Widget,
    main_open: bool,
    widget_shown: bool,
    widget_focused: bool,
    first_frame: bool,
    quitting: bool,
    options: Options,
    started: std::time::Instant,
    snapshot_requested: bool,
}

impl App {
    pub fn new(cc: &eframe::CreationContext, mut model: Model, options: Options) -> App {
        theme::setup(&cc.egui_ctx);
        let tray = if options.single_window() { None } else { Tray::new(&cc.egui_ctx) };
        if let Some(s) = options.section {
            model.set_section(s);
        }
        crate::views::system::init(&mut model);
        let ctx = cc.egui_ctx.clone();
        model.session.set_notify(Some(std::sync::Arc::new(move || ctx.request_repaint())));
        App {
            model,
            tray,
            widget: views::widget::Widget::default(),
            main_open: true,
            widget_shown: false,
            widget_focused: false,
            first_frame: true,
            quitting: false,
            options,
            started: std::time::Instant::now(),
            snapshot_requested: false,
        }
    }

    fn tray_title(&self) -> (String, String, bool) {
        let st = &self.model.st;
        let held = st.reading.as_ref().is_some_and(|r| r.flags.hold) && st.screen == "DMM";
        if !st.connected() {
            return (String::new(), format!("OpenScope · {}", l!("прилад не підключено", "no meter")), false);
        }
        let tip = format!("OpenScope · {}", st.idn.as_ref().map_or("", |i| i.version.as_str()));
        let title = match (&st.reading, st.screen.as_str()) {
            (Some(r), "DMM") if !r.value.is_empty() => {
                let d = views::reading::describe(r);
                format!(" {} {}", tray::short(&d.text), d.unit)
            }
            (_, "SCOPE") => " OSC".into(),
            (_, "") => String::new(),
            (_, s) => format!(" {s}"),
        };
        (title, tip, held)
    }

    /// Shows the widget under (macOS, Linux top panels) or above (Windows
    /// taskbar) the tray icon.
    fn show_widget(&mut self, ctx: &egui::Context, click: tray::Click) {
        let ppp = ctx.input(|i| i.viewport().native_pixels_per_point).unwrap_or(1.0) as f64;
        let monitor = ctx.input(|i| i.viewport().monitor_size).unwrap_or(egui::vec2(1440.0, 900.0));
        let (x, y) = (click.x / ppp, click.y / ppp);
        let (w, h) = (click.w / ppp, click.h / ppp);
        let [ww, wh] = WIDGET_SIZE;
        let left = (x + w / 2.0 - ww as f64 / 2.0).clamp(8.0, (monitor.x - ww - 8.0).max(8.0) as f64);
        let top = if y < monitor.y as f64 / 2.0 { y + h + 6.0 } else { (y - wh as f64 - 6.0).max(8.0) };
        ctx.send_viewport_cmd(ViewportCommand::OuterPosition(egui::pos2(left as f32, top as f32)));
        ctx.send_viewport_cmd(ViewportCommand::Visible(true));
        ctx.send_viewport_cmd(ViewportCommand::Focus);
        self.widget_shown = true;
        self.widget_focused = false;
        self.model.refresh_device_state();
    }

    fn hide_widget(&mut self, ctx: &egui::Context) {
        if self.widget_shown {
            ctx.send_viewport_cmd(ViewportCommand::Visible(false));
            self.widget_shown = false;
        }
    }

    fn quit(&mut self, ctx: &egui::Context) {
        self.quitting = true;
        ctx.send_viewport_cmd_to(ViewportId::ROOT, ViewportCommand::Close);
    }

    fn main_window(&mut self, ctx: &egui::Context) {
        let mut builder = ViewportBuilder::default()
            .with_title("OpenScope")
            .with_inner_size([1260.0, 840.0])
            .with_min_inner_size([1020.0, 680.0])
            .with_fullsize_content_view(true)
            .with_titlebar_shown(false)
            .with_title_shown(false);
        if let Ok(icon) = eframe::icon_data::from_png_bytes(include_bytes!("../../packaging/icon.png")) {
            builder = builder.with_icon(std::sync::Arc::new(icon));
        }
        let mut close = false;
        ctx.show_viewport_immediate(ViewportId::from_hash_of("openscope-main"), builder, |ui, _| {
            let ctx = ui.ctx().clone();
            if ctx.input(|i| i.viewport().close_requested()) {
                close = true;
            }
            views::main_ui(ui, &mut self.model);
        });
        if close {
            if self.tray.is_some() {
                self.main_open = false;
            } else {
                self.quit(ctx);
            }
        }
    }

    /// --snapshot: save the main window as PNG after the delay, then quit.
    fn snapshot(&mut self, ctx: &egui::Context) {
        let Some(path) = self.options.snapshot.clone() else { return };
        if !self.snapshot_requested && self.started.elapsed().as_secs_f64() >= self.options.delay {
            self.snapshot_requested = true;
            ctx.send_viewport_cmd(ViewportCommand::Screenshot(egui::ScreenshotCallback::new(move |image| {
                let [w, h] = image.size;
                let bytes: Vec<u8> = image.pixels.iter().flat_map(|c| c.to_array()).collect();
                if let Some(buf) = image::RgbaImage::from_raw(w as u32, h as u32, bytes) {
                    if let Err(e) = buf.save(&path) {
                        eprintln!("snapshot: {e}");
                    }
                }
                std::process::exit(0);
            })));
        }
        ctx.request_repaint_after(Duration::from_millis(100));
    }
}

impl eframe::App for App {
    fn logic(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        self.model.drain();
        if let Some(click) = self.tray.as_ref().and_then(Tray::take_click) {
            if self.widget_shown {
                self.hide_widget(ctx);
            } else {
                self.show_widget(ctx, click);
            }
        }
        let (title, tip, held) = self.tray_title();
        if let Some(t) = self.tray.as_mut() {
            t.update(&title, &tip, held);
        }
        if ctx.input(|i| i.viewport().close_requested()) && !self.quitting {
            // the widget is never closed, only hidden
            ctx.send_viewport_cmd(ViewportCommand::CancelClose);
            self.hide_widget(ctx);
        }
        // keep ticking while every window is hidden: the tray title and clicks
        ctx.request_repaint_after(Duration::from_millis(250));
    }

    fn clear_color(&self, visuals: &egui::Visuals) -> [f32; 4] {
        if self.first_frame && !self.options.single_window() {
            [0.0; 4] // the root is shown for one frame by eframe; keep it invisible
        } else {
            let _ = visuals;
            [0.0; 4] // the widget draws its own rounded background
        }
    }

    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = ui.ctx().clone();
        if self.options.single_window() {
            // screenshots (eframe only captures the root window): the main UI in the root
            self.snapshot(&ctx);
            if self.options.widget_preview {
                widget_preview(ui, &mut self.widget, &mut self.model);
            } else {
                views::main_ui(ui, &mut self.model);
            }
            return;
        }

        if self.first_frame {
            self.first_frame = false;
            ctx.send_viewport_cmd(ViewportCommand::Visible(false));
        } else if self.widget_shown {
            // transient like a popover: hide when it loses the focus
            let focused = ctx.input(|i| i.viewport().focused).unwrap_or(false);
            if focused {
                self.widget_focused = true;
            } else if self.widget_focused {
                self.hide_widget(&ctx);
            }
            widget_frame(ui, |ui| {
                let actions = self.widget.ui(ui, &mut self.model);
                if actions.open_main {
                    self.main_open = true;
                    self.hide_widget(&ctx);
                }
                if actions.quit {
                    self.quit(&ctx);
                }
            });
        }
        if self.main_open {
            self.main_window(&ctx);
        }
        if let Some(m) = &self.model.message {
            let _ = m; // shown inside the main window
        }
    }
}

/// The text of the language menu entry for a code.
pub fn language_name(code: &str) -> &'static str {
    i18n::languages().iter().find(|(c, _, _)| *c == code).map_or("", |(_, n, _)| n)
}

/// Status message at the bottom of the main window.
pub fn message_bar(ui: &mut egui::Ui, model: &Model) {
    let Some(m) = &model.message else { return };
    let (fill, fg) = if m.error { (theme::RED, Color32::WHITE) } else { (ui.visuals().widgets.inactive.bg_fill, ui.visuals().text_color()) };
    ui.with_layout(Layout::bottom_up(Align::Center), |ui| {
        egui::Frame::new().fill(fill).corner_radius(255).inner_margin(egui::Margin::symmetric(14, 8)).show(ui, |ui| {
            ui.label(RichText::new(&m.text).color(fg));
        });
    });
}
