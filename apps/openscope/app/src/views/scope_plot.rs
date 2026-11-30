// The oscilloscope screen: a device-like grid and the traces of the selected
// view, drawn with the painter (min/max per pixel column for the captures).
use super::{format_hz, ScopeMode, ScopeState};
use crate::l;
use crate::theme;
use eframe::egui::{self, Align2, Color32, CornerRadius, FontId, Painter, Pos2, Rect, Sense, Shape, Stroke, Vec2};
use openscope_core::analysis::power::PowerAnalysis;
use openscope_core::analysis::references::RefSlot;
use openscope_core::analysis::spectrum::Spectrum;
use openscope_core::analysis::vi_curve::{nice_range, XyPairs};
use openscope_core::protocol::replies::WaveCapture;
use openscope_core::protocol::units;

const PURPLE: Color32 = Color32::from_rgb(175, 82, 222);

pub fn show(ui: &mut egui::Ui, st: &ScopeState, size: Vec2) {
    let (rect, _) = ui.allocate_exact_size(size, Sense::hover());
    let painter = ui.painter_at(rect);
    painter.rect_filled(rect, CornerRadius::same(8), Color32::from_black_alpha(217));
    let r = rect.shrink(4.0);
    grid(&painter, r);
    let secondary = theme::secondary(ui);
    match st.mode {
        ScopeMode::Signal | ScopeMode::Decoder => signal(&painter, r, st),
        ScopeMode::Spectrum => spectrum(&painter, r, st),
        ScopeMode::Bode => bode(&painter, r, st, secondary),
        ScopeMode::Xy => xy(&painter, r, st),
        ScopeMode::Power => power(&painter, r, st),
    }
    if st.capture.is_none() && st.mode != ScopeMode::Bode {
        painter.text(
            rect.center(),
            Align2::CENTER_CENTER,
            l!("Натисніть «Наживо» або «Захопити»", "Press Live or Capture"),
            FontId::proportional(14.0),
            secondary,
        );
    }
}

fn grid(p: &Painter, r: Rect) {
    let thin = Stroke::new(1.0, Color32::from_white_alpha(20));
    for i in 0..=12 {
        let x = r.left() + r.width() * i as f32 / 12.0;
        p.line_segment([Pos2::new(x, r.top()), Pos2::new(x, r.bottom())], thin);
    }
    for i in 0..=8 {
        let y = r.top() + r.height() * i as f32 / 8.0;
        p.line_segment([Pos2::new(r.left(), y), Pos2::new(r.right(), y)], thin);
    }
    let axes = Stroke::new(1.0, Color32::from_white_alpha(46));
    let c = r.center();
    p.line_segment([Pos2::new(c.x, r.top()), Pos2::new(c.x, r.bottom())], axes);
    p.line_segment([Pos2::new(r.left(), c.y), Pos2::new(r.right(), c.y)], axes);
}

/// Polyline with min/max per pixel column, so a 2048-point capture stays crisp.
fn trace(v: &[f64], r: Rect, range: f64, offset: f64) -> Vec<Pos2> {
    if v.len() < 2 || range <= 0.0 {
        return Vec::new();
    }
    let cols = (r.width() as usize).max(1);
    let per = v.len() as f64 / cols as f64;
    let mid = r.center().y;
    let half = r.height() as f64 / 2.0;
    let y = |mv: f64| (mid as f64 - (mv - offset) / range * half) as f32;
    let mut out = Vec::with_capacity(cols * 2 + 1);
    for c in 0..cols {
        let a = ((c as f64 * per) as usize).min(v.len() - 1);
        let b = v.len().min((a + 1).max(((c + 1) as f64 * per) as usize));
        let chunk = &v[a..b];
        let x = r.left() + c as f32;
        let (mut lo, mut hi) = (f64::INFINITY, f64::NEG_INFINITY);
        for &s in chunk {
            lo = lo.min(s);
            hi = hi.max(s);
        }
        if c == 0 {
            out.push(Pos2::new(x, y(chunk[0])));
        }
        out.push(Pos2::new(x, y(hi)));
        out.push(Pos2::new(x, y(lo)));
    }
    out
}

fn line(p: &Painter, pts: Vec<Pos2>, width: f32, color: Color32) {
    if pts.len() > 1 {
        p.add(Shape::line(pts, Stroke::new(width, color)));
    }
}

fn range(c: &WaveCapture) -> f64 {
    let m = c.ch1.iter().chain(&c.ch2).fold(0.0_f64, |m, v| m.max(v.abs()));
    let div = c.vdiv_mv[0].max(c.vdiv_mv[1]);
    (if div > 0.0 { div * 4.0 } else { 0.0 }).max(m * 1.1).max(1.0)
}

fn label(p: &Painter, r: Rect, text: &str, color: Color32) {
    p.text(Pos2::new(r.left() + 8.0, r.bottom() - 10.0), Align2::LEFT_CENTER, text, FontId::monospace(11.0), color);
}

fn x_at(r: Rect, i: usize, n: usize) -> f32 {
    r.left() + r.width() * i as f32 / n.max(1) as f32
}

fn signal(p: &Painter, r: Rect, st: &ScopeState) {
    let Some(c) = &st.capture else { return };
    let rng = range(c);
    if st.refs.visible {
        for (slot, wave) in &st.refs.slots {
            let color = if *slot == RefSlot::A { Color32::from_white_alpha(89) } else { PURPLE.gamma_multiply(0.45) };
            let pts = trace(&wave.ch1, r, rng, 0.0);
            if pts.len() > 1 {
                p.extend(Shape::dashed_line(&pts, Stroke::new(1.0, color), 4.0, 3.0));
            }
        }
    }
    if let Some(m) = st.mask.mask() {
        let green = theme::GREEN.gamma_multiply(0.5);
        line(p, trace(&m.hi, r, rng, 0.0), 1.0, green);
        line(p, trace(&m.lo, r, rng, 0.0), 1.0, green);
        if let Some(first) = st.mask.last().and_then(|l| l.first) {
            let x = x_at(r, first, c.ch1.len());
            p.line_segment([Pos2::new(x, r.top()), Pos2::new(x, r.bottom())], Stroke::new(2.0, theme::RED));
        }
    }
    if st.show[1] {
        line(p, trace(&c.ch2, r, rng, 0.0), 1.4, theme::CH2);
    }
    if st.show[0] {
        line(p, trace(&c.ch1, r, rng, 0.0), 1.4, theme::CH1);
    }
    if st.mode == ScopeMode::Decoder {
        let n = c.ch1.len();
        for f in &st.decoded {
            let x0 = x_at(r, f.start, n);
            let x1 = x_at(r, f.end, n);
            let bx = Rect::from_min_size(Pos2::new(x0, r.top() + 6.0), Vec2::new((x1 - x0).max(14.0), 18.0));
            let fill = if f.error.is_none() { theme::GREEN.gamma_multiply(0.25) } else { theme::RED.gamma_multiply(0.35) };
            p.rect_filled(bx, CornerRadius::same(3), fill);
            p.text(bx.center(), Align2::CENTER_CENTER, f.label(), FontId::monospace(10.0), Color32::WHITE);
        }
    }
    label(p, r, &format!("{}/div", units::si4(Some(rng / 4.0 / 1000.0), "V")), theme::CH1);
}

fn spectrum(p: &Painter, r: Rect, st: &ScopeState) {
    let Some(c) = &st.capture else { return };
    for (k, ch) in [&c.ch1, &c.ch2].into_iter().enumerate() {
        if !st.show[k] {
            continue;
        }
        let Some(s) = Spectrum::new(ch, c.sample_ns).filter(|s| s.db.len() > 1) else { continue };
        let (top, bottom) = (20.0, -100.0);
        let n = s.db.len();
        let pts: Vec<Pos2> = s
            .db
            .iter()
            .enumerate()
            .map(|(i, db)| {
                let x = r.left() + r.width() * i as f32 / (n - 1) as f32;
                let y = r.top() + r.height() * ((top - db.clamp(bottom, top)) / (top - bottom)) as f32;
                Pos2::new(x, y)
            })
            .collect();
        line(p, pts, 1.2, if k == 0 { theme::CH1 } else { theme::CH2 });
        if k == 0 || !st.show[0] {
            let text = format!(
                "PK {} {:.1} dBV · 0…{}",
                format_hz(s.peak.hz),
                s.peak.db,
                format_hz(s.bin_hz * n as f64)
            );
            label(p, r, &text, Color32::WHITE);
        }
    }
}

fn bode(p: &Painter, r: Rect, st: &ScopeState, secondary: Color32) {
    let pts = &st.bode;
    let (f0, f1) = match (pts.first(), pts.last()) {
        (Some(a), Some(b)) if pts.len() > 1 && b.hz > a.hz && a.hz > 0.0 => (a.hz, b.hz),
        _ => {
            p.text(r.center(), Align2::CENTER_CENTER, l!("Немає результатів Bode", "No Bode results"), FontId::proportional(14.0), secondary);
            return;
        }
    };
    let lx = |f: f64| r.left() + r.width() * ((f / f0).log10() / (f1 / f0).log10()) as f32;
    let half = r.height() / 2.0;
    let mag: Vec<Pos2> =
        pts.iter().map(|q| Pos2::new(lx(q.hz), r.top() + half * ((20.0 - q.db.clamp(-60.0, 20.0)) / 80.0) as f32)).collect();
    let ph: Vec<Pos2> = pts
        .iter()
        .map(|q| Pos2::new(lx(q.hz), r.center().y + half * ((180.0 - q.deg.clamp(-180.0, 180.0)) / 360.0) as f32))
        .collect();
    line(p, mag, 1.6, theme::CYAN);
    line(p, ph, 1.6, theme::AMBER);
    let text = format!(
        "{} … {}   {}",
        format_hz(f0),
        format_hz(f1),
        l!("дБ (+20…−60) · фаза (±180°)", "dB (+20…−60) · phase (±180°)")
    );
    label(p, r, &text, Color32::WHITE);
}

fn xy(p: &Painter, r: Rect, st: &ScopeState) {
    let Some(c) = &st.capture else { return };
    let xy = XyPairs::from_channels(&c.ch1, &c.ch2, Some(st.shunt_ohm));
    let (xr, yr) = (nice_range(&xy.x), nice_range(&xy.y));
    if xr <= 0.0 || yr <= 0.0 {
        return;
    }
    let ctr = r.center();
    let (hw, hh) = (r.width() as f64 / 2.0, r.height() as f64 / 2.0);
    let dots: Vec<Shape> = xy
        .x
        .iter()
        .zip(&xy.y)
        .map(|(x, y)| {
            let pt = Pos2::new(ctr.x + (x / xr * hw) as f32, ctr.y - (y / yr * hh) as f32);
            Shape::rect_filled(Rect::from_center_size(pt, Vec2::splat(2.0)), CornerRadius::same(1), theme::GREEN)
        })
        .collect();
    p.extend(dots);
    label(p, r, &format!("X ±{}   Y ±{}", units::si4(Some(xr), "V"), units::si4(Some(yr), "A")), Color32::WHITE);
}

fn power(p: &Painter, r: Rect, st: &ScopeState) {
    let Some(c) = &st.capture else { return };
    let Some(pa) = PowerAnalysis::new(&c.ch1, &c.ch2, c.sample_ns, st.probe, st.amps_per_volt) else { return };
    let rng = pa.p.iter().fold(0.0_f64, |m, v| m.max(v.abs())).max(1e-9) * 1.1;
    line(p, trace(&pa.p, r, rng, 0.0), 1.4, theme::ORANGE);
    label(p, r, &format!("P ±{}", units::si4(Some(rng), "W")), theme::ORANGE);
}
