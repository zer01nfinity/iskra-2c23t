// The app language. Strings live next to the code that uses them:
// `l!("Мультиметр", "Multimeter")` gives Ukrainian and English inline; the
// other languages come from i18n/app.csv through the generated
// `i18n_table.rs` (tools/i18n_gen.py), and a missing translation falls back
// to English.
use crate::i18n_table::{lookup, LANGUAGES};
use std::sync::RwLock;

static CODE: RwLock<&'static str> = RwLock::new("uk");

/// `l!(uk, en)`: the text in the current language.
#[macro_export]
macro_rules! l {
    ($uk:literal, $en:literal $(,)?) => {
        $crate::i18n::tr($uk, $en)
    };
}

pub fn tr(uk: &'static str, en: &'static str) -> &'static str {
    match code() {
        "uk" => uk,
        "en" => en,
        c => lookup(en, c).unwrap_or(en),
    }
}

pub fn code() -> &'static str {
    *CODE.read().unwrap()
}

/// Switches the language; unknown codes are ignored.
pub fn set_code(code: &str) -> bool {
    match LANGUAGES.iter().find(|(c, _, _)| *c == code) {
        Some((c, _, _)) => {
            *CODE.write().unwrap() = c;
            true
        }
        None => false,
    }
}

pub fn languages() -> &'static [(&'static str, &'static str, &'static str)] {
    LANGUAGES
}

/// First start: the system language when we have it, else Ukrainian.
pub fn system_default() -> &'static str {
    let sys = sys_locale::get_locale().unwrap_or_default();
    let prefix = sys.get(..2).unwrap_or("").to_lowercase();
    LANGUAGES.iter().find(|(c, _, _)| *c == prefix).map_or("uk", |(c, _, _)| c)
}

/// printf-style placeholders of the shared strings ("%d", "%@", "%.1f"),
/// filled in order.
pub fn fill(template: &str, args: &[&dyn std::fmt::Display]) -> String {
    let mut out = String::with_capacity(template.len() + 16);
    let mut args = args.iter();
    let mut chars = template.chars().peekable();
    while let Some(c) = chars.next() {
        if c != '%' {
            out.push(c);
            continue;
        }
        let mut spec = String::new();
        while let Some(&n) = chars.peek() {
            if n.is_ascii_digit() || n == '.' {
                spec.push(n);
                chars.next();
            } else {
                break;
            }
        }
        match chars.next() {
            Some('%') => out.push('%'),
            Some('d') | Some('@') | Some('s') => {
                if let Some(a) = args.next() {
                    out.push_str(&a.to_string());
                }
            }
            Some('f') => {
                if let Some(a) = args.next() {
                    let text = a.to_string();
                    match (spec.strip_prefix('.').and_then(|p| p.parse::<usize>().ok()), text.parse::<f64>()) {
                        (Some(p), Ok(v)) => out.push_str(&format!("{v:.p$}")),
                        _ => out.push_str(&text),
                    }
                }
            }
            Some(other) => {
                out.push('%');
                out.push_str(&spec);
                out.push(other);
            }
            None => out.push('%'),
        }
    }
    out
}

/// Texts of the analysis keys (meter display, alarms).
pub fn key_text(key: &str) -> String {
    match key {
        "db" => l!("дБ", "dB"),
        "d_short" => l!("коротке замикання", "short"),
        "d_schottky" => l!("Шотткі / германій", "Schottky / germanium"),
        "d_si" => l!("кремнієвий діод", "silicon diode"),
        "d_double" => l!("два переходи", "two junctions"),
        "d_led" => l!("світлодіод", "LED"),
        "d_high" => l!("високий спад / обрив", "high drop / open"),
        "d_open" => l!("розрив — діод не підключено", "open — no diode"),
        "live_yes" => l!("ФАЗА! Небезпечна напруга", "LIVE! Dangerous voltage"),
        "live_no" => l!("фази немає", "no live wire"),
        "overload" => l!("перевантаження", "overload"),
        "beyondRange" => l!("поза діапазоном", "beyond the range"),
        "notDmm" => l!(
            "Прилад не на екрані мультиметра — натисніть, щоб перейти",
            "The meter is not on its multimeter screen — click to switch"
        ),
        "hvDanger" => l!("НЕБЕЗПЕЧНА НАПРУГА", "DANGEROUS VOLTAGE"),
        "hvWarn" => l!("Висока напруга ≥ 30 В", "High voltage ≥ 30 V"),
        other => return other.to_string(),
    }
    .to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fill_placeholders() {
        assert_eq!(fill("recording: %d samples every %d s", &[&12, &1]), "recording: 12 samples every 1 s");
        assert_eq!(fill("%.1f fps", &[&12.345]), "12.3 fps");
        assert_eq!(fill("100%", &[]), "100%");
    }

    #[test]
    fn every_language_has_a_name() {
        assert!(languages().iter().any(|(c, _, _)| *c == "uk"));
        assert!(set_code("en"));
        assert_eq!(tr("Мова", "Language"), "Language");
        assert!(!set_code("xx"));
    }
}
