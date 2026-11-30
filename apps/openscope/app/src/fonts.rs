// The system's own UI fonts, so the app looks native on each OS: SF Pro and
// SF Mono on macOS, Segoe UI and Consolas on Windows, Cantarell / Noto /
// DejaVu on Linux. Two weights are used (regular and semibold) plus a bold
// monospace for readings; egui's built-in fonts stay as the fallback for
// anything the system fonts lack.
use eframe::egui::{self, FontData, FontDefinitions, FontFamily};
use eframe::epaint::text::{FontTweak, VariationCoords};
use std::sync::Arc;

/// Family names registered next to egui's Proportional / Monospace.
pub const SEMIBOLD: &str = "semibold";
pub const MONO_BOLD: &str = "mono-bold";

/// A font file and, for variable fonts, the weight to use.
struct Face {
    path: &'static str,
    weight: Option<f32>,
}

const fn f(path: &'static str, weight: Option<f32>) -> Face {
    Face { path, weight }
}

#[cfg(target_os = "macos")]
fn candidates() -> [Vec<Face>; 4] {
    [
        vec![f("/System/Library/Fonts/SFNS.ttf", Some(400.0)), f("/System/Library/Fonts/Helvetica.ttc", None)],
        vec![f("/System/Library/Fonts/SFNS.ttf", Some(590.0))],
        vec![f("/System/Library/Fonts/SFNSMono.ttf", Some(450.0)), f("/System/Library/Fonts/Menlo.ttc", None)],
        vec![f("/System/Library/Fonts/SFNSMono.ttf", Some(700.0)), f("/System/Library/Fonts/Menlo.ttc", None)],
    ]
}

#[cfg(windows)]
fn candidates() -> [Vec<Face>; 4] {
    [
        vec![f("C:\\Windows\\Fonts\\segoeui.ttf", None)],
        vec![f("C:\\Windows\\Fonts\\seguisb.ttf", None), f("C:\\Windows\\Fonts\\segoeuib.ttf", None)],
        vec![f("C:\\Windows\\Fonts\\consola.ttf", None), f("C:\\Windows\\Fonts\\cour.ttf", None)],
        vec![f("C:\\Windows\\Fonts\\consolab.ttf", None), f("C:\\Windows\\Fonts\\courbd.ttf", None)],
    ]
}

#[cfg(not(any(target_os = "macos", windows)))]
fn candidates() -> [Vec<Face>; 4] {
    [
        vec![
            f("/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", None),
            f("/usr/share/fonts/noto/NotoSans-Regular.ttf", None),
            f("/usr/share/fonts/google-noto/NotoSans-Regular.ttf", None),
            f("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", None),
            f("/usr/share/fonts/TTF/DejaVuSans.ttf", None),
        ],
        vec![
            f("/usr/share/fonts/truetype/noto/NotoSans-SemiBold.ttf", None),
            f("/usr/share/fonts/noto/NotoSans-SemiBold.ttf", None),
            f("/usr/share/fonts/google-noto/NotoSans-SemiBold.ttf", None),
            f("/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf", None),
            f("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", None),
            f("/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", None),
        ],
        vec![
            f("/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf", None),
            f("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", None),
            f("/usr/share/fonts/TTF/DejaVuSansMono.ttf", None),
        ],
        vec![
            f("/usr/share/fonts/truetype/noto/NotoSansMono-Bold.ttf", None),
            f("/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf", None),
            f("/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf", None),
        ],
    ]
}

fn load(faces: &[Face]) -> Option<FontData> {
    faces.iter().find_map(|face| {
        let bytes = std::fs::read(face.path).ok()?;
        let mut data = FontData::from_owned(bytes);
        if let Some(w) = face.weight {
            data.tweak = FontTweak { coords: VariationCoords::new([(b"wght", w)]), ..Default::default() };
        }
        Some(data)
    })
}

pub fn install(ctx: &egui::Context) {
    let mut defs = FontDefinitions::default();
    let fallback_prop = defs.families.get(&FontFamily::Proportional).cloned().unwrap_or_default();
    let fallback_mono = defs.families.get(&FontFamily::Monospace).cloned().unwrap_or_default();
    let [regular, semibold, mono, mono_bold] = candidates();
    let mut family = |name: &str, faces: &[Face], family: FontFamily, fallback: &[String]| {
        let mut list = Vec::new();
        if let Some(data) = load(faces) {
            defs.font_data.insert(name.to_string(), Arc::new(data));
            list.push(name.to_string());
        }
        list.extend(fallback.iter().cloned());
        defs.families.insert(family, list);
    };
    family("sys-regular", &regular, FontFamily::Proportional, &fallback_prop);
    family("sys-semibold", &semibold, FontFamily::Name(SEMIBOLD.into()), &fallback_prop);
    family("sys-mono", &mono, FontFamily::Monospace, &fallback_mono);
    family("sys-mono-bold", &mono_bold, FontFamily::Name(MONO_BOLD.into()), &fallback_mono);
    ctx.set_fonts(defs);
}
