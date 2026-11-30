// Look of the app: dark or light like the system, with the meter's own
// accents (amber multimeter, cyan scope, violet generator), tabular digits,
// rounded panels and toggle chips.
use eframe::egui::{
    self, Align, Color32, CornerRadius, FontFamily, FontId, Layout, Margin, Response, RichText, Sense, Stroke,
    StrokeKind, Ui, Vec2,
};

pub const AMBER: Color32 = Color32::from_rgb(255, 176, 0);
pub const CYAN: Color32 = Color32::from_rgb(46, 212, 230);
pub const VIOLET: Color32 = Color32::from_rgb(179, 135, 255);
pub const ORANGE: Color32 = Color32::from_rgb(255, 122, 69);
pub const GREEN: Color32 = Color32::from_rgb(61, 219, 133);
pub const RED: Color32 = Color32::from_rgb(255, 77, 77);
pub const YELLOW: Color32 = Color32::from_rgb(255, 214, 10);
pub const CH1: Color32 = Color32::from_rgb(245, 196, 66);
pub const CH2: Color32 = CYAN;

pub fn setup(ctx: &egui::Context) {
    ctx.all_styles_mut(|style| {
        style.spacing.item_spacing = Vec2::new(8.0, 8.0);
        style.spacing.button_padding = Vec2::new(10.0, 5.0);
        style.spacing.interact_size.y = 26.0;
        style.visuals.widgets.inactive.corner_radius = CornerRadius::same(7);
        style.visuals.widgets.hovered.corner_radius = CornerRadius::same(7);
        style.visuals.widgets.active.corner_radius = CornerRadius::same(7);
        style.visuals.widgets.noninteractive.corner_radius = CornerRadius::same(7);
        style.visuals.window_corner_radius = CornerRadius::same(12);
        style.text_styles.insert(egui::TextStyle::Body, FontId::proportional(14.0));
        style.text_styles.insert(egui::TextStyle::Button, FontId::proportional(14.0));
        style.text_styles.insert(egui::TextStyle::Small, FontId::proportional(11.0));
        style.text_styles.insert(egui::TextStyle::Heading, FontId::proportional(20.0));
    });
}

/// Monospaced digits for readings.
pub fn digits(size: f32) -> FontId {
    FontId::new(size, FontFamily::Monospace)
}

/// Text color for secondary labels.
pub fn secondary(ui: &Ui) -> Color32 {
    ui.visuals().weak_text_color()
}

fn panel_fill(ui: &Ui) -> Color32 {
    if ui.visuals().dark_mode {
        Color32::from_rgb(28, 31, 37)
    } else {
        Color32::from_rgb(245, 245, 247)
    }
}

/// Rounded panel with an optional title in small caps.
pub fn panel<R>(ui: &mut Ui, title: Option<&str>, add: impl FnOnce(&mut Ui) -> R) -> R {
    panel_with(ui, title, |_| {}, add)
}

/// `panel` with something on the right of the title (a toggle, a button).
pub fn panel_with<R>(
    ui: &mut Ui,
    title: Option<&str>,
    trailing: impl FnOnce(&mut Ui),
    add: impl FnOnce(&mut Ui) -> R,
) -> R {
    let stroke = if ui.visuals().dark_mode { Color32::from_white_alpha(14) } else { Color32::from_black_alpha(14) };
    egui::Frame::new()
        .fill(panel_fill(ui))
        .stroke(Stroke::new(1.0, stroke))
        .corner_radius(CornerRadius::same(12))
        .inner_margin(Margin::same(14))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            if let Some(title) = title {
                ui.horizontal(|ui| {
                    ui.label(section_title(ui, title));
                    ui.with_layout(Layout::right_to_left(Align::Center), trailing);
                });
                ui.add_space(2.0);
            }
            add(ui)
        })
        .inner
}

pub fn section_title(ui: &Ui, title: &str) -> RichText {
    RichText::new(title.to_uppercase()).size(10.5).strong().color(secondary(ui)).extra_letter_spacing(1.2)
}

/// Toggle-like chip used for meter functions and flags.
pub fn chip(ui: &mut Ui, title: &str, subtitle: Option<&str>, on: bool, accent: Color32, width: f32) -> Response {
    let height = if subtitle.is_some() { 40.0 } else { 28.0 };
    let (rect, resp) = ui.allocate_exact_size(Vec2::new(width, height), Sense::click());
    let painter = ui.painter_at(rect);
    let dark = ui.visuals().dark_mode;
    let base = if dark { Color32::from_white_alpha(16) } else { Color32::from_black_alpha(12) };
    let fill = if on {
        accent
    } else if resp.hovered() {
        if dark {
            Color32::from_white_alpha(28)
        } else {
            Color32::from_black_alpha(22)
        }
    } else {
        base
    };
    painter.rect_filled(rect, CornerRadius::same(7), fill);
    let fg = if on { Color32::BLACK } else { ui.visuals().text_color() };
    let sub_fg = if on { Color32::from_black_alpha(170) } else { secondary(ui) };
    let center = rect.center();
    match subtitle {
        Some(sub) => {
            painter.text(
                center - Vec2::new(0.0, 7.0),
                egui::Align2::CENTER_CENTER,
                title,
                FontId::proportional(13.0),
                fg,
            );
            painter.text(center + Vec2::new(0.0, 10.0), egui::Align2::CENTER_CENTER, sub, FontId::proportional(9.5), sub_fg);
        }
        None => {
            painter.text(center, egui::Align2::CENTER_CENTER, title, FontId::proportional(13.0), fg);
        }
    }
    resp.on_hover_cursor(egui::CursorIcon::PointingHand)
}

/// A row of equal chips filling the width.
pub fn chip_width(ui: &Ui, count: usize) -> f32 {
    let gap = ui.spacing().item_spacing.x;
    ((ui.available_width() - gap * (count.saturating_sub(1)) as f32) / count.max(1) as f32).floor()
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Conn {
    Off,
    Connecting,
    On,
    Demo,
}

/// Connection pill: green when the meter answers, cyan for the demo meter.
pub fn badge(ui: &mut Ui, state: Conn, text: &str) -> Response {
    let color = match state {
        Conn::On => GREEN,
        Conn::Demo => CYAN,
        Conn::Connecting => YELLOW,
        Conn::Off => secondary(ui),
    };
    let alpha = if state == Conn::Off { 20 } else { 36 };
    egui::Frame::new()
        .fill(Color32::from_rgba_unmultiplied(color.r(), color.g(), color.b(), alpha))
        .corner_radius(CornerRadius::same(255))
        .inner_margin(Margin::symmetric(10, 4))
        .show(ui, |ui| {
            ui.horizontal(|ui| {
                let (r, _) = ui.allocate_exact_size(Vec2::splat(8.0), Sense::hover());
                ui.painter().circle_filled(r.center(), 4.0, color);
                ui.label(RichText::new(text).size(12.5));
            });
        })
        .response
}

/// Thin outline around a rect (focus rings, selected items).
pub fn outline(ui: &Ui, rect: egui::Rect, color: Color32) {
    ui.painter().rect_stroke(rect, CornerRadius::same(7), Stroke::new(1.5, color), StrokeKind::Inside);
}
