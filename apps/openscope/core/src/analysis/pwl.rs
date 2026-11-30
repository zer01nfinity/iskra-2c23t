// SPICE piecewise-linear sources and arbitrary waveforms.
//   to_pwl:  capture -> LTspice "PWL file=" text (one "t v" pair per line)
//   from_pwl / from_csv: a file -> points, resampled for the generator's ARB
//   buffer (0..255 per sample, up to 2048 samples).
use super::js_format::{self, CSV_BOM};
use super::statistics::{seq_max, seq_min};
use regex::Regex;
use serde::{Deserialize, Serialize};
use std::sync::OnceLock;

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
pub struct PwlPoint {
    /// Seconds (or the sample index for a plain list of samples).
    pub t: f64,
    /// Volts (or whatever the file holds).
    pub v: f64,
    /// From a one-column list: equally spaced, wraps around when resampled.
    #[serde(default)]
    pub uniform: bool,
}

impl PwlPoint {
    pub fn new(t: f64, v: f64) -> Self {
        PwlPoint { t, v, uniform: false }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum PwlError {
    #[error("bad PWL point near \"{0}\"")]
    BadPoint(String),
    #[error("PWL time must not go backwards")]
    Backwards,
    #[error("PWL needs at least two points")]
    TooFewPoints,
    #[error("bad CSV row: {0}")]
    BadCsvRow(String),
    #[error("CSV time must not go backwards")]
    CsvBackwards,
    #[error("CSV needs at least two rows")]
    TooFewRows,
}

/// ARB bytes with the source range they were scaled from.
#[derive(Debug, Clone, PartialEq)]
pub struct ArbBytes {
    pub bytes: Vec<u8>,
    pub min: f64,
    pub max: f64,
    /// Source swing (max - min), volts for a PWL source.
    pub vpp: f64,
}

pub const ARB_MAX: usize = 2048;
pub const ARB_DEFAULT: usize = 1024;

/// A capture as an LTspice "PWL file=" text; every `decimate`-th sample (1: all).
pub fn to_pwl(samples_mv: &[f64], sample_ns: f64, decimate: usize) -> String {
    let mut out = format!(
        "* OpenScope F2C23T capture, {} samples, {} ns/sample\n",
        samples_mv.len(),
        js_format::number(sample_ns)
    );
    for (i, v) in samples_mv.iter().enumerate().step_by(decimate.max(1)) {
        out.push_str(&js_format::exponential(i as f64 * sample_ns / 1e9, 6));
        out.push(' ');
        out.push_str(&js_format::fixed(v / 1000.0, 4));
        out.push('\n');
    }
    out
}

fn spice_scale(suffix: &str) -> f64 {
    match suffix {
        "f" => 1e-15,
        "p" => 1e-12,
        "n" => 1e-9,
        "u" | "µ" => 1e-6,
        "m" => 1e-3,
        "k" => 1e3,
        "meg" => 1e6,
        "g" => 1e9,
        "t" => 1e12,
        _ => 1.0,
    }
}

/// SPICE number: "2.5u", "1m" (milli), "1meg", "10k", "3.3V", "1e-3s".
/// Case-insensitive like SPICE: "M" is milli, mega is "meg".
pub fn parse_spice_number(text: &str) -> Option<f64> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| {
        Regex::new(r"^(?i)([+-]?(?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:e[+-]?[0-9]+)?)(meg|[fpnuµmkgt])?[a-zµΩ°]*$").unwrap()
    });
    let m = re.captures(text.trim())?;
    let mut num = &m[1];
    num = num.strip_suffix('.').unwrap_or(num);
    num = num.strip_prefix('+').unwrap_or(num);
    let base: f64 = num.parse().ok()?;
    let scale = m.get(2).map_or(1.0, |s| spice_scale(&s.as_str().to_lowercase()));
    let v = base * scale;
    v.is_finite().then_some(v)
}

/// Lines split on "\n" with a trailing "\r" dropped.
fn lines(text: &str) -> impl Iterator<Item = &str> {
    text.split('\n').map(|l| l.strip_suffix('\r').unwrap_or(l))
}

/// PWL text (a file for "PWL file=", or an inline "PWL(...)" source) ->
/// points in seconds and volts. Lines starting with "+ " continue the
/// previous one; a time written as "+1m" is relative to the previous point.
pub fn from_pwl(text: &str) -> Result<Vec<PwlPoint>, PwlError> {
    let mut joined: Vec<String> = Vec::new();
    for line in lines(text) {
        let line = line.split(';').next().unwrap_or("");
        let l = line.trim();
        if l.is_empty() || l.starts_with('*') {
            continue;
        }
        match (l.strip_prefix('+'), joined.last_mut()) {
            (Some(rest), Some(last)) if rest.starts_with(char::is_whitespace) => {
                last.push(' ');
                last.push_str(rest);
            }
            _ => joined.push(l.to_string()),
        }
    }
    let mut body = joined.join(" ");
    static INLINE: OnceLock<Regex> = OnceLock::new();
    let inline = INLINE.get_or_init(|| Regex::new(r"(?i)pwl\s*\(([^)]*)\)").unwrap());
    if let Some(c) = inline.captures(&body) {
        body = c[1].to_string();
    }
    let tokens: Vec<&str> = body.split(|c: char| c.is_whitespace() || c == ',').filter(|s| !s.is_empty()).collect();
    let mut points: Vec<PwlPoint> = Vec::new();
    let mut last = 0.0;
    let mut k = 0;
    while k + 1 < tokens.len() {
        let rel = tokens[k].starts_with('+');
        let t = parse_spice_number(if rel { &tokens[k][1..] } else { tokens[k] });
        let v = parse_spice_number(tokens[k + 1]);
        let (Some(t), Some(v)) = (t, v) else {
            if points.is_empty() {
                // a header such as "time voltage": skip one token
                k += 1;
                continue;
            }
            return Err(PwlError::BadPoint(format!("{} {}", tokens[k], tokens[k + 1])));
        };
        let abs = if rel { last + t } else { t };
        if !points.is_empty() && abs < last {
            return Err(PwlError::Backwards);
        }
        points.push(PwlPoint::new(abs, v));
        last = abs;
        k += 2;
    }
    if points.len() < 2 {
        return Err(PwlError::TooFewPoints);
    }
    Ok(points)
}

/// CSV with one column (values, one per sample) or two (time, value).
/// Header rows are skipped; ";" files may use a decimal comma.
pub fn from_csv(text: &str) -> Result<Vec<PwlPoint>, PwlError> {
    let mut rows: Vec<Vec<f64>> = Vec::new();
    let body = text.strip_prefix(CSV_BOM).unwrap_or(text);
    for raw in lines(body) {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        let sep = if line.contains(';') {
            ';'
        } else if line.contains('\t') {
            '\t'
        } else {
            ','
        };
        let nums: Vec<Option<f64>> = line
            .split(sep)
            .map(|c| {
                let c = c.trim();
                if sep == ';' && c.contains(',') {
                    parse_spice_number(&c.replacen(',', ".", 1))
                } else {
                    parse_spice_number(c)
                }
            })
            .collect();
        let values: Vec<f64> = nums.iter().flatten().copied().collect();
        // a short row after two-column ones would leave the value undefined
        if values.len() != nums.len() || rows.first().is_some_and(|r| r.len() >= 2 && values.len() < 2) {
            if rows.is_empty() {
                continue; // header
            }
            return Err(PwlError::BadCsvRow(line.chars().take(40).collect()));
        }
        rows.push(values);
    }
    if rows.len() < 2 {
        return Err(PwlError::TooFewRows);
    }
    if rows[0].len() >= 2 {
        let points: Vec<PwlPoint> = rows.iter().map(|r| PwlPoint::new(r[0], r[1])).collect();
        if points.windows(2).any(|w| w[1].t < w[0].t) {
            return Err(PwlError::CsvBackwards);
        }
        return Ok(points);
    }
    Ok(rows.iter().enumerate().map(|(k, r)| PwlPoint { t: k as f64, v: r[0], uniform: true }).collect())
}

/// One period of `points` sampled at `n` equal steps (2...2048; the app uses
/// `ARB_DEFAULT`). Uniform sample lists (one CSV column) wrap from the last
/// value back to the first.
pub fn resample(points: &[PwlPoint], n: usize) -> Vec<f64> {
    let count = n.clamp(2, ARB_MAX);
    let Some(p0) = points.first() else { return Vec::new() };
    let mut pts = points.to_vec();
    if p0.uniform {
        pts.push(PwlPoint::new(points.len() as f64, p0.v));
    }
    let t0 = pts[0].t;
    let span = pts[pts.len() - 1].t - t0;
    if span <= 0.0 || span.is_nan() {
        return vec![pts[0].v; count];
    }
    let mut out = vec![0.0; count];
    let mut j = 0;
    for (k, o) in out.iter_mut().enumerate() {
        let t = t0 + span * k as f64 / count as f64;
        while j + 2 < pts.len() && pts[j + 1].t <= t {
            j += 1;
        }
        let a = pts[j];
        let b = pts[j + 1];
        let f = if b.t > a.t { (t - a.t) / (b.t - a.t) } else { 0.0 };
        *o = a.v + (b.v - a.v) * f;
    }
    out
}

/// Values -> ARB bytes, min..max mapped to 0..255 (the output swing is set
/// with the generator amplitude); a flat input gives 128.
pub fn to_arb_bytes(values: &[f64]) -> ArbBytes {
    let lo = seq_min(values).unwrap_or(f64::INFINITY);
    let hi = seq_max(values).unwrap_or(f64::NEG_INFINITY);
    let span = hi - lo;
    let bytes = values
        .iter()
        .map(|v| {
            if span <= 0.0 || span.is_nan() {
                return 128;
            }
            let x = js_format::round((v - lo) / span * 255.0);
            if !x.is_finite() {
                return 0; // like a Uint8Array store of NaN
            }
            x.clamp(0.0, 255.0) as u8
        })
        .collect();
    ArbBytes { bytes, min: lo, max: hi, vpp: span }
}

/// Period of the source points in seconds (for the generator frequency),
/// or None for a plain list of samples.
pub fn period_of(points: &[PwlPoint]) -> Option<f64> {
    let (first, last) = (points.first()?, points.last()?);
    if first.uniform {
        return None;
    }
    let span = last.t - first.t;
    (span > 0.0).then_some(span)
}
