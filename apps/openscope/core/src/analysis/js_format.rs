// Number and time formatting that matches the old desktop app's JavaScript
// output byte for byte (CSV exports, PWL files, labels), so files written by
// any version of the app look the same.

/// CSV text starts with this byte order mark so spreadsheet apps read UTF-8.
pub const CSV_BOM: &str = "\u{FEFF}";

/// Math.round: halves go up (towards +infinity).
pub fn round(x: f64) -> f64 {
    (x + 0.5).floor()
}

fn non_finite(v: f64) -> String {
    if v.is_nan() {
        "NaN".into()
    } else if v > 0.0 {
        "Infinity".into()
    } else {
        "-Infinity".into()
    }
}

/// True when `v` lies exactly halfway between two `digits`-digit results of
/// fixed ("f") or exponential ("e") formatting (Rust then rounds to even, JS
/// away from zero).
fn is_tie(v: f64, digits: usize, exp_style: bool) -> bool {
    let s = if exp_style { format!("{:.*e}", digits + 25, v.abs()) } else { format!("{:.*}", digits + 25, v.abs()) };
    let mantissa = s.split('e').next().unwrap_or(&s);
    let Some(dot) = mantissa.find('.') else { return false };
    let tail: Vec<char> = mantissa[dot + 1..].chars().skip(digits).collect();
    tail.first() == Some(&'5') && tail[1..].iter().all(|c| *c == '0')
}

/// `v` moved off an exact tie, away from zero, so formatting rounds like JS.
fn untied(v: f64, digits: usize, exp_style: bool) -> f64 {
    if v == 0.0 || !is_tie(v, digits, exp_style) {
        return v;
    }
    if v > 0.0 {
        v.next_up()
    } else {
        v.next_down()
    }
}

/// Number.prototype.toFixed (ties away from zero; -0 prints as "0").
pub fn fixed(v: f64, digits: i64) -> String {
    if !v.is_finite() {
        return non_finite(v);
    }
    let d = digits.max(0) as usize;
    let x = if v == 0.0 { 0.0 } else { untied(v, d, false) };
    let s = format!("{:.*}", d, x);
    // "-0.00" for tiny negatives, like printf
    s
}

/// Number.prototype.toExponential: "2.000000e-8", "1.2345e+4".
pub fn exponential(v: f64, digits: i64) -> String {
    if !v.is_finite() {
        return non_finite(v);
    }
    let d = digits.max(0) as usize;
    let x = if v == 0.0 { 0.0 } else { untied(v, d, true) };
    let s = format!("{:.*e}", d, x);
    let (mantissa, exp) = s.split_once('e').unwrap();
    let exp: i64 = exp.parse().unwrap_or(0);
    format!("{mantissa}e{}{}", if exp < 0 { '-' } else { '+' }, exp.abs())
}

/// Number.prototype.toPrecision: fixed notation unless the exponent is below
/// -6 or at least `digits`.
pub fn precision(v: f64, digits: i64) -> String {
    if !v.is_finite() {
        return non_finite(v);
    }
    let p = digits.max(1) as usize;
    if v == 0.0 {
        return if p > 1 { format!("0.{}", "0".repeat(p - 1)) } else { "0".into() };
    }
    let v = untied(v, p - 1, true);
    let s = format!("{:.*e}", p - 1, v);
    let exp: i64 = s.split_once('e').map(|(_, e)| e.parse().unwrap_or(0)).unwrap_or(0);
    if exp < -6 || exp >= p as i64 {
        return exponential(v, p as i64 - 1);
    }
    format!("{:.*}", (p as i64 - 1 - exp).max(0) as usize, v)
}

/// String(number) for the values the app prints (no exponent below 1e21).
pub fn number(v: f64) -> String {
    if !v.is_finite() {
        return non_finite(v);
    }
    if v == v.round() && v.abs() < 1e15 {
        return (v as i64).to_string();
    }
    format!("{v}")
}

/// Date.prototype.toISOString for a time in milliseconds since 1970:
/// "2026-10-28T12:34:56.789Z" (UTC).
pub fn iso_timestamp_ms(ms: f64) -> String {
    if !ms.is_finite() {
        return "Invalid Date".into();
    }
    let total = ms.floor() as i64;
    let mut days = total / 86_400_000;
    let mut rem = total % 86_400_000;
    if rem < 0 {
        rem += 86_400_000;
        days -= 1;
    }
    // days -> civil date (Howard Hinnant's algorithm)
    let z = days + 719_468;
    let era = (if z >= 0 { z } else { z - 146_096 }) / 146_097;
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + i64::from(m <= 2);
    let h = rem / 3_600_000;
    let mi = (rem / 60000) % 60;
    let s = (rem / 1000) % 60;
    let ms_part = rem % 1000;
    format!("{y:04}-{m:02}-{d:02}T{h:02}:{mi:02}:{s:02}.{ms_part:03}Z")
}

pub fn iso_timestamp(t: std::time::SystemTime) -> String {
    let ms = match t.duration_since(std::time::UNIX_EPOCH) {
        Ok(d) => d.as_secs_f64() * 1000.0,
        Err(e) => -e.duration().as_secs_f64() * 1000.0,
    };
    iso_timestamp_ms(ms)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn like_javascript() {
        assert_eq!(fixed(1.005, 2), "1.00"); // 1.005 is below the tie in binary, as in JS
        assert_eq!(fixed(0.125, 2), "0.13"); // exact tie: away from zero
        assert_eq!(fixed(-0.125, 2), "-0.13");
        assert_eq!(fixed(2.5, 0), "3");
        assert_eq!(exponential(2e-8, 6), "2.000000e-8");
        assert_eq!(exponential(12345.0, 4), "1.2345e+4");
        assert_eq!(precision(0.000123456, 3), "0.000123");
        assert_eq!(precision(1234567.0, 3), "1.23e+6");
        assert_eq!(precision(0.0, 3), "0.00");
        assert_eq!(number(3.0), "3");
        assert_eq!(number(0.1), "0.1");
        assert_eq!(iso_timestamp_ms(1_793_190_896_789.0), "2026-10-28T12:34:56.789Z");
        assert_eq!(iso_timestamp_ms(0.0), "1970-01-01T00:00:00.000Z");
    }
}
