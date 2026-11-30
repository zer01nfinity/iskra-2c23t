// Virtual front panel: the meter's screen, live, and all its keys (a long
// press over 0.7 s sends the long-press event).
use crate::model::Model;
use crate::theme::{self, panel};
use crate::{i18n, l};
use eframe::egui::{self, Color32, ColorImage, RichText, Sense, TextureHandle, TextureOptions, Vec2};
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::image::RgbaImage;
use std::time::{Duration, Instant};

pub struct PanelState {
    texture: Option<TextureHandle>,
    image: Option<RgbaImage>,
    pub live: bool,
    busy: bool,
    next: Instant,
    frames: u32,
    since: Instant,
    fps: f64,
    pressed: Option<(&'static str, Instant)>,
}

impl Default for PanelState {
    fn default() -> Self {
        PanelState {
            texture: None,
            image: None,
            live: true,
            busy: false,
            next: Instant::now(),
            frames: 0,
            since: Instant::now(),
            fps: 0.0,
            pressed: None,
        }
    }
}

/// Fetches the next frame while the section is open and live.
fn mirror(model: &mut Model) {
    let p = &mut model.panel;
    if !p.live || !model.st.connected() || p.busy || Instant::now() < p.next {
        return;
    }
    p.busy = true;
    let s = model.session.clone();
    let period = Duration::from_millis(if model.st.caps.u8 { 120 } else { 800 });
    model.spawn(async move { s.screenshot().await }, move |m, r| {
        let p = &mut m.panel;
        p.busy = false;
        p.next = Instant::now() + period;
        if let Ok(img) = r {
            let color = ColorImage::from_rgba_unmultiplied([img.width, img.height], &img.pixels);
            match &mut p.texture {
                Some(t) => t.set(color, TextureOptions::NEAREST),
                None => p.texture = Some(m.ctx.load_texture("meter-screen", color, TextureOptions::NEAREST)),
            }
            p.image = Some(img);
            p.frames += 1;
        }
        let dt = p.since.elapsed().as_secs_f64();
        if dt >= 1.0 {
            p.fps = p.frames as f64 / dt;
            p.frames = 0;
            p.since = Instant::now();
        }
    });
    model.ctx.request_repaint_after(period);
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    mirror(model);
    keyboard(ui, model);
    ui.horizontal_top(|ui| {
        ui.vertical(|ui| {
            ui.set_width(660.0);
            let (rect, _) = ui.allocate_exact_size(Vec2::new(660.0, 500.0), Sense::hover());
            ui.painter().rect_filled(rect, 14, Color32::BLACK);
            match &model.panel.texture {
                Some(t) => {
                    let inner = rect.shrink(10.0);
                    let size = Vec2::new(inner.height() * 4.0 / 3.0, inner.height()).min(inner.size());
                    let r = egui::Rect::from_center_size(inner.center(), size);
                    ui.painter().image(t.id(), r, egui::Rect::from_min_max(egui::pos2(0.0, 0.0), egui::pos2(1.0, 1.0)), Color32::WHITE);
                }
                None => {
                    let text = if model.st.connected() {
                        l!("Завантаження екрана…", "Loading the screen…")
                    } else {
                        l!("Прилад не підключено", "No meter")
                    };
                    ui.painter().text(rect.center(), egui::Align2::CENTER_CENTER, text, egui::FontId::proportional(15.0), theme::secondary(ui));
                }
            }
            ui.add_space(6.0);
            panel(ui, None, |ui| {
                ui.horizontal(|ui| {
                    for k in ["F1", "F2", "F3", "F4"] {
                        key_button(ui, model, k, k, 148.0);
                    }
                });
                ui.horizontal(|ui| {
                    theme::labeled_switch(ui, &mut model.panel.live, l!("Наживо", "Live"));
                    ui.label(RichText::new(i18n::fill(l!("%.1f кадр/с", "%.1f fps"), &[&model.panel.fps])).small().color(theme::secondary(ui)));
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.add_enabled(model.panel.image.is_some(), egui::Button::new(l!("Зберегти PNG", "Save PNG"))).clicked() {
                            save_png(model);
                        }
                    });
                });
            });
        });
        ui.add_space(10.0);
        ui.vertical(|ui| {
            ui.set_width(300.0);
            panel(ui, Some(l!("Кнопки", "Keys")), |ui| {
                ui.horizontal(|ui| {
                    for k in ["MENU", "AUTO", "SAVE"] {
                        key_button(ui, model, k, k, 80.0);
                    }
                });
                ui.horizontal(|ui| {
                    key_button(ui, model, "CH1", "CH1", 80.0);
                    key_button(ui, model, "CH2", "CH2", 80.0);
                });
                ui.separator();
                ui.horizontal(|ui| {
                    ui.add_space(88.0);
                    key_button(ui, model, "UP", "▲", 80.0);
                });
                ui.horizontal(|ui| {
                    key_button(ui, model, "LEFT", "◀", 80.0);
                    key_button(ui, model, "OK", "OK", 80.0);
                    key_button(ui, model, "RIGHT", "▶", 80.0);
                });
                ui.horizontal(|ui| {
                    ui.add_space(88.0);
                    key_button(ui, model, "DOWN", "▼", 80.0);
                });
            });
            ui.add_space(6.0);
            panel(ui, Some(l!("Підказка", "Hint")), |ui| {
                ui.label(RichText::new(l!(
                    "Утримання кнопки довше 0.7 с — довге натискання (F1–F4, AUTO, SAVE, CH1). Клавіатура: стрілки, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2.",
                    "Hold a key over 0.7 s for a long press (F1–F4, AUTO, SAVE, CH1). Keyboard: arrows, Enter = OK, Esc = MENU, 1–4 = F1–F4, A = AUTO, S = SAVE, C/V = CH1/CH2."
                ))
                .color(theme::secondary(ui)));
            });
        });
    });
}

/// One meter key: click = short press, hold > 0.7 s = long press.
fn key_button(ui: &mut egui::Ui, model: &mut Model, name: &'static str, label: &str, width: f32) {
    let enabled = model.st.connected();
    let (rect, resp) = ui.allocate_exact_size(Vec2::new(width, 34.0), if enabled { Sense::click_and_drag() } else { Sense::hover() });
    let down = model.panel.pressed.is_some_and(|(n, _)| n == name);
    let fill = if down {
        Color32::from_rgba_unmultiplied(255, 176, 0, 150)
    } else if resp.hovered() && enabled {
        ui.visuals().widgets.hovered.bg_fill
    } else {
        ui.visuals().widgets.inactive.bg_fill
    };
    ui.painter().rect_filled(rect, 8, fill);
    let fg = if enabled { ui.visuals().text_color() } else { theme::secondary(ui) };
    ui.painter().text(rect.center(), egui::Align2::CENTER_CENTER, label, theme::digits(13.0), fg);
    if resp.is_pointer_button_down_on() && model.panel.pressed.is_none() {
        model.panel.pressed = Some((name, Instant::now()));
    }
    if (resp.drag_stopped() || resp.clicked()) && down {
        let held = model.panel.pressed.take().map_or(0.0, |(_, t)| t.elapsed().as_secs_f64());
        let long = held >= 0.7 && cmd::LONG_KEYS.contains(&name);
        model.run(cmd::key(name, long));
    }
    let hint = if cmd::LONG_KEYS.contains(&name) { l!("Утримуйте для довгого натискання", "Hold for a long press") } else { name };
    resp.on_hover_text(hint);
}

fn keyboard(ui: &egui::Ui, model: &mut Model) {
    if !model.st.connected() || ui.ctx().egui_wants_keyboard_input() {
        return;
    }
    let map: [(egui::Key, &str); 14] = [
        (egui::Key::ArrowUp, "UP"),
        (egui::Key::ArrowDown, "DOWN"),
        (egui::Key::ArrowLeft, "LEFT"),
        (egui::Key::ArrowRight, "RIGHT"),
        (egui::Key::Enter, "OK"),
        (egui::Key::Escape, "MENU"),
        (egui::Key::Num1, "F1"),
        (egui::Key::Num2, "F2"),
        (egui::Key::Num3, "F3"),
        (egui::Key::Num4, "F4"),
        (egui::Key::A, "AUTO"),
        (egui::Key::S, "SAVE"),
        (egui::Key::C, "CH1"),
        (egui::Key::V, "CH2"),
    ];
    let pressed: Vec<(&str, bool)> = ui.input(|i| {
        map.iter()
            .filter(|(k, _)| i.key_pressed(*k) && !i.modifiers.command)
            .map(|(_, n)| (*n, i.modifiers.shift))
            .collect()
    });
    for (name, shift) in pressed {
        model.run(cmd::key(name, shift && cmd::LONG_KEYS.contains(&name)));
    }
}

fn save_png(model: &mut Model) {
    let Some(img) = &model.panel.image else { return };
    let Some(buf) = image::RgbaImage::from_raw(img.width as u32, img.height as u32, img.pixels.clone()) else { return };
    let mut png = Vec::new();
    if buf.write_to(&mut std::io::Cursor::new(&mut png), image::ImageFormat::Png).is_ok() {
        model.save_file(png, "openscope-screen.png", &["png"]);
    }
}
