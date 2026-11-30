// Firmware unit tokens, SI conversion and number formatting.

#[derive(Debug, Clone, PartialEq)]
pub struct UnitInfo {
    pub text: String,
    pub factor: f64,
    pub base: String,
}

fn table(token: &str) -> Option<(&'static str, f64, &'static str)> {
    Some(match token {
        "V" => ("V", 1.0, "V"),
        "MV" => ("mV", 1e-3, "V"),
        "A" => ("A", 1.0, "A"),
        "MA" => ("mA", 1e-3, "A"),
        "UA" => ("µA", 1e-6, "A"),
        "OHM" => ("Ω", 1.0, "Ω"),
        "KOHM" => ("kΩ", 1e3, "Ω"),
        "MOHM" => ("MΩ", 1e6, "Ω"), // mega
        "F" => ("F", 1.0, "F"),
        "MF" => ("mF", 1e-3, "F"), // milli
        "UF" => ("µF", 1e-6, "F"),
        "NF" => ("nF", 1e-9, "F"),
        "DEG" => ("°C", 1.0, "°C"),
        _ => return None,
    })
}

pub fn info(token: &str) -> UnitInfo {
    match table(&token.to_uppercase()) {
        Some((text, factor, base)) => UnitInfo { text: text.into(), factor, base: base.into() },
        None => UnitInfo { text: token.into(), factor: 1.0, base: token.into() },
    }
}

/// "-12.5", "3" — what the firmware sends for numbers (no exponent, no sign "+").
pub fn is_numeric(s: &str) -> bool {
    let s = s.trim_matches(' ');
    let s = s.strip_prefix('-').unwrap_or(s);
    let (int, frac) = match s.split_once('.') {
        Some((i, f)) => (i, Some(f)),
        None => (s, None),
    };
    let digits = |p: &str| !p.is_empty() && p.bytes().all(|b| b.is_ascii_digit());
    digits(int) && frac.is_none_or(digits)
}

/// Value in base units (V, A, Ω, F, °C) or None.
pub fn to_base(value: &str, token: &str) -> Option<f64> {
    if !is_numeric(value) {
        return None;
    }
    let v: f64 = value.trim_matches(' ').parse().ok()?;
    Some(v * info(token).factor)
}

const PREFIXES: [(f64, &str); 8] =
    [(1e9, "G"), (1e6, "M"), (1e3, "k"), (1.0, ""), (1e-3, "m"), (1e-6, "µ"), (1e-9, "n"), (1e-12, "p")];

/// 0.004712 V -> "4.712 mV" with `digits` significant digits; trailing zeros
/// kept when `fixed` is set (axis labels with a common step).
pub fn si(v: Option<f64>, base: &str, digits: usize, fixed: bool) -> String {
    let Some(v) = v.filter(|v| v.is_finite()) else { return "—".into() };
    if base == "°C" || base.is_empty() {
        return format!("{:.*} {}", digits.saturating_sub(3), v, base).trim_matches(' ').to_string();
    }
    let a = v.abs();
    let (f, p) = if a == 0.0 {
        (1.0, "")
    } else {
        PREFIXES.iter().copied().find(|(f, _)| a >= f * 0.99995).unwrap_or(PREFIXES[PREFIXES.len() - 1])
    };
    let scaled = v / f;
    let mut text = precision(scaled, digits);
    if !fixed {
        if let Ok(d) = text.parse::<f64>() {
            text = trimmed(d);
        }
    }
    if text == "-0" {
        text = "0".into();
    }
    format!("{text} {p}{base}")
}

/// `si` with the usual 4 digits.
pub fn si4(v: Option<f64>, base: &str) -> String {
    si(v, base, 4, false)
}

/// JavaScript-like toPrecision.
pub fn precision(v: f64, digits: usize) -> String {
    if v == 0.0 {
        return format!("{:.*}", digits.saturating_sub(1), 0.0);
    }
    let mag = v.abs().log10().floor() as i64;
    let decimals = (digits as i64 - 1 - mag).max(0) as usize;
    format!("{:.*}", decimals, v)
}

/// Like printf("%.12g") with trailing zeros removed: 1.5, 1200, 1e-07.
pub fn trimmed(v: f64) -> String {
    g_format(v, 12)
}

/// printf("%.<p>g") without trailing zeros (what "%g" prints).
pub fn g_format(v: f64, p: usize) -> String {
    if !v.is_finite() {
        return if v.is_nan() {
            "nan".into()
        } else if v > 0.0 {
            "inf".into()
        } else {
            "-inf".into()
        };
    }
    if v == 0.0 {
        return if v.is_sign_negative() { "-0".into() } else { "0".into() };
    }
    let p = p.max(1);
    // exponent after rounding to p significant digits
    let sci = format!("{:.*e}", p - 1, v);
    let (mant, exp) = sci.split_once('e').unwrap();
    let exp: i64 = exp.parse().unwrap();
    if exp < -4 || exp >= p as i64 {
        let mant = strip_zeros(mant);
        let sign = if exp < 0 { '-' } else { '+' };
        format!("{mant}e{sign}{:02}", exp.abs())
    } else {
        let decimals = (p as i64 - 1 - exp).max(0) as usize;
        strip_zeros(&format!("{:.*}", decimals, v))
    }
}

fn strip_zeros(s: &str) -> String {
    if !s.contains('.') {
        return s.to_string();
    }
    let s = s.trim_end_matches('0');
    s.trim_end_matches('.').to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn units() {
        assert_eq!(to_base("4.7", "KOHM"), Some(4700.0));
        assert_eq!(to_base("OPEN", "OHM"), None);
        assert_eq!(si4(Some(0.004712), "V"), "4.712 mV");
        assert_eq!(si4(Some(4700.0), "Ω"), "4.7 kΩ");
        assert_eq!(si4(Some(0.0), "V"), "0 V");
        assert_eq!(si4(Some(1e-9 * 4.7), "F"), "4.7 nF");
        assert_eq!(si4(Some(25.3), "°C"), "25.3 °C");
        assert_eq!(si4(None, "V"), "—");
        assert_eq!(info("MOHM").factor, 1e6);
        assert_eq!(si(Some(1000.0), "Hz", 6, false), "1 kHz");
        assert_eq!(si(Some(0.5), "V", 3, true), "500 mV");
    }

    #[test]
    fn g_format_matches_printf() {
        assert_eq!(trimmed(1.5), "1.5");
        assert_eq!(trimmed(1200.0), "1200");
        assert_eq!(trimmed(1e-7), "1e-07");
        assert_eq!(trimmed(0.1 + 0.2), "0.3");
        assert_eq!(g_format(123456.0, 3), "1.23e+05");
        assert_eq!(g_format(-0.000123, 6), "-0.000123");
    }
}
