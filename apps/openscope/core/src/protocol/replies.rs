// Parsers for the firmware's text replies (docs/REMOTE.md; the golden lines
// in tests/fixtures/remote_replies.txt are checked by the tests below).
use super::units;
use regex::Regex;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::sync::OnceLock;

pub fn is_error_reply(line: &str) -> bool {
    line.starts_with("ERR")
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Idn {
    pub model: String,
    pub hw: String,
    pub version: String,
    /// [year, month, patch, u-release]
    pub build: [i64; 4],
}

impl Idn {
    /// "OpenScope,F2C23T,HW4.0,v2026.10.1-u7"
    pub fn parse(line: &str) -> Option<Idn> {
        let f: Vec<&str> = line.split(',').collect();
        if f.len() < 4 || f[0] != "OpenScope" {
            return None;
        }
        static RE: OnceLock<Regex> = OnceLock::new();
        let re = RE.get_or_init(|| Regex::new(r"^v?(\d+)\.(\d+)\.(\d+)(?:-u(\d+))?").unwrap());
        let build = match re.captures(f[3]) {
            Some(c) => {
                let n = |i: usize| c.get(i).and_then(|m| m.as_str().parse().ok()).unwrap_or(0);
                [n(1), n(2), n(3), n(4)]
            }
            None => [0; 4],
        };
        Some(Idn { model: f[1].into(), hw: f[2].into(), version: f[3..].join(","), build })
    }

    pub fn at_least(&self, b: [i64; 4]) -> bool {
        self.build >= b
    }
}

/// What the firmware supports, decided from *IDN? rather than from errors.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct Capabilities {
    pub meas_all: bool,
    pub bootloader: bool,
    pub raw_and_sys: bool,
    /// MEAS:STREAM, SCREENSHOT:RLE?, BODE?, LOG:*
    pub u8: bool,
    /// ARB:*, MEAS:TOL, MEAS:ESERIES?, MEAS:BREAKS?
    pub u9: bool,
}

impl Capabilities {
    pub fn new(idn: Option<&Idn>) -> Self {
        let Some(idn) = idn else { return Self::default() };
        Capabilities {
            meas_all: idn.at_least([2026, 10, 1, 3]),
            bootloader: idn.at_least([2026, 10, 1, 4]) && idn.hw == "HW4.0",
            raw_and_sys: idn.at_least([2026, 10, 1, 6]),
            u8: idn.at_least([2026, 10, 1, 8]),
            u9: idn.at_least([2026, 10, 1, 9]),
        }
    }
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct MeterFlags {
    pub hold: bool,
    pub rel: bool,
    pub lock: bool,
    /// 0 none, 1 >= 30 V, 2 dangerous voltage
    pub hazard: i64,
}

impl MeterFlags {
    pub fn from_letters(s: &str) -> Self {
        MeterFlags {
            hold: s.contains('H'),
            rel: s.contains('R'),
            lock: s.contains('L'),
            hazard: if s.contains('D') {
                2
            } else if s.contains('W') {
                1
            } else {
                0
            },
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct MeterStats {
    pub min: String,
    pub avg: String,
    pub max: String,
    pub unit: String,
    pub count: i64,
}

/// One multimeter reading as the meter shows it (MEAS:ALL? or a stream line).
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct MeterReading {
    pub value: String,
    pub unit: String,
    pub mode: String,
    pub flags: MeterFlags,
    pub stats: Option<MeterStats>,
    /// The meter is on its multimeter screen.
    pub dmm: bool,
}

impl MeterReading {
    pub fn new(value: &str, unit: &str, mode: &str) -> Self {
        MeterReading {
            value: value.into(),
            unit: unit.into(),
            mode: mode.into(),
            flags: MeterFlags::default(),
            stats: None,
            dmm: true,
        }
    }

    /// MEAS:ALL?  value;unit;mode;flags;min;avg;max;statunit;count;DMM|OTHER
    pub fn parse_meas_all(line: &str) -> Option<Self> {
        if is_error_reply(line) {
            return None;
        }
        let f: Vec<&str> = line.split(';').collect();
        if f.len() < 10 {
            return None;
        }
        let count: i64 = f[8].parse().unwrap_or(0);
        Some(MeterReading {
            value: f[0].into(),
            unit: f[1].into(),
            mode: f[2].into(),
            flags: MeterFlags::from_letters(f[3]),
            stats: (count > 0).then(|| MeterStats {
                min: f[4].into(),
                avg: f[5].into(),
                max: f[6].into(),
                unit: f[7].into(),
                count,
            }),
            dmm: f[9] == "DMM",
        })
    }

    /// Value in base units (V, A, Ω, F, °C), None for OPEN / OL / text.
    pub fn base_value(&self) -> Option<f64> {
        units::to_base(&self.value, &self.unit)
    }

    pub fn base_unit(&self) -> String {
        units::info(&self.unit).base
    }
}

pub const MODES: [&str; 13] =
    ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "CONT", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA"];

/// MEAS?  "<value>[ <unit>] <MODE>[ HOLD][ REL][ LOCK]" or "NONE"
pub fn parse_meas(line: &str) -> Option<MeterReading> {
    if is_error_reply(line) {
        return None;
    }
    if line == "NONE" {
        return Some(MeterReading::new("", "", ""));
    }
    let mut p: Vec<&str> = line.split(' ').filter(|s| !s.is_empty()).collect();
    if p.is_empty() {
        return None;
    }
    let value = p.remove(0);
    let unit = if !p.is_empty() && !MODES.contains(&p[0]) { p.remove(0) } else { "" };
    let mode = if p.is_empty() { "" } else { p.remove(0) };
    let mut r = MeterReading::new(value, unit, mode);
    r.flags = MeterFlags { hold: p.contains(&"HOLD"), rel: p.contains(&"REL"), lock: p.contains(&"LOCK"), hazard: 0 };
    Some(r)
}

/// MEAS:STAT?  "<min> <avg> <max> <unit> <count>" or "NONE"
pub fn parse_stats(line: &str) -> Option<MeterStats> {
    if line == "NONE" || is_error_reply(line) {
        return None;
    }
    let p: Vec<&str> = line.split(' ').filter(|s| !s.is_empty()).collect();
    if p.len() < 5 {
        return None;
    }
    Some(MeterStats {
        min: p[0].into(),
        avg: p[1].into(),
        max: p[2].into(),
        unit: p[3].into(),
        count: p[4].parse().unwrap_or(0),
    })
}

/// "K=V K=V ..." replies (GEN?, SYS?, LOG?, ARB?, MEAS:TOL?)
pub fn key_values(line: &str) -> Option<HashMap<String, String>> {
    if is_error_reply(line) {
        return None;
    }
    let mut out = HashMap::new();
    for part in line.split([' ', '\t']).filter(|s| !s.is_empty()) {
        if let Some(eq) = part.find('=') {
            if eq > 0 {
                out.insert(part[..eq].to_string(), part[eq + 1..].to_string());
            }
        }
    }
    Some(out)
}

fn num<T: std::str::FromStr + Default>(kv: &HashMap<String, String>, key: &str) -> T {
    kv.get(key).and_then(|v| v.parse().ok()).unwrap_or_default()
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct GenState {
    pub wave: String,
    pub freq_hz: f64,
    pub duty_percent: i64,
    pub amp_volts: f64,
    pub output: bool,
    pub sweep: i64,
    pub fm: i64,
}

impl GenState {
    /// GEN?  WAVE=SINE FREQ=1000 DUTY=50 AMP=3.3 OUT=OFF SWEEP=0 FM=0
    pub fn parse(line: &str) -> Option<Self> {
        let kv = key_values(line)?;
        let wave = kv.get("WAVE")?.clone();
        Some(GenState {
            wave,
            freq_hz: num(&kv, "FREQ"),
            duty_percent: num(&kv, "DUTY"),
            amp_volts: num(&kv, "AMP"),
            output: kv.get("OUT").map(String::as_str) == Some("ON"),
            sweep: num(&kv, "SWEEP"),
            fm: num(&kv, "FM"),
        })
    }
}

#[derive(Debug, Clone, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SystemInfo {
    pub load_pct: f64,
    pub peak_pct: f64,
    pub render_ms: f64,
    pub frame_ms: f64,
    pub battery_mv: i64,
    pub battery_pct: i64,
    pub charging: bool,
}

impl SystemInfo {
    /// SYS?  LOAD=37 PEAK=52 RENDER=12.3 FRAME=45.0 BATT=3950 PCT=80 CHG=0
    pub fn parse(line: &str) -> Option<Self> {
        let kv = key_values(line)?;
        kv.get("LOAD")?;
        Some(SystemInfo {
            load_pct: num(&kv, "LOAD"),
            peak_pct: num(&kv, "PEAK"),
            render_ms: num(&kv, "RENDER"),
            frame_ms: num(&kv, "FRAME"),
            battery_mv: num(&kv, "BATT"),
            battery_pct: num(&kv, "PCT"),
            charging: kv.get("CHG").map(String::as_str) == Some("1"),
        })
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct LogState {
    pub active: bool,
    pub interval_s: i64,
    pub samples: i64,
    pub files: i64,
}

impl LogState {
    /// LOG?  REC=1 INT=1 N=123 FILES=0
    pub fn parse(line: &str) -> Option<Self> {
        let kv = key_values(line)?;
        let rec = kv.get("REC")?;
        Some(LogState {
            active: rec == "1",
            interval_s: num(&kv, "INT"),
            samples: num(&kv, "N"),
            files: num(&kv, "FILES"),
        })
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ArbState {
    pub samples: i64,
    pub source: String,
}

impl ArbState {
    /// ARB?  N=1024 SRC=USB|FILE|NONE
    pub fn parse(line: &str) -> Option<Self> {
        let kv = key_values(line)?;
        kv.get("N")?;
        Some(ArbState { samples: num(&kv, "N"), source: kv.get("SRC").cloned().unwrap_or_else(|| "NONE".into()) })
    }
}

/// MEAS:TOL?  TOL=5% DEV=+0.66% SORT=PASS
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SortState {
    pub tolerance: String,
    pub deviation: Option<String>,
    pub verdict: String,
}

impl SortState {
    pub fn parse(line: &str) -> Option<Self> {
        let kv = key_values(line)?;
        let tolerance = kv.get("TOL")?.clone();
        let dev = kv.get("DEV").cloned().unwrap_or_else(|| "-".into());
        Some(SortState {
            tolerance,
            deviation: (dev != "-").then_some(dev),
            verdict: kv.get("SORT").cloned().unwrap_or_else(|| "NONE".into()),
        })
    }
}

/// One oscilloscope frame from WAVE? (millivolts per channel).
#[derive(Debug, Clone, PartialEq)]
pub struct WaveCapture {
    pub sample_ns: f64,
    pub vdiv_mv: [f64; 2],
    pub ch1: Vec<f64>,
    pub ch2: Vec<f64>,
}

impl WaveCapture {
    /// WAVE? CSV: "# sample_ns=20 ch1_mV_div=500 ..." then index,time_us,ch1_mV,ch2_mV
    pub fn parse_csv(text: &str) -> Option<Self> {
        static RE: OnceLock<Regex> = OnceLock::new();
        let re = RE.get_or_init(|| Regex::new(r"(\w+)=(-?\d+)").unwrap());
        let mut meta: HashMap<&str, f64> = HashMap::new();
        for c in re.captures_iter(text) {
            if let Ok(v) = c[2].parse() {
                meta.insert(c.get(1).unwrap().as_str(), v);
            }
        }
        let mut rows = text.lines().map(|l| l.trim_end_matches('\r')).filter(|l| !l.is_empty() && !l.starts_with('#'));
        let head = rows.next()?;
        if !head.starts_with("index,") {
            return None;
        }
        let (mut a, mut b) = (Vec::new(), Vec::new());
        for row in rows {
            let f: Vec<&str> = row.split(',').collect();
            if f.len() < 4 {
                continue;
            }
            a.push(f[2].trim().parse().unwrap_or(0.0));
            b.push(f[3].trim().parse().unwrap_or(0.0));
        }
        let sample_ns = meta.get("sample_ns").copied().filter(|v| *v > 0.0).unwrap_or(1.0);
        Some(WaveCapture {
            sample_ns,
            vdiv_mv: [
                meta.get("ch1_mV_div").copied().unwrap_or(0.0),
                meta.get("ch2_mV_div").copied().unwrap_or(0.0),
            ],
            ch1: a,
            ch2: b,
        })
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Serialize, Deserialize)]
pub struct BodePoint {
    pub hz: f64,
    pub db: f64,
    pub deg: f64,
}

impl BodePoint {
    /// BODE? CSV: freq_hz,gain_db,phase_deg
    pub fn parse_csv(text: &str) -> Option<Vec<BodePoint>> {
        let mut rows = text.lines().map(|l| l.trim_end_matches('\r')).filter(|l| !l.is_empty() && !l.starts_with('#'));
        let head = rows.next()?;
        if !head.starts_with("freq_hz,") {
            return None;
        }
        Some(
            rows.filter_map(|row| {
                let f: Vec<f64> = row.split(',').map(|s| s.trim().parse().unwrap_or(0.0)).collect();
                (f.len() >= 3).then(|| BodePoint { hz: f[0], db: f[1], deg: f[2] })
            })
            .collect(),
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::protocol::commands as cmd;

    /// tests/fixtures/remote_replies.txt: the same golden lines the firmware is checked against.
    fn fixture() -> HashMap<String, String> {
        let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../../../tests/fixtures/remote_replies.txt");
        let text = std::fs::read_to_string(path).expect("fixture");
        text.lines()
            .filter(|l| !l.starts_with('#'))
            .filter_map(|l| l.split_once('\t'))
            .map(|(a, b)| (a.to_string(), b.to_string()))
            .collect()
    }

    #[test]
    fn golden_replies() {
        let f = fixture();
        let idn = Idn::parse(&f["*IDN?"]).unwrap();
        assert_eq!(idn.hw, "HW4.0");
        assert_eq!(idn.build, [2026, 10, 1, 1]);
        let all = MeterReading::parse_meas_all(&f["MEAS:ALL?"]).unwrap();
        assert_eq!(all.value, "12.345");
        assert_eq!(all.mode, "ACV");
        assert!(all.flags.rel && all.flags.lock);
        assert_eq!(all.flags.hazard, 2);
        assert_eq!(all.stats.as_ref().unwrap().count, 42);
        assert!(all.dmm);
        assert!((all.base_value().unwrap() - 12.345).abs() < 1e-9);
        let m = parse_meas(&f["MEAS?"]).unwrap();
        assert_eq!(m.unit, "V");
        assert!(m.flags.rel && m.flags.lock && !m.flags.hold);
        assert_eq!(parse_stats(&f["MEAS:STAT?"]).unwrap().avg, "1.500");
        let gen = GenState::parse(&f["GEN?"]).unwrap();
        assert_eq!(gen.wave, "SINE");
        assert_eq!(gen.amp_volts, 3.3);
        assert!(!gen.output);
        let sys = SystemInfo::parse(&f["SYS?"]).unwrap();
        assert_eq!(sys.battery_pct, 80);
        assert_eq!(sys.render_ms, 12.3);
        assert_eq!(LogState::parse(&f["LOG?"]).unwrap().interval_s, 1);
        assert_eq!(ArbState::parse(&f["ARB?"]).unwrap().source, "NONE");
        let sort = SortState::parse(&f["MEAS:TOL?"]).unwrap();
        assert_eq!(sort.deviation, None);
        assert_eq!(sort.verdict, "NONE");
        assert!(is_error_reply(&f["BOGUS"]));
    }

    #[test]
    fn capabilities() {
        assert!(!Capabilities::new(Idn::parse("OpenScope,F2C23T,HW4.0,v2026.10.1-u7").as_ref()).u8);
        let c = Capabilities::new(Idn::parse("OpenScope,F2C23T,HW4.0,v2026.10.1-u10").as_ref());
        assert!(c.u8 && c.u9 && c.bootloader);
        assert!(!Capabilities::new(Idn::parse("OpenScope,F2C23T,LT,v2026.10.1-u10").as_ref()).bootloader);
        assert!(Idn::parse("Arduino").is_none());
    }

    #[test]
    fn wave_and_bode() {
        let csv = "# sample_ns=20 ch1_mV_div=500 ch2_mV_div=200\nindex,time_us,ch1_mV,ch2_mV\n0,0,100,-5\n1,0.02,120,-4\n";
        let w = WaveCapture::parse_csv(csv).unwrap();
        assert_eq!(w.sample_ns, 20.0);
        assert_eq!(w.vdiv_mv, [500.0, 200.0]);
        assert_eq!(w.ch1, vec![100.0, 120.0]);
        assert_eq!(w.ch2, vec![-5.0, -4.0]);
        let b = BodePoint::parse_csv("freq_hz,gain_db,phase_deg\n100,-0.04,-1.1\n5000,-3.01,-45.0\n").unwrap();
        assert_eq!(b.len(), 2);
        assert_eq!(b[1].db, -3.01);
    }

    #[test]
    fn commands() {
        assert!(cmd::check("A\nB").is_err());
        assert!(cmd::check(&"A".repeat(96)).is_err());
        assert_eq!(cmd::check("SYS?").unwrap(), "SYS?");
        assert_eq!(cmd::gen_amp(1.25), "GEN:AMP 1.2");
        let up = cmd::arb_upload(&(0..100u8).collect::<Vec<_>>()).unwrap();
        assert_eq!(up.first().unwrap(), "ARB:LOAD 100");
        assert_eq!(up.last().unwrap(), "ARB:END");
        assert_eq!(up.len(), 5);
        assert!(up[1].starts_with("ARB:DATA 000102"));
        assert!(up.iter().all(|l| l.len() <= cmd::MAX_LINE));
        assert!(cmd::arb_upload(&[1]).is_err());
    }
}
