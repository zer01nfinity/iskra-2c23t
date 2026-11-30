// Serial protocol decoders on captured waveforms (millivolts, one sample
// period): UART on one channel, I²C (SCL + SDA) and SPI (CLK + MOSI) on both.
// Each decoder returns frames with sample indices (`start`, `end`), so the
// scope can annotate them and export a table.
use super::js_format;
use super::statistics::{seq_max, seq_min};
use std::collections::HashSet;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum FrameKind {
    Start,
    Restart,
    Stop,
    Addr,
    Data,
}

impl FrameKind {
    pub fn as_str(self) -> &'static str {
        match self {
            FrameKind::Start => "start",
            FrameKind::Restart => "restart",
            FrameKind::Stop => "stop",
            FrameKind::Addr => "addr",
            FrameKind::Data => "data",
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum FrameError {
    Framing,
    Parity,
}

impl FrameError {
    pub fn as_str(self) -> &'static str {
        match self {
            FrameError::Framing => "framing",
            FrameError::Parity => "parity",
        }
    }
}

/// I²C R/W bit.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum Direction {
    Read,
    Write,
}

impl Direction {
    pub fn as_str(self) -> &'static str {
        match self {
            Direction::Read => "R",
            Direction::Write => "W",
        }
    }
}

/// One decoded item: a byte, an address or a bus condition.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct DecodedFrame {
    pub kind: FrameKind,
    /// Byte value; the 7-bit address for `Addr`; None for start / stop.
    pub value: Option<i64>,
    /// First and last sample index.
    pub start: usize,
    pub end: usize,
    /// I²C acknowledge bit; None where the bus has none.
    pub ack: Option<bool>,
    /// I²C R/W bit of an address frame.
    pub rw: Option<Direction>,
    /// UART framing / parity error.
    pub error: Option<FrameError>,
}

impl DecodedFrame {
    /// A frame with only a kind and a sample range.
    pub fn new(kind: FrameKind, value: Option<i64>, start: usize, end: usize) -> Self {
        DecodedFrame { kind, value, start, end, ack: None, rw: None, error: None }
    }

    pub fn start_seconds(&self, sample_ns: f64) -> f64 {
        self.start as f64 * sample_ns / 1e9
    }

    pub fn end_seconds(&self, sample_ns: f64) -> f64 {
        self.end as f64 * sample_ns / 1e9
    }

    /// Short label for the scope annotation: "S", "Sr", "P", "@48W", "0x41 'A'", "0xA5!".
    pub fn label(&self) -> String {
        frame_label(self)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Default)]
pub enum Parity {
    #[default]
    None,
    Even,
    Odd,
}

impl Parity {
    pub const ALL: [Parity; 3] = [Parity::None, Parity::Even, Parity::Odd];

    pub fn as_str(self) -> &'static str {
        match self {
            Parity::None => "none",
            Parity::Even => "even",
            Parity::Odd => "odd",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct UartOptions {
    /// 0: detect the rate from the shortest pulses.
    pub baud: i64,
    /// For an idle-low line.
    pub invert: bool,
    pub parity: Parity,
    /// Already digitized levels (skips `digitize`).
    pub levels: Option<Vec<u8>>,
}

impl UartOptions {
    pub fn baud(baud: i64) -> Self {
        UartOptions { baud, ..Default::default() }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct UartDecode {
    /// The rate used (given or detected); None when none could be found.
    pub baud: Option<i64>,
    pub frames: Vec<DecodedFrame>,
}

#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct SpiOptions {
    pub cpol: i64,
    pub cpha: i64,
    pub lsb_first: bool,
    /// Already digitized (clk, mosi) levels.
    pub levels: Option<(Vec<u8>, Vec<u8>)>,
}

impl SpiOptions {
    /// SPI mode 0..3 (CPOL = bit 1, CPHA = bit 0).
    pub fn mode(mode: i64, lsb_first: bool) -> Self {
        SpiOptions { cpol: (mode >> 1) & 1, cpha: mode & 1, lsb_first, levels: None }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SpiDecode {
    pub frames: Vec<DecodedFrame>,
    /// Median distance of the sampling edges, in samples.
    pub period_samples: Option<usize>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub struct LogicEdge {
    pub i: usize,
    pub rise: bool,
}

pub const BAUDS: [i64; 15] =
    [300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115_200, 230_400, 250_000, 460_800, 500_000, 921_600, 1_000_000];

/// Logic levels with a threshold halfway between min and max (or at
/// `threshold`) and 10 % hysteresis. None when the channel carries no edges
/// (flat line).
pub fn digitize(samples: &[f64], threshold: Option<f64>) -> Option<Vec<u8>> {
    digitize_with(samples, threshold, 0.1, 100.0)
}

/// `digitize` with another hysteresis (fraction of the swing) and minimum swing.
pub fn digitize_with(samples: &[f64], threshold: Option<f64>, hysteresis: f64, min_swing_mv: f64) -> Option<Vec<u8>> {
    let (lo, hi) = (seq_min(samples)?, seq_max(samples)?);
    let swing = hi - lo;
    if threshold.is_none() && swing < min_swing_mv {
        return None;
    }
    let mid = threshold.unwrap_or((lo + hi) / 2.0);
    let h = swing * hysteresis / 2.0;
    let mut level: u8 = u8::from(samples[0] >= mid);
    Some(
        samples
            .iter()
            .map(|&v| {
                if level == 1 && v < mid - h {
                    level = 0;
                } else if level == 0 && v > mid + h {
                    level = 1;
                }
                level
            })
            .collect(),
    )
}

/// Indices where the level changes.
pub fn edges(levels: &[u8]) -> Vec<LogicEdge> {
    levels
        .windows(2)
        .enumerate()
        .filter(|(_, w)| w[0] != w[1])
        .map(|(k, w)| LogicEdge { i: k + 1, rise: w[1] == 1 })
        .collect()
}

/// Bit time from the shortest pulse, snapped to a standard rate within 12 %.
pub fn auto_baud(levels: &[u8], sample_ns: f64) -> Option<i64> {
    let e = edges(levels);
    if e.len() < 2 {
        return None;
    }
    let mut runs: Vec<usize> = e.windows(2).map(|w| w[1].i - w[0].i).collect();
    runs.sort_unstable();
    // the shortest few runs can be glitches: use the 10th percentile, at least 2 samples
    let shortest = runs[(runs.len() - 1).min((runs.len() as f64 * 0.1) as usize)];
    if shortest < 2 {
        return None;
    }
    let baud = 1e9 / (shortest as f64 * sample_ns);
    if !(baud.is_finite() && baud > 0.0) {
        return None;
    }
    let mut std = BAUDS[0];
    for b in BAUDS {
        if (b as f64 - baud).abs() < (std as f64 - baud).abs() {
            std = b;
        }
    }
    Some(if (std as f64 - baud).abs() / std as f64 <= 0.12 { std } else { js_format::round(baud) as i64 })
}

/// UART 8N1 (or 8E1 / 8O1 with `parity`), LSB first.
pub fn decode_uart(samples: &[f64], sample_ns: f64, options: &UartOptions) -> UartDecode {
    let Some(mut lv) = options.levels.clone().or_else(|| digitize(samples, None)) else {
        return UartDecode { baud: (options.baud > 0).then_some(options.baud), frames: Vec::new() };
    };
    if options.invert {
        for x in &mut lv {
            *x = u8::from(*x == 0);
        }
    }
    let rate = if options.baud > 0 { Some(options.baud) } else { auto_baud(&lv, sample_ns) };
    let Some(rate) = rate else { return UartDecode { baud: None, frames: Vec::new() } };
    let bit = 1e9 / (rate as f64 * sample_ns); // samples per bit
    if !(bit.is_finite() && bit > 0.0) {
        return UartDecode { baud: Some(rate), frames: Vec::new() };
    }
    let nbits = if options.parity == Parity::None { 8.0 } else { 9.0 };
    let at = |x: f64| js_format::round(x) as usize;
    let mut frames = Vec::new();
    let n = lv.len();
    let mut i = 1;
    while i < n {
        // falling edge out of idle (a high line)
        if !(lv[i - 1] == 1 && lv[i] == 0) {
            i += 1;
            continue;
        }
        let s = i as f64;
        let stop_at_d = js_format::round(s + bit * (nbits + 1.5));
        if stop_at_d >= n as f64 || stop_at_d.is_nan() {
            break;
        }
        let stop_at = stop_at_d as usize;
        if lv[at(s + bit * 0.5)] != 0 {
            // glitch, not a start bit
            i += 1;
            continue;
        }
        let mut value = 0i64;
        let mut ones = 0;
        for k in 0..8 {
            let b = lv[at(s + bit * (1.5 + k as f64))] as i64;
            value |= b << k;
            ones += b;
        }
        let mut parity_error = false;
        if options.parity != Parity::None {
            let p = lv[at(s + bit * 9.5)] as i64;
            parity_error = (ones + p) % 2 != if options.parity == Parity::Even { 0 } else { 1 };
        }
        let framing_error = lv[stop_at] != 1;
        frames.push(DecodedFrame {
            error: if framing_error {
                Some(FrameError::Framing)
            } else if parity_error {
                Some(FrameError::Parity)
            } else {
                None
            },
            ..DecodedFrame::new(FrameKind::Data, Some(value), i, (n - 1).min(at(s + bit * (nbits + 2.0))))
        });
        // resume in the stop bit; on a framing error, at the next edge
        i = if framing_error { stop_at } else { stop_at + 1 };
    }
    UartDecode { baud: Some(rate), frames }
}

/// I²C: START / repeated START, address byte (7-bit + R/W), data bytes with
/// ACK/NACK, STOP. Bits are sampled on SCL rising edges. `levels`: already
/// digitized (scl, sda).
pub fn decode_i2c(scl: &[f64], sda: &[f64], levels: Option<(&[u8], &[u8])>) -> Vec<DecodedFrame> {
    let c = levels.map(|l| l.0.to_vec()).or_else(|| digitize(scl, None));
    let d = levels.map(|l| l.1.to_vec()).or_else(|| digitize(sda, None));
    let (Some(c), Some(d)) = (c, d) else { return Vec::new() };
    let mut frames = Vec::new();
    let mut in_frame = false;
    let mut bits: Vec<u8> = Vec::new();
    let mut byte_start = 0;
    let mut first = true;
    let n = c.len().min(d.len());
    for i in 1..n.max(1) {
        if c[i] == 1 && c[i - 1] == 1 && d[i] != d[i - 1] {
            // SDA changes while SCL is high: START (falling) or STOP (rising)
            if d[i] == 0 {
                let kind = if in_frame { FrameKind::Restart } else { FrameKind::Start };
                frames.push(DecodedFrame::new(kind, None, i, i));
                in_frame = true;
                first = true;
            } else if in_frame {
                frames.push(DecodedFrame::new(FrameKind::Stop, None, i, i));
                in_frame = false;
            }
            bits.clear();
            continue;
        }
        if in_frame && c[i] == 1 && c[i - 1] == 0 {
            if bits.is_empty() {
                byte_start = i;
            }
            bits.push(d[i]);
            if bits.len() == 9 {
                let value = bits[..8].iter().fold(0i64, |v, b| (v << 1) | *b as i64);
                let ack = Some(bits[8] == 0);
                if first {
                    let rw = Some(if value & 1 != 0 { Direction::Read } else { Direction::Write });
                    frames.push(DecodedFrame {
                        ack,
                        rw,
                        ..DecodedFrame::new(FrameKind::Addr, Some(value >> 1), byte_start, i)
                    });
                    first = false;
                } else {
                    frames.push(DecodedFrame { ack, ..DecodedFrame::new(FrameKind::Data, Some(value), byte_start, i) });
                }
                bits.clear();
            }
        }
    }
    frames
}

/// SPI without chip select: CLK + MOSI, mode 0..3, 8 bits MSB first. A
/// pause longer than four clock periods starts a new byte.
pub fn decode_spi(clk: &[f64], mosi: &[f64], options: &SpiOptions) -> SpiDecode {
    let c = options.levels.as_ref().map(|l| l.0.clone()).or_else(|| digitize(clk, None));
    let d = options.levels.as_ref().map(|l| l.1.clone()).or_else(|| digitize(mosi, None));
    let (Some(c), Some(d)) = (c, d) else { return SpiDecode { frames: Vec::new(), period_samples: None } };
    let sample_rising = options.cpol == options.cpha;
    let sample_edges: Vec<usize> = edges(&c).into_iter().filter(|e| e.rise == sample_rising).map(|e| e.i).collect();
    if sample_edges.len() < 8 {
        return SpiDecode { frames: Vec::new(), period_samples: None };
    }
    let mut gaps: Vec<usize> = sample_edges.windows(2).map(|w| w[1] - w[0]).collect();
    gaps.sort_unstable();
    let period = gaps[gaps.len() / 2];
    let mut frames = Vec::new();
    let mut bits: Vec<u8> = Vec::new();
    let mut start = 0;
    for (k, &i) in sample_edges.iter().enumerate() {
        if !bits.is_empty() && i - sample_edges[k - 1] > period * 4 {
            bits.clear(); // idle: framing restarts
        }
        if bits.is_empty() {
            start = i;
        }
        bits.push(if i < d.len() { d[i] } else { 0 });
        if bits.len() == 8 {
            let mut value = 0i64;
            for (b, bit) in bits.iter().enumerate() {
                value |= (*bit as i64) << if options.lsb_first { b } else { 7 - b };
            }
            frames.push(DecodedFrame::new(FrameKind::Data, Some(value), start, i));
            bits.clear();
        }
    }
    SpiDecode { frames, period_samples: Some(period) }
}

// ---- text ----

fn hex(v: i64) -> String {
    format!("0x{v:02X}")
}

fn printable(v: i64) -> String {
    if (0x20..0x7F).contains(&v) {
        char::from(v as u8).to_string()
    } else {
        String::new()
    }
}

/// Short label for the scope annotation.
pub fn frame_label(f: &DecodedFrame) -> String {
    let nack = if f.ack == Some(false) { "!" } else { "" };
    match f.kind {
        FrameKind::Start => "S".into(),
        FrameKind::Restart => "Sr".into(),
        FrameKind::Stop => "P".into(),
        FrameKind::Addr => {
            format!("@{:02X}{}{nack}", f.value.unwrap_or(0), f.rw.map_or("", |d| d.as_str()))
        }
        FrameKind::Data => {
            let v = f.value.unwrap_or(0);
            let ch = printable(v);
            let ch = if ch.is_empty() { String::new() } else { format!(" '{ch}'") };
            format!("{}{ch}{nack}{}", hex(v), if f.error.is_some() { " ✗" } else { "" })
        }
    }
}

/// Text of all data bytes (UART / SPI), non-printables as \xNN.
pub fn frames_text(frames: &[DecodedFrame]) -> String {
    frames
        .iter()
        .filter(|f| f.kind == FrameKind::Data)
        .map(|f| {
            let v = f.value.unwrap_or(0);
            match v {
                10 => "\\n".to_string(),
                13 => "\\r".to_string(),
                _ => {
                    let p = printable(v);
                    if p.is_empty() {
                        format!("\\x{v:02x}")
                    } else {
                        p
                    }
                }
            }
        })
        .collect()
}

/// The frame table: index,time_us,kind,value_hex,char,ack,rw,error
pub fn frames_csv(frames: &[DecodedFrame], sample_ns: f64) -> String {
    let mut out = String::from("index,time_us,kind,value_hex,char,ack,rw,error\n");
    for (k, f) in frames.iter().enumerate() {
        let cells = [
            k.to_string(),
            js_format::fixed(f.start as f64 * sample_ns / 1000.0, 3),
            f.kind.as_str().to_string(),
            f.value.map(hex).unwrap_or_default(),
            f.value.map(|v| printable(v).replace(['"', ','], "")).unwrap_or_default(),
            f.ack.map_or("", |a| if a { "ACK" } else { "NACK" }).to_string(),
            f.rw.map_or("", |d| d.as_str()).to_string(),
            f.error.map_or("", |e| e.as_str()).to_string(),
        ];
        out.push_str(&cells.join(","));
        out.push('\n');
    }
    out
}

// ---- signal synthesis (tests and the demo device) ----

/// Runs `count` times like the JS `for (k = 0; k < count; k++)` with a fractional count.
fn reps(count: f64) -> usize {
    if count > 0.0 && count < 1e9 {
        count.ceil() as usize
    } else {
        0
    }
}

fn pad(a: &[f64], n: usize, fill: f64) -> Vec<f64> {
    let mut out = vec![fill; n];
    let m = a.len().min(n);
    out[..m].copy_from_slice(&a[..m]);
    out
}

/// UART frames: idle high at `hi`, `lo` for 0 bits.
#[derive(Debug, Clone, PartialEq)]
pub struct UartSynth {
    pub baud: f64,
    pub sample_ns: f64,
    /// Samples in the capture.
    pub n: usize,
    pub hi: f64,
    pub lo: f64,
    pub idle_bits: f64,
    pub gap_bits: f64,
}

impl UartSynth {
    pub fn new(baud: f64, sample_ns: f64, n: usize) -> Self {
        UartSynth { baud, sample_ns, n, hi: 3300.0, lo: 0.0, idle_bits: 2.0, gap_bits: 1.0 }
    }
}

/// UART frames of `bytes` (millivolts), padded to `n` samples.
pub fn synth_uart(bytes: &[u8], o: &UartSynth) -> Vec<f64> {
    let bit = 1e9 / (o.baud * o.sample_ns);
    let mut out = vec![o.hi; o.n];
    if !(bit.is_finite() && bit > 0.0 && o.idle_bits.is_finite() && o.gap_bits.is_finite()) {
        return out;
    }
    let n = o.n as i64;
    let mut t = o.idle_bits * bit;
    for &b in bytes {
        let bits = std::iter::once(0).chain((0..8).map(|k| (b >> k) & 1)).chain(std::iter::once(1));
        for (k, v) in bits.enumerate() {
            let a = js_format::round(t + k as f64 * bit) as i64;
            let z = js_format::round(t + (k + 1) as f64 * bit) as i64;
            for i in a.max(0)..z.min(n) {
                out[i as usize] = if v != 0 { o.hi } else { o.lo };
            }
        }
        t += (10.0 + o.gap_bits) * bit;
    }
    out
}

/// An I²C transaction: START, address + R/W, bytes, STOP.
#[derive(Debug, Clone, PartialEq)]
pub struct I2cSynth {
    pub addr: i64,
    /// 0 write, 1 read.
    pub rw: i64,
    pub bytes: Vec<u8>,
    /// Data byte indices answered with NACK.
    pub nack: HashSet<usize>,
    /// Samples per SCL period.
    pub bit_samples: f64,
    pub n: usize,
    pub hi: f64,
    pub lo: f64,
    /// Idle samples before and after.
    pub lead: f64,
}

impl I2cSynth {
    pub fn new(addr: i64, bytes: &[u8], n: usize) -> Self {
        I2cSynth {
            addr,
            rw: 0,
            bytes: bytes.to_vec(),
            nack: HashSet::new(),
            bit_samples: 20.0,
            n,
            hi: 3300.0,
            lo: 0.0,
            lead: 20.0,
        }
    }
}

/// (SCL, SDA) in millivolts, padded to `n` samples.
pub fn synth_i2c(o: &I2cSynth) -> (Vec<f64>, Vec<f64>) {
    let mut scl: Vec<f64> = Vec::new();
    let mut sda: Vec<f64> = Vec::new();
    let mut push = |c: i64, d: i64, count: f64| {
        for _ in 0..reps(count) {
            scl.push(if c != 0 { o.hi } else { o.lo });
            sda.push(if d != 0 { o.hi } else { o.lo });
        }
    };
    let q = o.bit_samples / 4.0;
    let send_byte = |push: &mut dyn FnMut(i64, i64, f64), v: i64, ack_bit: i64| {
        for b in (0..8).rev().map(|k| (v >> k) & 1).chain(std::iter::once(ack_bit)) {
            push(0, b, q);
            push(1, b, 2.0 * q);
            push(0, b, q);
        }
    };
    push(1, 1, o.lead);
    push(1, 0, q); // START: SDA falls while SCL is high
    push(0, 0, q);
    send_byte(&mut push, (o.addr << 1) | o.rw, 0);
    for (k, &v) in o.bytes.iter().enumerate() {
        send_byte(&mut push, v as i64, i64::from(o.nack.contains(&k)));
    }
    push(0, 0, q);
    push(1, 0, q);
    push(1, 1, o.lead); // STOP: SDA rises while SCL is high
    (pad(&scl, o.n, o.hi), pad(&sda, o.n, o.hi))
}

/// SPI bytes, MSB first.
#[derive(Debug, Clone, PartialEq)]
pub struct SpiSynth {
    pub cpol: i64,
    pub cpha: i64,
    /// Samples per clock period.
    pub bit_samples: f64,
    pub n: usize,
    pub hi: f64,
    pub lo: f64,
    /// Idle samples before and after.
    pub lead: f64,
    /// Idle clock periods between bytes.
    pub gap: f64,
}

impl SpiSynth {
    pub fn new(cpol: i64, cpha: i64, n: usize) -> Self {
        SpiSynth { cpol, cpha, bit_samples: 16.0, n, hi: 3300.0, lo: 0.0, lead: 16.0, gap: 0.0 }
    }
}

/// (CLK, MOSI) in millivolts, padded to `n` samples.
pub fn synth_spi(bytes: &[u8], o: &SpiSynth) -> (Vec<f64>, Vec<f64>) {
    let mut clk: Vec<f64> = Vec::new();
    let mut mosi: Vec<f64> = Vec::new();
    let idle = if o.cpol != 0 { o.hi } else { o.lo };
    let active = if o.cpol != 0 { o.lo } else { o.hi };
    let mut push = |c: f64, d: i64, count: f64| {
        for _ in 0..reps(count) {
            clk.push(c);
            mosi.push(if d != 0 { o.hi } else { o.lo });
        }
    };
    let h = o.bit_samples / 2.0;
    push(idle, 0, o.lead);
    for (idx, &v) in bytes.iter().enumerate() {
        for k in (0..8).rev() {
            let b = ((v >> k) & 1) as i64;
            if o.cpha == 0 {
                // data valid before the leading edge, sampled on it
                push(idle, b, h);
                push(active, b, h);
            } else {
                // data changes on the leading edge, sampled on the trailing one
                push(active, b, h);
                push(idle, b, h);
            }
        }
        if o.gap != 0.0 && idx + 1 < bytes.len() {
            push(idle, 0, o.gap * o.bit_samples);
        }
    }
    push(idle, 0, o.lead);
    (pad(&clk, o.n, idle), pad(&mosi, o.n, o.lo))
}
