// The tray item (macOS menu bar, Windows notification area, Linux
// AppIndicator): an icon with the live reading next to it, and a click that
// opens the widget. One item for the whole run, so it keeps its place; on
// macOS the user can ⌘-drag it and the system remembers where.
use eframe::egui;
use openscope_core::protocol::units;
use std::sync::{Arc, Mutex};
use tray_icon::{Icon, MouseButton, MouseButtonState, TrayIcon, TrayIconBuilder, TrayIconEvent};

/// Where the last click on the icon was, in physical pixels.
#[derive(Debug, Clone, Copy)]
pub struct Click {
    pub x: f64,
    pub y: f64,
    pub w: f64,
    pub h: f64,
}

pub struct Tray {
    icon: TrayIcon,
    clicks: Arc<Mutex<Vec<Click>>>,
    title: String,
    tooltip: String,
    held: bool,
}

/// At most four significant digits, so the menu-bar text stays narrow.
pub fn short(text: &str) -> String {
    if !units::is_numeric(text) || !text.contains('.') {
        return text.to_string();
    }
    let Ok(v) = text.trim().parse::<f64>() else { return text.to_string() };
    let digits = text.chars().filter(char::is_ascii_digit).skip_while(|c| *c == '0').count();
    if digits <= 4 {
        return text.to_string();
    }
    let frac = text.split('.').next_back().map_or(0, str::len);
    let decimals = frac.saturating_sub(digits - 4);
    format!("{v:.decimals$}")
}

/// A small line-art icon (a pulse, or a pause sign while HOLD is on) as RGBA;
/// black on transparent, so macOS can tint it as a template image.
fn icon_rgba(held: bool) -> (Vec<u8>, u32, u32) {
    let (w, h) = (36u32, 36u32);
    let mut px = vec![0u8; (w * h * 4) as usize];
    let segs: Vec<((f32, f32), (f32, f32))> = if held {
        // circle + two bars
        let mut v = Vec::new();
        let n = 40;
        for i in 0..n {
            let a0 = i as f32 / n as f32 * std::f32::consts::TAU;
            let a1 = (i + 1) as f32 / n as f32 * std::f32::consts::TAU;
            v.push(((18.0 + 14.0 * a0.cos(), 18.0 + 14.0 * a0.sin()), (18.0 + 14.0 * a1.cos(), 18.0 + 14.0 * a1.sin())));
        }
        v.push(((14.0, 12.0), (14.0, 24.0)));
        v.push(((22.0, 12.0), (22.0, 24.0)));
        v
    } else {
        let pts = [(2.0, 20.0), (10.0, 20.0), (13.0, 12.0), (17.0, 30.0), (22.0, 5.0), (26.0, 20.0), (34.0, 20.0)];
        pts.windows(2).map(|p| (p[0], p[1])).collect()
    };
    let width = 2.6f32;
    for y in 0..h {
        for x in 0..w {
            let p = (x as f32 + 0.5, y as f32 + 0.5);
            let d = segs.iter().map(|&(a, b)| dist(p, a, b)).fold(f32::MAX, f32::min);
            let cover = (width / 2.0 + 0.5 - d).clamp(0.0, 1.0);
            if cover > 0.0 {
                let i = ((y * w + x) * 4) as usize;
                px[i + 3] = (cover * 255.0) as u8;
            }
        }
    }
    (px, w, h)
}

fn dist(p: (f32, f32), a: (f32, f32), b: (f32, f32)) -> f32 {
    let (vx, vy) = (b.0 - a.0, b.1 - a.1);
    let (wx, wy) = (p.0 - a.0, p.1 - a.1);
    let t = ((wx * vx + wy * vy) / (vx * vx + vy * vy)).clamp(0.0, 1.0);
    let (dx, dy) = (wx - t * vx, wy - t * vy);
    (dx * dx + dy * dy).sqrt()
}

fn make_icon(held: bool) -> Option<Icon> {
    let (rgba, w, h) = icon_rgba(held);
    let rgba = if cfg!(target_os = "macos") {
        rgba
    } else {
        // no template tinting elsewhere: a light icon that shows on dark taskbars and panels
        rgba.chunks(4).flat_map(|p| [235, 238, 242, p[3]]).collect()
    };
    Icon::from_rgba(rgba, w, h).ok()
}

impl Tray {
    /// None when the desktop has no tray (then closing the window quits).
    pub fn new(ctx: &egui::Context) -> Option<Tray> {
        let clicks: Arc<Mutex<Vec<Click>>> = Arc::default();
        let c2 = clicks.clone();
        let ctx2 = ctx.clone();
        TrayIconEvent::set_event_handler(Some(move |e: TrayIconEvent| {
            if let TrayIconEvent::Click { rect, button: MouseButton::Left, button_state: MouseButtonState::Up, .. } = e {
                c2.lock().unwrap().push(Click {
                    x: rect.position.x,
                    y: rect.position.y,
                    w: rect.size.width as f64,
                    h: rect.size.height as f64,
                });
                ctx2.request_repaint();
            }
        }));
        let builder = TrayIconBuilder::new();
        #[cfg(target_os = "macos")]
        let builder = builder.with_icon_templated(make_icon(false)?);
        #[cfg(not(target_os = "macos"))]
        let builder = builder.with_icon(make_icon(false)?);
        let icon = builder
            .with_tooltip("OpenScope")
            .with_menu_on_left_click(false)
            .build()
            .ok()?;
        Some(Tray { icon, clicks, title: String::new(), tooltip: String::new(), held: false })
    }

    /// The last click since the previous call, if any.
    pub fn take_click(&self) -> Option<Click> {
        self.clicks.lock().unwrap().drain(..).last()
    }

    /// Text next to the icon (macOS menu bar, Linux AppIndicator label) and the
    /// tooltip; Windows shows only the tooltip. Changes only when needed.
    pub fn update(&mut self, title: &str, tooltip: &str, held: bool) {
        if title != self.title {
            self.title = title.to_string();
            self.icon.set_title(if title.is_empty() { None } else { Some(title) });
        }
        if tooltip != self.tooltip {
            self.tooltip = tooltip.to_string();
            let _ = self.icon.set_tooltip(Some(tooltip));
        }
        if held != self.held {
            self.held = held;
            if let Some(i) = make_icon(held) {
                #[cfg(target_os = "macos")]
                let _ = self.icon.set_icon_templated(Some(i));
                #[cfg(not(target_os = "macos"))]
                let _ = self.icon.set_icon(Some(i));
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::short;

    #[test]
    fn short_titles() {
        assert_eq!(short("12.345"), "12.35");
        assert_eq!(short("0.0123"), "0.0123");
        assert_eq!(short("4.700"), "4.700");
        assert_eq!(short("OPEN"), "OPEN");
        assert_eq!(short("229.4"), "229.4");
        assert_eq!(short("1234.56"), "1235");
    }
}
