// The tray item (macOS menu bar, Windows notification area, Linux
// AppIndicator): an icon with the live reading next to it; a click opens the
// widget window under (or, on a bottom taskbar, above) the icon. One item for
// the whole run, so it keeps its place.
use tauri::image::Image;
use tauri::tray::{MouseButton, MouseButtonState, TrayIcon, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Manager, PhysicalPosition, Runtime};

pub const WIDGET: &str = "widget";
pub const MAIN: &str = "main";

/// A small line-art icon (a pulse, or a pause sign while HOLD is on) as RGBA,
/// black on transparent so macOS can tint it as a template image.
fn icon_rgba(held: bool) -> (Vec<u8>, u32, u32) {
    let (w, h) = (36u32, 36u32);
    let mut px = vec![0u8; (w * h * 4) as usize];
    let segs: Vec<((f32, f32), (f32, f32))> = if held {
        let n = 40;
        let mut v: Vec<_> = (0..n)
            .map(|i| {
                let a0 = i as f32 / n as f32 * std::f32::consts::TAU;
                let a1 = (i + 1) as f32 / n as f32 * std::f32::consts::TAU;
                ((18.0 + 14.0 * a0.cos(), 18.0 + 14.0 * a0.sin()), (18.0 + 14.0 * a1.cos(), 18.0 + 14.0 * a1.sin()))
            })
            .collect();
        v.push(((14.0, 12.0), (14.0, 24.0)));
        v.push(((22.0, 12.0), (22.0, 24.0)));
        v
    } else {
        let pts = [(2.0, 20.0), (10.0, 20.0), (13.0, 12.0), (17.0, 30.0), (22.0, 5.0), (26.0, 20.0), (34.0, 20.0)];
        pts.windows(2).map(|p| (p[0], p[1])).collect()
    };
    let width = 2.6f32;
    let light = !cfg!(target_os = "macos"); // no template tinting elsewhere: light on dark panels
    for y in 0..h {
        for x in 0..w {
            let p = (x as f32 + 0.5, y as f32 + 0.5);
            let d = segs.iter().map(|&(a, b)| dist(p, a, b)).fold(f32::MAX, f32::min);
            let cover = (width / 2.0 + 0.5 - d).clamp(0.0, 1.0);
            if cover > 0.0 {
                let i = ((y * w + x) * 4) as usize;
                if light {
                    px[i..i + 3].copy_from_slice(&[235, 238, 242]);
                }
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

pub fn icon(held: bool) -> Image<'static> {
    let (rgba, w, h) = icon_rgba(held);
    Image::new_owned(rgba, w, h)
}

/// At most four significant digits, so the menu-bar text stays narrow.
pub fn short(text: &str) -> String {
    if !openscope_core::protocol::units::is_numeric(text) || !text.contains('.') {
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

pub fn create<R: Runtime>(app: &AppHandle<R>) -> tauri::Result<TrayIcon<R>> {
    TrayIconBuilder::with_id("openscope")
        .icon(icon(false))
        .icon_as_template(true)
        .tooltip("OpenScope")
        .show_menu_on_left_click(false)
        .on_tray_icon_event(|tray, event| {
            if let TrayIconEvent::Click {
                rect, button: MouseButton::Left, button_state: MouseButtonState::Up, ..
            } = event
            {
                toggle_widget(tray.app_handle(), rect);
            }
        })
        .build(app)
}

/// Shows the widget next to the tray icon, or hides it.
fn toggle_widget<R: Runtime>(app: &AppHandle<R>, rect: tauri::Rect) {
    let Some(w) = app.get_webview_window(WIDGET) else { return };
    if w.is_visible().unwrap_or(false) {
        let _ = w.hide();
        return;
    }
    let scale = w.scale_factor().unwrap_or(1.0);
    let pos: PhysicalPosition<f64> = rect.position.to_physical(scale);
    let size: tauri::PhysicalSize<f64> = rect.size.to_physical(scale);
    let win = w.outer_size().unwrap_or(tauri::PhysicalSize::new(680, 900));
    let monitor = w.current_monitor().ok().flatten().or_else(|| w.primary_monitor().ok().flatten());
    let (mon_w, mon_h, mon_x, mon_y) = monitor
        .map(|m| (m.size().width as f64, m.size().height as f64, m.position().x as f64, m.position().y as f64))
        .unwrap_or((3000.0, 2000.0, 0.0, 0.0));
    let ww = win.width as f64;
    let wh = win.height as f64;
    let left = (pos.x + size.width / 2.0 - ww / 2.0).clamp(mon_x + 8.0, mon_x + mon_w - ww - 8.0);
    let gap = 6.0 * scale;
    let top = if pos.y - mon_y < mon_h / 2.0 { pos.y + size.height + gap } else { pos.y - wh - gap };
    let _ = w.set_position(PhysicalPosition::new(left, top));
    let _ = w.show();
    let _ = w.set_focus();
}

#[cfg(test)]
mod tests {
    use super::short;

    #[test]
    fn short_titles() {
        assert_eq!(short("4.700"), "4.700");
        assert_eq!(short("OPEN"), "OPEN");
        assert_eq!(short("229.4"), "229.4");
        assert_eq!(short("1234.56"), "1235");
    }
}
