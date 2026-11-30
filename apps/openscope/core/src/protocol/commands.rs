// Command builders. The firmware takes one command per line of at most 95
// bytes; anything else would desynchronise replies.
use crate::error::{Error, Result};
use async_trait::async_trait;

pub const MAX_LINE: usize = 95;
/// Up to 40 samples per ARB:DATA line (80 hex digits: 89 bytes with the name).
pub const ARB_CHUNK: usize = 40;

pub fn check(text: &str) -> Result<&str> {
    if text.trim_matches(' ').is_empty() {
        return Err(Error::EmptyCommand);
    }
    if text.contains('\n') || text.contains('\r') {
        return Err(Error::Multiline);
    }
    if text.len() > MAX_LINE {
        return Err(Error::TooLong);
    }
    Ok(text)
}

fn on_off(on: bool) -> &'static str {
    if on {
        "ON"
    } else {
        "OFF"
    }
}

pub const IDN: &str = "*IDN?";
pub const SCREEN: &str = "SCREEN?";
pub const MEAS_ALL: &str = "MEAS:ALL?";
pub const MEAS: &str = "MEAS?";
pub const STATS: &str = "MEAS:STAT?";
pub const STATS_RESET: &str = "MEAS:STAT:RESET";
pub const MODE: &str = "MEAS:MODE?";
pub const GEN: &str = "GEN?";
pub const SYS: &str = "SYS?";
pub const SCREENSHOT: &str = "SCREENSHOT?";
pub const SCREENSHOT_RLE: &str = "SCREENSHOT:RLE?";
pub const WAVE: &str = "WAVE?";
pub const BODE: &str = "BODE?";
pub const BOOTLOADER: &str = "BOOTLOADER CONFIRM";
pub const LOG: &str = "LOG?";
pub const LOG_STOP: &str = "LOG:STOP";
pub const SCOPE_RUN_QUERY: &str = "SCOPE:RUN?";
pub const ARB: &str = "ARB?";
pub const ARB_END: &str = "ARB:END";
pub const ARB_SAVE: &str = "ARB:SAVE";
pub const TOLERANCE_QUERY: &str = "MEAS:TOL?";
pub const ESERIES: &str = "MEAS:ESERIES?";
pub const BREAKS: &str = "MEAS:BREAKS?";

pub fn set_screen(name: &str) -> String {
    format!("SCREEN {name}")
}
pub fn set_mode(mode: &str) -> String {
    format!("MEAS:MODE {mode}")
}
/// HOLD | REL | LOCK
pub fn flag(name: &str, on: bool) -> String {
    format!("MEAS:{name} {}", on_off(on))
}
pub fn key(name: &str, long: bool) -> String {
    if long {
        format!("KEY {name} LONG")
    } else {
        format!("KEY {name}")
    }
}
pub fn stream(on: bool) -> String {
    format!("MEAS:STREAM {}", on_off(on))
}
pub fn log_start(seconds: i64) -> String {
    format!("LOG:START {}", seconds.max(1))
}
pub fn gen_wave(name: &str) -> String {
    format!("GEN:WAVE {name}")
}
pub fn gen_freq(hz: f64) -> String {
    format!("GEN:FREQ {}", hz.round() as i64)
}
pub fn gen_duty(pct: f64) -> String {
    format!("GEN:DUTY {}", pct.round() as i64)
}
pub fn gen_amp(volts: f64) -> String {
    format!("GEN:AMP {:.1}", volts)
}
pub fn gen_out(on: bool) -> String {
    format!("GEN:OUT {}", on_off(on))
}
pub fn scope_run(run: bool) -> String {
    if run { "SCOPE:RUN" } else { "SCOPE:STOP" }.to_string()
}
pub fn arb_load(n: usize) -> String {
    format!("ARB:LOAD {n}")
}
pub fn tolerance(value: &str) -> String {
    format!("MEAS:TOL {value}")
}

pub fn arb_data(bytes: &[u8]) -> Result<String> {
    if bytes.len() > ARB_CHUNK {
        return Err(Error::BadArb("at most 40 samples per ARB:DATA".into()));
    }
    let hex: String = bytes.iter().map(|b| format!("{b:02X}")).collect();
    Ok(format!("ARB:DATA {hex}"))
}

/// The whole upload of an arbitrary waveform (firmware u9).
pub fn arb_upload(bytes: &[u8]) -> Result<Vec<String>> {
    if !(2..=2048).contains(&bytes.len()) {
        return Err(Error::BadArb("ARB needs 2..2048 samples".into()));
    }
    let mut out = vec![arb_load(bytes.len())];
    for chunk in bytes.chunks(ARB_CHUNK) {
        out.push(arb_data(chunk)?);
    }
    out.push(ARB_END.to_string());
    Ok(out)
}

pub const WAVES: [&str; 16] = [
    "SINE", "SQUARE", "SAW", "HALF", "FULL", "STEPUP", "STEPDN", "EXPUP", "EXPDN", "DC", "MULTI", "SINK", "LORENTZ",
    "TRI", "NOISE", "ARB",
];
pub const KEYS: [&str; 14] = [
    "MENU", "OK", "UP", "DOWN", "LEFT", "RIGHT", "F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1", "CH2",
];
/// Keys with a long-press function (src/remote.c).
pub const LONG_KEYS: [&str; 7] = ["F1", "F2", "F3", "F4", "AUTO", "SAVE", "CH1"];

/// Anything that can run protocol commands: the live session, the demo meter,
/// a test double. Replies are single lines; blocks come back as bytes.
/// "ERR ..." replies come back as `Error::Device`.
#[async_trait]
pub trait CommandRunner: Send + Sync {
    async fn command(&self, text: &str) -> Result<String>;
    async fn block(&self, text: &str) -> Result<Vec<u8>>;
}
