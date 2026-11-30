// A simulated meter behind a byte transport, for the demo mode, screenshots
// of the UI and tests. It speaks the same byte protocol as the firmware, so
// the real Link, framing and parsers are exercised end to end.
use super::{DataSender, Transport};
use crate::error::Result;
use crate::protocol::commands::WAVES;
use crate::protocol::image::encode_rle565;
use regex::Regex;
use std::collections::HashMap;
use std::f64::consts::PI;
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, Instant};

pub const SIGNALS: [&str; 6] = ["WAVE", "VI", "POWER", "UART", "I2C", "SPI"];
const MODES: [&str; 12] = ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA"];
const SCREENS: [&str; 5] = ["DMM", "SCOPE", "GEN", "MENU", "SETTINGS"];
const KEYS: [&str; 13] = ["OK", "UP", "DOWN", "LEFT", "RIGHT", "F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1", "CH2"];

#[derive(Debug, Clone, Copy)]
struct Value {
    v: f64,
    unit: &'static str,
    decimals: usize,
}

#[derive(Debug, Clone)]
struct Gen {
    wave: String,
    freq: f64,
    duty: i64,
    amp: f64,
    out: bool,
}

#[derive(Debug, Clone, Copy)]
struct Log {
    active: bool,
    interval: i64,
    started: f64,
    files: i64,
}

#[derive(Debug, Clone, Copy)]
struct Stats {
    n: i64,
    sum: f64,
    min: f64,
    max: f64,
}

impl Stats {
    fn empty() -> Self {
        Stats { n: 0, sum: 0.0, min: f64::INFINITY, max: f64::NEG_INFINITY }
    }
}

pub enum DemoReply {
    Text(String),
    Block(Vec<u8>),
}

/// Seconds since the demo meter was created.
pub type Clock = Box<dyn Fn() -> f64 + Send + Sync>;

pub struct DemoFirmware {
    now: Clock,
    pub screen: String,
    pub mode: String,
    flags: HashMap<&'static str, bool>,
    held: Option<Value>,
    reference: f64,
    gen: Gen,
    pub stream_on: bool,
    scope_run: bool,
    log: Log,
    pub signal: String,
    arb_samples: Option<Vec<u8>>,
    arb_source: String,
    arb_pending: Option<Vec<u8>>,
    arb_expected: usize,
    arb_saved: i64,
    tol: String,
    stats: Stats,
}

fn fixed(v: f64, d: usize) -> String {
    format!("{v:.d$}")
}

fn text(s: impl Into<String>) -> DemoReply {
    DemoReply::Text(s.into())
}

impl Default for DemoFirmware {
    fn default() -> Self {
        let t0 = Instant::now();
        Self::with_clock(Box::new(move || t0.elapsed().as_secs_f64()))
    }
}

impl DemoFirmware {
    pub fn with_clock(now: Clock) -> Self {
        DemoFirmware {
            now,
            screen: "DMM".into(),
            mode: "DCV".into(),
            flags: [("HOLD", false), ("REL", false), ("LOCK", false)].into_iter().collect(),
            held: None,
            reference: 0.0,
            gen: Gen { wave: "SINE".into(), freq: 1000.0, duty: 50, amp: 3.3, out: true },
            stream_on: false,
            scope_run: true,
            log: Log { active: false, interval: 1, started: 0.0, files: 0 },
            signal: "WAVE".into(),
            arb_samples: None,
            arb_source: "NONE".into(),
            arb_pending: None,
            arb_expected: 0,
            arb_saved: 0,
            tol: "OFF".into(),
            stats: Stats::empty(),
        }
    }

    fn seconds(&self) -> f64 {
        (self.now)()
    }

    fn flag(&self, name: &str) -> bool {
        self.flags.get(name).copied().unwrap_or(false)
    }

    fn reading(&self) -> Value {
        let s = self.seconds();
        let v = |v, unit, decimals| Value { v, unit, decimals };
        match self.mode.as_str() {
            "AUTO" => v(12.0 + 0.02 * s.sin(), "V", 3),
            "ACV" => v(229.4 + 1.8 * (s / 5.0).sin(), "V", 1),
            "RES" => v(4.702 + 0.004 * s.sin(), "KOHM", 3),
            "DIODE" => v(0.612, "V", 3),
            "CAP" => v(47.3, "UF", 1),
            "TEMP" => v(24.6 + (s / 20.0).sin(), "DEG", 1),
            "DCMA" => v(18.42 + s.sin(), "MA", 2),
            "ACMA" => v(3.1, "MA", 2),
            "DC10A" => v(1.284, "A", 3),
            "AC10A" => v(0.512, "A", 3),
            _ => v(12.0 + 0.35 * (s / 3.0).sin() + 0.04 * (s * 2.7).sin(), "V", 3),
        }
    }

    /// "2.5k", "1M", "3.3V", "25%" -> number (like remote_parse_number).
    fn parse_si(arg: &str, unit: &str) -> Option<f64> {
        static RE: OnceLock<Regex> = OnceLock::new();
        let re = RE.get_or_init(|| Regex::new(r"^(\d+(?:[.,]\d+)?)([kKMm]?)([A-Za-z%]*)$").unwrap());
        let c = re.captures(arg.trim())?;
        let suffix = &c[3];
        if !suffix.is_empty() && suffix.to_uppercase() != unit {
            return None;
        }
        let mult = match &c[2] {
            "k" | "K" => 1e3,
            "M" => 1e6,
            "m" => 1e-3,
            _ => 1.0,
        };
        Some(c[1].replace(',', ".").parse::<f64>().ok()? * mult)
    }

    fn reset_stats(&mut self) {
        self.stats = Stats::empty();
    }

    /// One command line -> reply line (with "\n") or block.
    pub fn execute(&mut self, line: &str) -> DemoReply {
        let line = line.trim_matches(' ');
        let (first, arg) = match line.split_once(' ') {
            Some((a, b)) => (a, b.trim_matches(' ')),
            None => (line, ""),
        };
        if first.is_empty() {
            return text("");
        }
        let c = first.to_uppercase();
        let up = arg.to_uppercase();
        let on = up == "ON" || arg == "1";
        let valid_on_off = ["ON", "OFF", "1", "0"].contains(&up.as_str());
        match c.as_str() {
            "*IDN?" => text("OpenScope,F2C23T,HW4.0,v2026.10.1-u10 (demo)\n"),
            "DEMO:SIGNAL" => {
                if !SIGNALS.contains(&up.as_str()) {
                    return text("ERR unknown signal\n");
                }
                self.signal = up;
                text("OK\n")
            }
            "ARB:LOAD" => match arg.parse::<usize>() {
                Ok(v) if (2..=2048).contains(&v) => {
                    self.arb_pending = Some(Vec::new());
                    self.arb_expected = v;
                    text("OK\n")
                }
                _ => text("ERR out of range\n"),
            },
            "ARB:DATA" => {
                let Some(pending) = self.arb_pending.as_mut() else { return text("ERR not available now\n") };
                let ok = !arg.is_empty()
                    && arg.len() % 2 == 0
                    && arg.len() <= 80
                    && arg.bytes().all(|b| b.is_ascii_hexdigit());
                if !ok {
                    return text("ERR bad number\n");
                }
                if pending.len() + arg.len() / 2 > self.arb_expected {
                    return text("ERR out of range\n");
                }
                for i in (0..arg.len()).step_by(2) {
                    pending.push(u8::from_str_radix(&arg[i..i + 2], 16).unwrap_or(0));
                }
                text("OK\n")
            }
            "ARB:END" => {
                let Some(pending) = self.arb_pending.take() else { return text("ERR not available now\n") };
                if pending.len() != self.arb_expected {
                    return text("ERR out of range\n");
                }
                self.arb_samples = Some(pending);
                self.arb_source = "USB".into();
                self.gen.wave = "ARB".into();
                text("OK\n")
            }
            "ARB:SAVE" => {
                if self.arb_samples.is_none() {
                    return text("ERR not available now\n");
                }
                self.arb_saved += 1;
                text(format!("OK ARB_{:02}.CSV\n", self.arb_saved))
            }
            "ARB?" => text(format!(
                "N={} SRC={}\n",
                self.arb_samples.as_ref().map_or(0, Vec::len),
                self.arb_source
            )),
            "MEAS:STREAM" => {
                if !valid_on_off {
                    return text("ERR expected ON or OFF\n");
                }
                self.stream_on = on;
                text("OK\n")
            }
            "MEAS:STREAM?" => text(if self.stream_on { "1\n" } else { "0\n" }),
            "SCREENSHOT:RLE?" => DemoReply::Block(self.demo_screen()),
            "WAVE?" => {
                if self.screen != "SCOPE" {
                    return text("ERR no captured frame (open the scope screen)\n");
                }
                DemoReply::Block(self.wave_csv().into_bytes())
            }
            "BODE?" => DemoReply::Block(demo_bode().into_bytes()),
            "SCOPE:RUN" | "SCOPE:STOP" => {
                if self.screen != "SCOPE" {
                    return text("ERR not available now\n");
                }
                self.scope_run = c == "SCOPE:RUN";
                text("OK\n")
            }
            "SCOPE:RUN?" => text(if self.screen == "SCOPE" && self.scope_run { "1\n" } else { "0\n" }),
            "GEN:WAVE" => {
                if !WAVES.contains(&up.as_str()) {
                    return text("ERR unknown wave\n");
                }
                self.gen.wave = up;
                text("OK\n")
            }
            "GEN:FREQ" => match Self::parse_si(arg, "HZ") {
                None => text("ERR bad number\n"),
                Some(v) if !(1.0..=2e6).contains(&v) => text("ERR out of range\n"),
                Some(v) => {
                    self.gen.freq = v.round();
                    text("OK\n")
                }
            },
            "GEN:DUTY" => match Self::parse_si(arg, "%") {
                None => text("ERR bad number\n"),
                Some(v) if !(1.0..=100.0).contains(&v) => text("ERR out of range\n"),
                Some(v) => {
                    self.gen.duty = v.round() as i64;
                    text("OK\n")
                }
            },
            "GEN:AMP" => match Self::parse_si(arg, "V") {
                None => text("ERR bad number\n"),
                Some(v) if !(0.1..=3.3).contains(&v) => text("ERR out of range\n"),
                Some(v) => {
                    self.gen.amp = (v * 10.0).round() / 10.0;
                    text("OK\n")
                }
            },
            "GEN:OUT" => {
                if !valid_on_off {
                    return text("ERR expected ON or OFF\n");
                }
                self.gen.out = on;
                text("OK\n")
            }
            "KEY" => text(self.key(&up)),
            "LOG?" => {
                let n = if self.log.active {
                    ((self.seconds() - self.log.started) / self.log.interval as f64) as i64 + 1
                } else {
                    0
                };
                text(format!(
                    "REC={} INT={} N={} FILES={}\n",
                    i32::from(self.log.active),
                    self.log.interval,
                    n,
                    self.log.files
                ))
            }
            "LOG:START" => {
                let v = if arg.is_empty() { Some(1.0) } else { Self::parse_si(arg, "S") };
                match v {
                    None => text("ERR bad number\n"),
                    Some(v) if !(1.0..=3600.0).contains(&v) => text("ERR out of range\n"),
                    Some(_) if self.screen != "DMM" => text("ERR not available now\n"),
                    Some(v) => {
                        let files = self.log.files;
                        self.log = Log { active: true, interval: v.round() as i64, started: self.seconds(), files };
                        text("OK\n")
                    }
                }
            }
            "LOG:STOP" => {
                if self.log.active {
                    self.log.files += 1;
                }
                self.log.active = false;
                text("OK\n")
            }
            "SCREEN?" => text(format!("{}\n", self.screen)),
            "SCREEN" => {
                if !SCREENS.contains(&up.as_str()) {
                    return text("ERR unknown screen\n");
                }
                self.screen = up;
                text("OK\n")
            }
            "MEAS:MODE" => {
                if !MODES.contains(&up.as_str()) {
                    return text("ERR unknown mode\n");
                }
                self.mode = up;
                self.screen = "DMM".into();
                self.flags = [("HOLD", false), ("REL", false), ("LOCK", false)].into_iter().collect();
                self.reset_stats();
                text("OK\n")
            }
            "MEAS:MODE?" => text(format!("{}\n", self.mode)),
            "MEAS:HOLD" | "MEAS:REL" | "MEAS:LOCK" => {
                if self.screen != "DMM" {
                    return text("ERR not available now\n");
                }
                let name: &'static str = match &c[5..] {
                    "HOLD" => "HOLD",
                    "REL" => "REL",
                    _ => "LOCK",
                };
                if name == "HOLD" && on {
                    self.held = Some(self.reading());
                }
                if name == "REL" && on {
                    self.reference = self.reading().v;
                }
                self.flags.insert(name, on);
                text("OK\n")
            }
            "MEAS:STAT:RESET" => {
                self.reset_stats();
                text("OK\n")
            }
            "MEAS:ALL?" => text(format!("{}\n", self.meas_all())),
            "MEAS:TOL" => {
                self.tol = if up == "OFF" { "OFF".into() } else { format!("{}%", arg.replace('%', "")) };
                text("OK\n")
            }
            "MEAS:TOL?" => {
                if !self.flag("REL") || self.tol == "OFF" {
                    return text(format!("TOL={} DEV=- SORT=NONE\n", self.tol));
                }
                let dev = if self.reference == 0.0 {
                    0.0
                } else {
                    (self.reading().v - self.reference) / self.reference * 100.0
                };
                let limit: f64 = self.tol.trim_end_matches('%').parse().unwrap_or(0.0);
                let verdict = if dev.abs() <= limit {
                    "PASS"
                } else if dev < 0.0 {
                    "LOW"
                } else {
                    "HIGH"
                };
                text(format!("TOL={} DEV={:+.2}% SORT={}\n", self.tol, dev, verdict))
            }
            "MEAS:ESERIES?" => text(if self.mode == "RES" { "E24=4.7k E96=4.75k\n" } else { "NONE\n" }),
            "MEAS:BREAKS?" => text(if self.mode == "DIODE" { "0\n" } else { "NONE\n" }),
            "GEN?" => text(format!(
                "WAVE={} FREQ={} DUTY={} AMP={} OUT={} SWEEP=0 FM=0\n",
                self.gen.wave,
                self.gen.freq as i64,
                self.gen.duty,
                fixed(self.gen.amp, 1),
                if self.gen.out { "ON" } else { "OFF" }
            )),
            "SYS?" => text("LOAD=41 PEAK=58 RENDER=11.8 FRAME=0.0 BATT=3920 PCT=76 CHG=0\n"),
            "SCREENSHOT?" => DemoReply::Block(demo_bmp()),
            "BOOTLOADER" => text(if up == "CONFIRM" {
                "OK entering bootloader\n"
            } else {
                "ERR this erases the app start; send: BOOTLOADER CONFIRM\n"
            }),
            _ => text("ERR unknown command, try HELP\n"),
        }
    }

    fn key(&mut self, spec: &str) -> String {
        let p: Vec<&str> = spec.split(' ').filter(|s| !s.is_empty()).collect();
        let name = p.first().copied().unwrap_or("");
        let long = p.get(1) == Some(&"LONG");
        if let (true, Some(n)) = (long, ["F1", "F2", "F3", "F4"].iter().position(|k| *k == name)) {
            self.screen = ["DMM", "SCOPE", "GEN", "SETTINGS"][n].into();
        } else if name == "MENU" {
            self.screen = if self.screen == "MENU" { "DMM" } else { "MENU" }.into();
        } else if name == "OK" && self.screen == "DMM" {
            let hold = !self.flag("HOLD");
            self.flags.insert("HOLD", hold);
            if hold {
                self.held = Some(self.reading());
            }
        } else if !KEYS.contains(&name) {
            return "ERR unknown key\n".into();
        }
        "OK\n".into()
    }

    pub fn meas_all(&mut self) -> String {
        if self.screen != "DMM" {
            return format!(";;{};;;;;;0;OTHER", self.mode);
        }
        if self.mode == "LIVE" {
            return "L1UE;;LIVE;;;;;;0;DMM".into();
        }
        let r = if self.flag("HOLD") { self.held } else { None }.unwrap_or_else(|| self.reading());
        let shown = if self.flag("REL") { r.v - self.reference } else { r.v };
        if !self.flag("HOLD") {
            let s = &mut self.stats;
            s.n += 1;
            s.sum += r.v;
            s.min = s.min.min(r.v);
            s.max = s.max.max(r.v);
        }
        let live = self.reading();
        let hazard = if live.unit == "V" && ((self.mode == "ACV" && live.v >= 30.0) || live.v >= 60.0) {
            "D"
        } else if live.unit == "V" && live.v >= 30.0 {
            "W"
        } else {
            ""
        };
        let f = format!(
            "{}{}{}{}",
            if self.flag("HOLD") { "H" } else { "" },
            if self.flag("REL") { "R" } else { "" },
            if self.flag("LOCK") { "L" } else { "" },
            hazard
        );
        let s = self.stats;
        let st = if s.n > 0 {
            format!(
                "{};{};{};{};{}",
                fixed(s.min, r.decimals),
                fixed(s.sum / s.n as f64, r.decimals),
                fixed(s.max, r.decimals),
                r.unit,
                s.n
            )
        } else {
            ";;;;0".into()
        };
        format!("{};{};{};{};{};DMM", fixed(shown, r.decimals), r.unit, self.mode, f, st)
    }

    fn gen_sample(&self, ph: f64, amp: f64) -> f64 {
        let frac = (ph / (2.0 * PI)) % 1.0;
        let f = if frac < 0.0 { frac + 1.0 } else { frac };
        match self.gen.wave.as_str() {
            "SQUARE" => {
                if f < self.gen.duty as f64 / 100.0 {
                    amp
                } else {
                    -amp
                }
            }
            "TRI" => 2.0 * amp / PI * ph.sin().asin(),
            "SAW" => amp * (2.0 * f - 1.0),
            "DC" => amp,
            "ARB" => match &self.arb_samples {
                Some(a) if !a.is_empty() => {
                    let i = ((f * a.len() as f64) as usize).min(a.len() - 1);
                    (a[i] as f64 - 127.5) / 127.5 * amp
                }
                _ => 0.0,
            },
            _ => amp * ph.sin(),
        }
    }

    /// The generator output looped back into CH1, a 1 kHz square on CH2; other
    /// DEMO:SIGNAL settings show a diode under the curve tracer, a load drawing
    /// current, or serial buses for the decoders.
    fn wave_csv(&self) -> String {
        let n = 2048;
        let digital: Option<f64> = match self.signal.as_str() {
            "UART" => Some(1000.0),
            "I2C" => Some(500.0),
            "SPI" => Some(250.0),
            _ => None,
        };
        let f = self.gen.freq;
        let sample_ns = digital.unwrap_or_else(|| (1e9 / (f * 200.0)).round().max(20.0));
        let amp = self.gen.amp * 1000.0 / 2.0;
        let phase0 = self.seconds() * 0.7;
        let noise = |i: usize| 6.0 * (i as f64 * 12.9898).sin();
        let mut ch1 = vec![0.0; n];
        let mut ch2 = vec![0.0; n];
        for i in 0..n {
            let t = i as f64 * sample_ns / 1e9;
            let ph = 2.0 * PI * f * t + phase0;
            ch1[i] = if self.gen.out { self.gen_sample(ph, amp) } else { 0.0 } + noise(i);
            ch2[i] = if (2.0 * PI * 1000.0 * t).sin() >= 0.0 { 1650.0 } else { -1650.0 };
            if self.signal == "VI" {
                let v = ch1[i] / 1000.0;
                ch2[i] = if v > 0.55 { (v - 0.55) * 1000.0 * 0.9 } else { v * 2.0 };
            } else if self.signal == "POWER" {
                ch2[i] = amp * 0.6 * (ph - PI / 6.0).sin() + noise(i + 7);
            }
        }
        let shift = (self.seconds() / 0.7) as usize % 300;
        match self.signal.as_str() {
            "UART" => ch1 = synth_uart(b"OpenScope\r\n", 115200.0, sample_ns, n, 3 + shift % 5),
            "I2C" => (ch1, ch2) = synth_i2c(0x48, &[0x01, 0x60 + (shift % 16) as u8], 20, n),
            "SPI" => (ch1, ch2) = synth_spi(&[0x9F, 0xEF, 0x40, 0x18, (shift & 0xFF) as u8], 16, n),
            _ => {}
        }
        let mut out = String::with_capacity(n * 24);
        out.push_str("# OpenScope F2C23T waveform v2026.10.1-u10 (demo)\r\n");
        out.push_str(&format!(
            "# sample_ns={} ch1_mV_div={} ch2_mV_div=1000 window_start=0\r\n",
            sample_ns as i64,
            if digital.is_some() { 1000 } else { 500 }
        ));
        out.push_str("index,time_us,ch1_mV,ch2_mV\r\n");
        for i in 0..n {
            out.push_str(&format!(
                "{},{:.3},{},{}\r\n",
                i,
                i as f64 * sample_ns / 1000.0,
                ch1[i].round() as i64,
                ch2[i].round() as i64
            ));
        }
        out
    }

    /// A plausible device screen (header, big reading, chips) as R565.
    fn demo_screen(&self) -> Vec<u8> {
        let (w, h) = (320usize, 240usize);
        let mut px = vec![0u16; w * h];
        let rgb = |r: u16, g: u16, b: u16| ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
        let mut rect = |x: usize, y: usize, rw: usize, rh: usize, c: u16| {
            for yy in y..(y + rh).min(h) {
                for xx in x..(x + rw).min(w) {
                    px[yy * w + xx] = c;
                }
            }
        };
        rect(0, 0, w, h, rgb(9, 11, 15));
        rect(0, 0, w, 22, rgb(4, 6, 9));
        let accent = match self.screen.as_str() {
            "DMM" => rgb(255, 176, 0),
            "SCOPE" => rgb(47, 211, 230),
            "GEN" => rgb(179, 136, 255),
            _ => rgb(255, 122, 69),
        };
        rect(0, 0, 40, 21, accent);
        rect(6, 30, 308, 150, rgb(17, 21, 27));
        rect(6, 30, 2, 150, accent);
        let label = if self.screen == "DMM" { fixed(self.reading().v, 3) } else { self.screen.clone() };
        let fg = rgb(232, 236, 241);
        let mut x = 40;
        for ch in label.chars().take(8) {
            if ch == '.' {
                rect(x, 140, 6, 6, fg);
                x += 14;
                continue;
            }
            rect(x, 70, 26, 4, fg);
            rect(x, 106, 26, 4, fg);
            rect(x, 142, 26, 4, fg);
            rect(x, 70, 4, 76, fg);
            rect(x + 22, 70, 4, 76, fg);
            x += 34;
        }
        for i in 0..4 {
            rect(6 + i * 78, 200, 72, 34, if i == 0 { accent } else { rgb(26, 32, 40) });
        }
        encode_rle565(w, h, &px)
    }
}

// ---- bus synthesis for the decoder demo (3.3 V logic, idle high) ----

pub fn synth_uart(bytes: &[u8], baud: f64, sample_ns: f64, n: usize, idle_bits: usize) -> Vec<f64> {
    let mut bits = vec![1u8; idle_bits];
    for &b in bytes {
        bits.push(0);
        bits.extend((0..8).map(|k| (b >> k) & 1));
        bits.push(1);
    }
    let per_bit = 1e9 / baud / sample_ns;
    (0..n)
        .map(|i| {
            let bit = (i as f64 / per_bit) as usize;
            if bit < bits.len() {
                bits[bit] as f64 * 3300.0
            } else {
                3300.0
            }
        })
        .collect()
}

pub fn synth_i2c(addr: u8, bytes: &[u8], bit_samples: usize, n: usize) -> (Vec<f64>, Vec<f64>) {
    let mut scl = Vec::new();
    let mut sda = Vec::new();
    let mut push = |c: f64, d: f64, k: usize| {
        for _ in 0..k {
            scl.push(c);
            sda.push(d);
        }
    };
    let h = bit_samples / 2;
    push(3300.0, 3300.0, bit_samples);
    push(3300.0, 0.0, h); // start: SDA falls while SCL is high
    let byte = |b: u8, push: &mut dyn FnMut(f64, f64, usize)| {
        for k in (0..8).rev() {
            let d = if (b >> k) & 1 == 1 { 3300.0 } else { 0.0 };
            push(0.0, d, h);
            push(3300.0, d, h);
        }
        push(0.0, 0.0, h); // ACK
        push(3300.0, 0.0, h);
    };
    byte(addr << 1, &mut push);
    for &b in bytes {
        byte(b, &mut push);
    }
    push(0.0, 0.0, h);
    push(3300.0, 0.0, h);
    push(3300.0, 3300.0, h); // stop
    drop(push);
    while scl.len() < n {
        scl.push(3300.0);
        sda.push(3300.0);
    }
    scl.truncate(n);
    sda.truncate(n);
    (scl, sda)
}

pub fn synth_spi(bytes: &[u8], bit_samples: usize, n: usize) -> (Vec<f64>, Vec<f64>) {
    let mut clk = Vec::new();
    let mut mosi = Vec::new();
    let h = bit_samples / 2;
    for &b in bytes {
        for k in (0..8).rev() {
            let d = if (b >> k) & 1 == 1 { 3300.0 } else { 0.0 };
            for _ in 0..h {
                clk.push(0.0);
                mosi.push(d);
            }
            for _ in 0..h {
                clk.push(3300.0);
                mosi.push(d);
            }
        }
        for _ in 0..bit_samples * 2 {
            clk.push(0.0);
            mosi.push(0.0);
        }
    }
    while clk.len() < n {
        clk.push(0.0);
        mosi.push(0.0);
    }
    clk.truncate(n);
    mosi.truncate(n);
    (clk, mosi)
}

/// A first-order low-pass with a 5 kHz corner, 100 Hz .. 100 kHz.
pub fn demo_bode() -> String {
    let mut rows = vec![
        "# OpenScope F2C23T Bode plot v2026.10.1-u10 (demo), points 40".to_string(),
        "freq_hz,gain_db,phase_deg".to_string(),
    ];
    for i in 0..40 {
        let f = (100.0 * 1000f64.powf(i as f64 / 39.0)).round();
        let r = f / 5000.0;
        rows.push(format!(
            "{},{},{}",
            f as i64,
            fixed(-10.0 * (1.0 + r * r).log10(), 2),
            fixed(-r.atan() * 180.0 / PI, 1)
        ));
    }
    rows.join("\r\n") + "\r\n"
}

/// 320x240 24-bit BMP with a dark gradient and a fake trace.
pub fn demo_bmp() -> Vec<u8> {
    let (w, h) = (320usize, 240usize);
    let row = w * 3;
    let mut d = vec![0u8; 54 + row * h];
    let len = d.len();
    let u32_at = |d: &mut Vec<u8>, o: usize, v: usize| d[o..o + 4].copy_from_slice(&(v as u32).to_le_bytes());
    d[0] = 0x42;
    d[1] = 0x4D;
    u32_at(&mut d, 2, len);
    u32_at(&mut d, 10, 54);
    u32_at(&mut d, 14, 40);
    u32_at(&mut d, 18, w);
    u32_at(&mut d, 22, h);
    d[26] = 1;
    d[28] = 24;
    for y in 0..h {
        for x in 0..w {
            let i = 54 + y * row + x * 3;
            let on = (((h as f64 / 2.0 + 50.0 * (x as f64 / 25.0).sin()).round() as i64) - y as i64).abs() < 2;
            d[i] = if on { 230 } else { (20 + (x >> 4)) as u8 };
            d[i + 1] = if on { 200 } else { (14 + (y >> 4)) as u8 };
            d[i + 2] = if on { 60 } else { 10 };
        }
    }
    d
}

pub type SharedDemo = Arc<Mutex<DemoFirmware>>;

/// Byte transport around DemoFirmware: replies after a few milliseconds,
/// stream lines every 330 ms while MEAS:STREAM is on.
pub struct DemoTransport {
    pub firmware: SharedDemo,
    state: Arc<Mutex<DemoIo>>,
}

#[derive(Default)]
struct DemoIo {
    rx: String,
    out: Option<tokio::sync::mpsc::UnboundedSender<Vec<u8>>>,
    timer: Option<tokio::task::JoinHandle<()>>,
}

impl DemoTransport {
    pub fn new(firmware: SharedDemo) -> Self {
        DemoTransport { firmware, state: Arc::new(Mutex::new(DemoIo::default())) }
    }
}

impl Transport for DemoTransport {
    fn start(&self, data: DataSender) -> Result<()> {
        self.firmware.lock().unwrap().stream_on = false; // like the firmware: a new session starts without the stream
        // replies go through a queue that delays each by 5 ms and keeps their order
        let (tx, mut rx) = tokio::sync::mpsc::unbounded_channel::<Vec<u8>>();
        let fw = self.firmware.clone();
        let stream_tx = tx.clone();
        let timer = tokio::spawn(async move {
            let mut tick = tokio::time::interval(Duration::from_millis(330));
            tick.tick().await;
            loop {
                tick.tick().await;
                let line = {
                    let mut f = fw.lock().unwrap();
                    (f.stream_on && f.screen == "DMM").then(|| format!("={}\n", f.meas_all()))
                };
                if let Some(line) = line {
                    if stream_tx.send(line.into_bytes()).is_err() {
                        return;
                    }
                }
            }
        });
        tokio::spawn(async move {
            while let Some(bytes) = rx.recv().await {
                tokio::time::sleep(Duration::from_millis(5)).await;
                if data.send(bytes).is_err() {
                    return;
                }
            }
            // all senders gone: `data` drops here and the link sees the close
        });
        let mut s = self.state.lock().unwrap();
        s.out = Some(tx);
        s.timer = Some(timer);
        Ok(())
    }

    fn write(&self, data: &[u8]) -> Result<()> {
        let mut s = self.state.lock().unwrap();
        if s.out.is_none() {
            return Ok(());
        }
        s.rx.push_str(&String::from_utf8_lossy(data));
        while let Some(nl) = s.rx.find(['\n', '\r']) {
            let line = s.rx[..nl].to_string();
            s.rx.drain(..=nl);
            if line.trim().is_empty() {
                continue;
            }
            let bytes = match self.firmware.lock().unwrap().execute(&line) {
                DemoReply::Text(t) => t.into_bytes(),
                DemoReply::Block(b) => {
                    let len = b.len().to_string();
                    let mut out = format!("#{}{}", len.len(), len).into_bytes();
                    out.extend_from_slice(&b);
                    out.push(b'\n');
                    out
                }
            };
            if !bytes.is_empty() {
                if let Some(out) = &s.out {
                    let _ = out.send(bytes);
                }
            }
        }
        Ok(())
    }

    fn close(&self) {
        let mut s = self.state.lock().unwrap();
        if let Some(t) = s.timer.take() {
            t.abort();
        }
        s.out = None;
        self.firmware.lock().unwrap().stream_on = false;
    }
}
