// Look of the app: dark or light like the system, with the meter's own
// accents (amber multimeter, cyan scope, violet generator), tabular digits,
// rounded panels and toggle chips.
use eframe::egui::{
    self, Align, Color32, CornerRadius, FontFamily, FontId, Layout, Margin, Response, RichText, Sense, Stroke,
    Ui, Vec2,
};

pub const AMBER: Color32 = Color32::from_rgb(243, 179, 62);
pub const CYAN: Color32 = Color32::from_rgb(46, 212, 230);
pub const VIOLET: Color32 = Color32::from_rgb(179, 135, 255);
pub const ORANGE: Color32 = Color32::from_rgb(255, 122, 69);
pub const GREEN: Color32 = Color32::from_rgb(61, 219, 133);
pub const RED: Color32 = Color32::from_rgb(255, 77, 77);
pub const YELLOW: Color32 = Color32::from_rgb(255, 214, 10);
pub const CH1: Color32 = Color32::from_rgb(245, 196, 66);
pub const CH2: Color32 = CYAN;

/// macOS-like dark palette (the system's "secondary" backgrounds).
pub const WINDOW_BG: Color32 = Color32::from_rgb(0, 0, 0);
pub const SIDEBAR_BG: Color32 = Color32::from_rgb(0x28, 0x28, 0x28);
pub const SIDEBAR_SEL: Color32 = Color32::from_rgb(0x41, 0x42, 0x42);
pub const PANEL_BG: Color32 = Color32::from_rgb(0x24, 0x24, 0x24);
pub const CONTROL_BG: Color32 = Color32::from_rgb(0x2f, 0x2f, 0x2f);
pub const CONTROL_HOVER: Color32 = Color32::from_rgb(0x3a, 0x3a, 0x3a);
pub const SEGMENT_ON: Color32 = Color32::from_rgb(0x5c, 0x5c, 0x5c);
pub const TEXT: Color32 = Color32::from_rgb(0xe6, 0xe6, 0xe6);
pub const TEXT_WEAK: Color32 = Color32::from_rgb(0x9c, 0x9c, 0x9c);
pub const LINK: Color32 = Color32::from_rgb(0x4a, 0x9e, 0xff);

pub fn setup(ctx: &egui::Context) {
    crate::fonts::install(ctx);
    ctx.set_theme(egui::Theme::Dark);
    ctx.all_styles_mut(|style| {
        style.spacing.item_spacing = Vec2::new(8.0, 6.0);
        style.spacing.button_padding = Vec2::new(10.0, 4.0);
        style.spacing.interact_size.y = 24.0;
        let v = &mut style.visuals;
        v.panel_fill = WINDOW_BG;
        v.window_fill = PANEL_BG;
        v.extreme_bg_color = Color32::from_rgb(0x1a, 0x1a, 0x1a);
        v.faint_bg_color = Color32::from_rgb(0x2f, 0x2f, 0x2f);
        v.override_text_color = None;
        v.hyperlink_color = LINK;
        v.selection.bg_fill = Color32::from_rgb(0x0a, 0x5f, 0xd6);
        v.selection.stroke = Stroke::new(1.0, TEXT);
        for (w, fill) in [
            (&mut v.widgets.noninteractive, PANEL_BG),
            (&mut v.widgets.inactive, CONTROL_BG),
            (&mut v.widgets.hovered, CONTROL_HOVER),
            (&mut v.widgets.active, SEGMENT_ON),
            (&mut v.widgets.open, CONTROL_BG),
        ] {
            w.corner_radius = CornerRadius::same(6);
            w.bg_fill = fill;
            w.weak_bg_fill = fill;
            w.bg_stroke = Stroke::NONE;
            w.expansion = 0.0;
        }
        v.widgets.noninteractive.fg_stroke = Stroke::new(1.0, TEXT);
        v.widgets.noninteractive.bg_stroke = Stroke::new(1.0, Color32::from_white_alpha(14));
        v.widgets.inactive.fg_stroke = Stroke::new(1.0, TEXT);
        v.widgets.hovered.fg_stroke = Stroke::new(1.0, TEXT);
        v.widgets.active.fg_stroke = Stroke::new(1.0, TEXT);
        v.window_corner_radius = CornerRadius::same(12);
        v.window_stroke = Stroke::new(1.0, Color32::from_white_alpha(20));
        style.text_styles.insert(egui::TextStyle::Body, FontId::proportional(13.0));
        style.text_styles.insert(egui::TextStyle::Button, FontId::new(13.0, FontFamily::Name(crate::fonts::SEMIBOLD.into())));
        style.text_styles.insert(egui::TextStyle::Small, FontId::proportional(11.0));
        style.text_styles.insert(egui::TextStyle::Monospace, FontId::monospace(12.5));
        style.text_styles.insert(egui::TextStyle::Heading, FontId::new(18.0, FontFamily::Name(crate::fonts::SEMIBOLD.into())));
    });
}

/// Semibold system font.
pub fn bold(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name(crate::fonts::SEMIBOLD.into()))
}

/// Bold monospaced digits for readings (SF Mono on macOS).
pub fn digits(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name(crate::fonts::MONO_BOLD.into()))
}

/// Text color for secondary labels.
pub fn secondary(_ui: &Ui) -> Color32 {
    TEXT_WEAK
}

fn panel_fill(_ui: &Ui) -> Color32 {
    PANEL_BG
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

pub fn section_title(_ui: &Ui, title: &str) -> RichText {
    RichText::new(title.to_uppercase()).font(bold(10.5)).color(TEXT_WEAK).extra_letter_spacing(1.0)
}

/// Toggle-like chip used for meter functions and flags.
pub fn chip(ui: &mut Ui, title: &str, subtitle: Option<&str>, on: bool, accent: Color32, width: f32) -> Response {
    let height = if subtitle.is_some() { 38.0 } else { 26.0 };
    let width = width.max(8.0);
    let (rect, resp) = ui.allocate_exact_size(Vec2::new(width, height), Sense::click());
    let painter = ui.painter_at(rect);
    let dark = ui.visuals().dark_mode;
    let _ = dark;
    let enabled = ui.is_enabled();
    let fill = if on {
        accent
    } else if resp.hovered() && enabled {
        CONTROL_HOVER
    } else {
        CONTROL_BG
    };
    painter.rect_filled(rect, CornerRadius::same(7), fill);
    let fg = if on {
        Color32::BLACK
    } else if enabled {
        TEXT
    } else {
        TEXT_WEAK
    };
    let sub_fg = if on { Color32::from_black_alpha(170) } else { TEXT_WEAK };
    let center = rect.center();
    match subtitle {
        Some(sub) => {
            painter.text(
                center - Vec2::new(0.0, 7.0),
                egui::Align2::CENTER_CENTER,
                title,
                bold(13.0),
                fg,
            );
            painter.text(center + Vec2::new(0.0, 10.0), egui::Align2::CENTER_CENTER, sub, FontId::proportional(9.5), sub_fg);
        }
        None => {
            painter.text(center, egui::Align2::CENTER_CENTER, title, bold(13.0), fg);
        }
    }
    resp.on_hover_cursor(egui::CursorIcon::PointingHand)
}

/// A row of equal chips filling the width.
pub fn chip_width(ui: &Ui, count: usize) -> f32 {
    let gap = ui.spacing().item_spacing.x;
    ((ui.available_width() - gap * (count.saturating_sub(1)) as f32) / count.max(1) as f32).floor().max(8.0)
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


/// A segmented control (like macOS's): one rounded track, the selected
/// segment lighter. Returns true when the value changed.
pub fn segmented<T: PartialEq + Clone>(ui: &mut Ui, value: &mut T, options: &[(T, &str)], width: f32) -> bool {
    let h = 24.0;
    let width = width.min(ui.available_width()).max(40.0);
    let (rect, _) = ui.allocate_exact_size(Vec2::new(width, h), Sense::hover());
    ui.painter().rect_filled(rect, CornerRadius::same(7), CONTROL_BG);
    let n = options.len().max(1) as f32;
    let seg = (rect.width() - 4.0) / n;
    let mut changed = false;
    for (i, (v, label)) in options.iter().enumerate() {
        let r = egui::Rect::from_min_size(egui::pos2(rect.left() + 2.0 + i as f32 * seg, rect.top() + 2.0), Vec2::new(seg, h - 4.0));
        let resp = ui.interact(r, ui.scope_id().with(("seg", i, label)), Sense::click());
        let on = *value == *v;
        if on {
            ui.painter().rect_filled(r, CornerRadius::same(5), SEGMENT_ON);
        } else if resp.hovered() {
            ui.painter().rect_filled(r, CornerRadius::same(5), Color32::from_white_alpha(10));
        }
        ui.painter().text(r.center(), egui::Align2::CENTER_CENTER, *label, if on { bold(12.5) } else { FontId::proportional(12.5) }, TEXT);
        if resp.clicked() && !on {
            *value = v.clone();
            changed = true;
        }
    }
    changed
}

/// A colored accent bar on the left edge of a panel (the reading panels).
pub fn accent_bar(ui: &Ui, rect: egui::Rect, color: Color32) {
    let bar = egui::Rect::from_min_max(egui::pos2(rect.left(), rect.top() + 12.0), egui::pos2(rect.left() + 4.0, rect.bottom() - 12.0));
    ui.painter().rect_filled(bar, CornerRadius::same(2), color);
}

/// A macOS-style switch (a pill with a sliding knob). Returns the response;
/// `changed()` is set when it was flipped.
pub fn switch(ui: &mut Ui, on: &mut bool) -> Response {
    let size = Vec2::new(32.0, 18.0);
    let (rect, mut resp) = ui.allocate_exact_size(size, Sense::click());
    if resp.clicked() && ui.is_enabled() {
        *on = !*on;
        resp.mark_changed();
    }
    let t = ui.ctx().animate_bool_responsive(resp.id, *on);
    let off = Color32::from_rgb(0x4a, 0x4a, 0x4a);
    let fill = off.lerp_to_gamma(Color32::from_rgb(0x0a, 0x84, 0xff), t);
    let fill = if ui.is_enabled() { fill } else { fill.gamma_multiply(0.5) };
    ui.painter().rect_filled(rect, CornerRadius::same(9), fill);
    let r = rect.height() / 2.0 - 1.5;
    let x = egui::lerp((rect.left() + r + 1.5)..=(rect.right() - r - 1.5), t);
    ui.painter().circle_filled(egui::pos2(x, rect.center().y), r, Color32::from_rgb(0xf0, 0xf0, 0xf0));
    resp.on_hover_cursor(egui::CursorIcon::PointingHand)
}

/// `switch` with a label on its left.
pub fn labeled_switch(ui: &mut Ui, on: &mut bool, label: &str) -> Response {
    ui.horizontal(|ui| {
        ui.label(label);
        switch(ui, on)
    })
    .inner
}
