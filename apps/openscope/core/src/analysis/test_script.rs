// Test scripts: a few lines of text that drive the meter and check readings,
// e.g. a production test of a power supply board.
//
//   # 5 V rail
//   mode DCV
//   wait 1s
//   expect 4.9..5.1 V
//   expect 5 ±2% V within 3s
//   gen freq 1k
//   gen out on
//   key F1 long
//   send SCOPE:RUN
//   note "board 17"
//
// `parse` is pure; `run` talks to the meter through a `ScriptContext` (a
// CommandRunner plus an injectable reading source, sleep and clock).
use super::alarm::parse_si;
use super::js_format::{self, CSV_BOM};
use crate::error::{Error, Result};
use crate::protocol::commands::{self, CommandRunner};
use crate::protocol::replies::{is_error_reply, MeterReading};
use futures_util::future::BoxFuture;
use regex::Regex;
use std::sync::{Arc, OnceLock};
use std::time::{Duration, SystemTime};

#[derive(Debug, Clone, PartialEq)]
pub enum ScriptAction {
    /// A protocol command (mode, screen, gen, key, send).
    Command(String),
    Wait {
        ms: f64,
    },
    /// A reading between `lo` and `hi` (base units), of `base` when set.
    ExpectRange {
        lo: f64,
        hi: f64,
        base: Option<String>,
        within_ms: f64,
    },
    /// A reading whose text is exactly this ("OPEN").
    ExpectText {
        text: String,
        within_ms: f64,
    },
    Note(String),
}

#[derive(Debug, Clone, PartialEq)]
pub struct ScriptStep {
    /// 1-based line in the script.
    pub line: usize,
    /// The line without its comment.
    pub src: String,
    /// mode, screen, gen, key, send, wait, expect, note
    pub op: String,
    pub action: ScriptAction,
}

impl ScriptStep {
    pub fn command(&self) -> Option<&str> {
        match &self.action {
            ScriptAction::Command(c) => Some(c),
            _ => None,
        }
    }

    pub fn ms(&self) -> Option<f64> {
        match self.action {
            ScriptAction::Wait { ms } => Some(ms),
            _ => None,
        }
    }

    pub fn lo(&self) -> Option<f64> {
        match self.action {
            ScriptAction::ExpectRange { lo, .. } => Some(lo),
            _ => None,
        }
    }

    pub fn hi(&self) -> Option<f64> {
        match self.action {
            ScriptAction::ExpectRange { hi, .. } => Some(hi),
            _ => None,
        }
    }

    pub fn base(&self) -> Option<&str> {
        match &self.action {
            ScriptAction::ExpectRange { base, .. } => base.as_deref(),
            _ => None,
        }
    }

    pub fn within(&self) -> Option<f64> {
        match self.action {
            ScriptAction::ExpectRange { within_ms, .. } | ScriptAction::ExpectText { within_ms, .. } => Some(within_ms),
            _ => None,
        }
    }

    /// The expected text, or the note.
    pub fn text(&self) -> Option<&str> {
        match &self.action {
            ScriptAction::ExpectText { text, .. } | ScriptAction::Note(text) => Some(text),
            _ => None,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ScriptIssue {
    pub line: usize,
    pub msg: String,
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct ParsedScript {
    pub steps: Vec<ScriptStep>,
    pub errors: Vec<ScriptIssue>,
}

/// A reading as the script sees it.
#[derive(Debug, Clone, PartialEq)]
pub struct ScriptReading {
    /// Text as shown ("5.002", "OPEN").
    pub value: String,
    /// Base units, None for text.
    pub v: Option<f64>,
    pub base: String,
}

impl ScriptReading {
    pub fn new(value: &str, v: Option<f64>, base: &str) -> Self {
        ScriptReading { value: value.to_string(), v, base: base.to_string() }
    }

    pub fn from_reading(r: &MeterReading) -> Self {
        ScriptReading { value: r.value.clone(), v: r.base_value(), base: r.base_unit() }
    }
}

type NextReading = Box<dyn Fn(f64) -> BoxFuture<'static, Option<ScriptReading>> + Send + Sync>;
type Sleep = Box<dyn Fn(f64) -> BoxFuture<'static, Result<()>> + Send + Sync>;

/// What the runner needs: the meter for commands, where readings come from,
/// a sleep, a clock (ms) and an abort flag. Tests inject all of them.
pub struct ScriptContext {
    pub runner: Arc<dyn CommandRunner>,
    /// The next reading, waiting at most `timeout_ms`; None when none came.
    pub next_reading: NextReading,
    pub sleep: Sleep,
    /// Milliseconds on any monotonic clock.
    pub now: Box<dyn Fn() -> f64 + Send + Sync>,
    pub aborted: Box<dyn Fn() -> bool + Send + Sync>,
}

impl ScriptContext {
    /// A context with a real sleep (tokio), the wall clock and no abort flag
    /// (cancel by dropping the `run` future, or set one with `with_abort`).
    pub fn new<F>(runner: Arc<dyn CommandRunner>, next_reading: F) -> Self
    where
        F: Fn(f64) -> BoxFuture<'static, Option<ScriptReading>> + Send + Sync + 'static,
    {
        ScriptContext {
            runner,
            next_reading: Box::new(next_reading),
            sleep: Box::new(|ms| {
                Box::pin(async move {
                    tokio::time::sleep(Duration::from_secs_f64(ms.clamp(0.0, 1e9) / 1000.0)).await;
                    Ok(())
                })
            }),
            now: Box::new(|| {
                SystemTime::now().duration_since(SystemTime::UNIX_EPOCH).map_or(0.0, |d| d.as_secs_f64() * 1000.0)
            }),
            aborted: Box::new(|| false),
        }
    }

    pub fn with_sleep(mut self, f: impl Fn(f64) -> BoxFuture<'static, Result<()>> + Send + Sync + 'static) -> Self {
        self.sleep = Box::new(f);
        self
    }

    pub fn with_clock(mut self, f: impl Fn() -> f64 + Send + Sync + 'static) -> Self {
        self.now = Box::new(f);
        self
    }

    pub fn with_abort(mut self, f: impl Fn() -> bool + Send + Sync + 'static) -> Self {
        self.aborted = Box::new(f);
        self
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum StepStatus {
    Done,
    Pass,
    Fail,
    Error,
    Skipped,
}

impl StepStatus {
    pub fn as_str(self) -> &'static str {
        match self {
            StepStatus::Done => "done",
            StepStatus::Pass => "pass",
            StepStatus::Fail => "fail",
            StepStatus::Error => "error",
            StepStatus::Skipped => "skipped",
        }
    }
}

#[derive(Debug, Clone, PartialEq)]
pub struct ScriptStepResult {
    pub line: usize,
    pub src: String,
    pub status: StepStatus,
    /// Reply, "got (wanted)", the note or the error text.
    pub detail: String,
    /// The last reading of an expect step, base units.
    pub measured: Option<f64>,
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct ScriptRun {
    pub passed: usize,
    pub failed: usize,
    pub results: Vec<ScriptStepResult>,
}

const MODES: [&str; 12] =
    ["AUTO", "DCV", "ACV", "RES", "DIODE", "CAP", "LIVE", "TEMP", "AC10A", "DC10A", "ACMA", "DCMA"];
const SCREENS: [&str; 5] = ["DMM", "SCOPE", "GEN", "MENU", "SETTINGS"];

/// Exact unit token -> (base unit, factor).
fn unit_entry(token: &str) -> Option<(&'static str, f64)> {
    Some(match token {
        "V" => ("V", 1.0),
        "MV" => ("V", 1e-3),
        "UV" => ("V", 1e-6),
        "A" => ("A", 1.0),
        "MA" => ("A", 1e-3),
        "UA" => ("A", 1e-6),
        "µA" => ("A", 1e-6),
        "Ω" => ("Ω", 1.0),
        "OHM" => ("Ω", 1.0),
        "R" => ("Ω", 1.0),
        "KΩ" => ("Ω", 1e3),
        "KOHM" => ("Ω", 1e3),
        "MΩ" => ("Ω", 1e6),
        "MOHM" => ("Ω", 1e6),
        "F" => ("F", 1.0),
        "MF" => ("F", 1e-3),
        "UF" => ("F", 1e-6),
        "µF" => ("F", 1e-6),
        "NF" => ("F", 1e-9),
        "PF" => ("F", 1e-12),
        "C" => ("°C", 1.0),
        "°C" => ("°C", 1.0),
        _ => return None,
    })
}

fn unit_of(token: &str) -> Option<(&'static str, f64)> {
    unit_entry(&token.to_uppercase()).or_else(|| unit_entry(token))
}

fn regex(cell: &'static OnceLock<Regex>, pattern: &str) -> &'static Regex {
    cell.get_or_init(|| Regex::new(pattern).unwrap())
}

/// "1s", "250ms", "2m", "500" (ms) -> milliseconds.
pub fn parse_duration(text: Option<&str>) -> Option<f64> {
    static RE: OnceLock<Regex> = OnceLock::new();
    let m = regex(&RE, r"^(?i)([0-9]+(?:\.[0-9]+)?)(ms|s|m)?$").captures(text?)?;
    let v: f64 = m[1].parse().ok()?;
    let unit = m.get(2).map_or("ms".to_string(), |u| u.as_str().to_lowercase());
    let k = match unit.as_str() {
        "s" => 1000.0,
        "m" => 60000.0,
        _ => 1.0,
    };
    Some(v * k)
}

enum Expectation {
    Range { lo: f64, hi: f64, base: Option<String>, within: f64 },
    Text { text: String, within: f64 },
    Error(String),
}

/// "4.9..5.1", "5±2%", "5 ±0.1", "10k ±1%" (with the unit token after)
fn parse_expect(args: &[String]) -> Expectation {
    static WITHIN: OnceLock<Regex> = OnceLock::new();
    static WORD: OnceLock<Regex> = OnceLock::new();
    static RANGE: OnceLock<Regex> = OnceLock::new();
    static PM: OnceLock<Regex> = OnceLock::new();
    static PLUS_MINUS: OnceLock<Regex> = OnceLock::new();
    let mut rest = args.join(" ");
    let mut within = 3000.0;
    if let Some(w) = regex(&WITHIN, r"(?i)\s+within\s+(\S+)\s*$").captures(&rest) {
        let Some(d) = parse_duration(Some(&w[1])) else {
            return Expectation::Error(format!("bad duration \"{}\"", &w[1]));
        };
        within = d;
        rest.truncate(w.get(0).unwrap().start());
    }
    let rest = rest.trim();
    if regex(&WORD, r#"^(?:"[^"]*"|[A-Z]+)$"#).is_match(rest) && unit_entry(&rest.to_uppercase()).is_none() {
        return Expectation::Text { text: rest.replace('"', ""), within }; // e.g. expect OPEN
    }
    let mut tokens: Vec<&str> = rest.split_whitespace().collect();
    if tokens.is_empty() {
        tokens.push("");
    }
    let mut unit = None;
    if tokens.len() > 1 {
        let last = tokens[tokens.len() - 1];
        let Some(u) = unit_of(last) else { return Expectation::Error(format!("unknown unit \"{last}\"")) };
        unit = Some(u);
        tokens.pop();
    }
    let expr = tokens.concat();
    let factor = unit.map_or(1.0, |u| u.1);
    let (lo, hi);
    if let Some(m) = regex(&RANGE, r"^(.+?)\.\.(.+)$").captures(&expr) {
        lo = parse_si(Some(&m[1]));
        hi = parse_si(Some(&m[2]));
    } else if let Some(m) = regex(&PM, r"^(.+?)±(.+?)(%?)$")
        .captures(&expr)
        .or_else(|| regex(&PLUS_MINUS, r"^(.+?)\+-(.+?)(%?)$").captures(&expr))
    {
        let (Some(nom), Some(tol)) = (parse_si(Some(&m[1])), parse_si(Some(&m[2]))) else {
            return Expectation::Error(format!("bad limits \"{expr}\""));
        };
        let d = if m[3].is_empty() { tol } else { nom.abs() * tol / 100.0 };
        lo = Some(nom - d);
        hi = Some(nom + d);
    } else {
        return Expectation::Error(format!("expected \"lo..hi\" or \"nominal ±tol[%]\", got \"{expr}\""));
    }
    match (lo, hi) {
        (Some(lo), Some(hi)) if lo <= hi => {
            Expectation::Range { lo: lo * factor, hi: hi * factor, base: unit.map(|u| u.0.to_string()), within }
        }
        _ => Expectation::Error(format!("bad limits \"{expr}\"")),
    }
}

/// Steps and per-line errors of a script.
pub fn parse(text: &str) -> ParsedScript {
    static COMMENT: OnceLock<Regex> = OnceLock::new();
    let mut out = ParsedScript::default();
    for (idx, raw) in text.split('\n').enumerate() {
        let line = idx + 1;
        let raw = raw.strip_suffix('\r').unwrap_or(raw);
        let raw = match regex(&COMMENT, r"\s+#.*$").find(raw) {
            Some(c) => &raw[..c.start()],
            None => raw,
        };
        let src = raw.trim();
        if src.is_empty() || src.starts_with('#') {
            continue;
        }
        let parts: Vec<String> = src.split_whitespace().map(String::from).collect();
        let word = parts[0].clone();
        let args = &parts[1..];
        let op = word.to_lowercase();
        let arg = |k: usize| args.get(k).map_or("", String::as_str);
        let action = match op.as_str() {
            "mode" => {
                let m = arg(0).to_uppercase();
                if MODES.contains(&m.as_str()) {
                    Ok(ScriptAction::Command(format!("MEAS:MODE {m}")))
                } else {
                    Err(format!("unknown mode \"{}\"", arg(0)))
                }
            }
            "screen" => {
                let s = arg(0).to_uppercase();
                if SCREENS.contains(&s.as_str()) {
                    Ok(ScriptAction::Command(format!("SCREEN {s}")))
                } else {
                    Err(format!("unknown screen \"{}\"", arg(0)))
                }
            }
            "gen" => {
                let what = arg(0).to_lowercase();
                let val = arg(1);
                let lower = val.to_lowercase();
                if what == "wave" && commands::WAVES.contains(&val.to_uppercase().as_str()) {
                    Ok(ScriptAction::Command(format!("GEN:WAVE {}", val.to_uppercase())))
                } else if what == "out" && (lower == "on" || lower == "off") {
                    Ok(ScriptAction::Command(format!("GEN:OUT {}", val.to_uppercase())))
                } else if ["freq", "duty", "amp"].contains(&what.as_str()) && !val.is_empty() {
                    Ok(ScriptAction::Command(format!("GEN:{} {val}", what.to_uppercase())))
                } else {
                    Err("gen wave <name> | freq <hz> | duty <%> | amp <V> | out on|off".to_string())
                }
            }
            "key" => {
                let k = arg(0).to_uppercase();
                if commands::KEYS.contains(&k.as_str()) {
                    let long = if arg(1).to_lowercase() == "long" { " LONG" } else { "" };
                    Ok(ScriptAction::Command(format!("KEY {k}{long}")))
                } else {
                    Err(format!("unknown key \"{}\"", arg(0)))
                }
            }
            "send" => {
                if args.is_empty() {
                    Err("send <command>".to_string())
                } else {
                    Ok(ScriptAction::Command(args.join(" ")))
                }
            }
            "wait" => match parse_duration(Some(arg(0))) {
                Some(ms) => Ok(ScriptAction::Wait { ms }),
                None => Err(format!("bad duration \"{}\"", arg(0))),
            },
            "expect" => match parse_expect(args) {
                Expectation::Error(msg) => Err(msg),
                Expectation::Range { lo, hi, base, within } => {
                    Ok(ScriptAction::ExpectRange { lo, hi, base, within_ms: within })
                }
                Expectation::Text { text, within } => Ok(ScriptAction::ExpectText { text, within_ms: within }),
            },
            "note" => {
                let t = args.join(" ");
                let t = t.strip_prefix('"').unwrap_or(&t);
                let t = t.strip_suffix('"').unwrap_or(t);
                Ok(ScriptAction::Note(t.to_string()))
            }
            _ => Err(format!("unknown step \"{word}\"")),
        };
        match action {
            Ok(action) => out.steps.push(ScriptStep { line, src: src.to_string(), op, action }),
            Err(msg) => out.errors.push(ScriptIssue { line, msg }),
        }
    }
    out
}

/// Numbers in step details: 4 decimals in exponent form outside 1e-3..1e4.
pub fn fmt(v: f64) -> String {
    if v.abs() >= 1e4 || (v.abs() < 1e-3 && v != 0.0) {
        return js_format::exponential(v, 4);
    }
    js_format::number(js_format::precision(v, 6).parse().unwrap_or(v))
}

async fn run_step(step: &ScriptStep, ctx: &ScriptContext, r: &mut ScriptStepResult) -> Result<()> {
    match &step.action {
        ScriptAction::Command(c) => {
            let reply = ctx.runner.command(c).await?;
            if is_error_reply(&reply) {
                return Err(Error::Device(reply[3..].trim().to_string()));
            }
            r.detail = reply;
        }
        ScriptAction::Wait { ms } => (ctx.sleep)(*ms).await?,
        ScriptAction::Note(t) => r.detail = t.clone(),
        ScriptAction::ExpectRange { .. } | ScriptAction::ExpectText { .. } => {
            let within = step.within().unwrap_or(3000.0);
            let deadline = (ctx.now)() + within;
            let mut last: Option<ScriptReading> = None;
            let mut ok = false;
            while !ok && (ctx.now)() <= deadline && !(ctx.aborted)() {
                last = (ctx.next_reading)((deadline - (ctx.now)()).max(50.0)).await;
                let Some(got) = &last else { break };
                match &step.action {
                    ScriptAction::ExpectText { text, .. } => ok = got.value == *text,
                    ScriptAction::ExpectRange { lo, hi, base, .. } => {
                        if let Some(v) = got.v {
                            ok = base.as_ref().is_none_or(|b| got.base == *b) && v >= *lo && v <= *hi;
                        }
                    }
                    _ => {}
                }
            }
            r.status = if ok { StepStatus::Pass } else { StepStatus::Fail };
            let want = match &step.action {
                ScriptAction::ExpectRange { lo, hi, base, .. } => {
                    format!("{}..{} {}", fmt(*lo), fmt(*hi), base.as_deref().unwrap_or(""))
                        .trim_matches(' ')
                        .to_string()
                }
                _ => step.text().unwrap_or("").to_string(),
            };
            let got = match &last {
                Some(ScriptReading { v: Some(v), base, .. }) => format!("{} {base}", fmt(*v)),
                Some(l) if l.value.is_empty() => "—".to_string(),
                Some(l) => l.value.clone(),
                None => "no reading".to_string(),
            };
            r.detail = format!("{got} ({want})");
            r.measured = last.and_then(|l| l.v);
        }
    }
    Ok(())
}

/// Runs the steps in order; `on_step` sees every result as it happens. An
/// error (command refused, link lost) stops the run, since the meter is
/// then in an unknown state; once `aborted` is set the rest is skipped.
pub async fn run(steps: &[ScriptStep], ctx: &ScriptContext, mut on_step: impl FnMut(&ScriptStepResult)) -> ScriptRun {
    let mut out = ScriptRun::default();
    for step in steps {
        if (ctx.aborted)() {
            out.results.push(ScriptStepResult {
                line: step.line,
                src: step.src.clone(),
                status: StepStatus::Skipped,
                detail: "aborted".into(),
                measured: None,
            });
            continue;
        }
        let mut r = ScriptStepResult {
            line: step.line,
            src: step.src.clone(),
            status: StepStatus::Done,
            detail: String::new(),
            measured: None,
        };
        if let Err(e) = run_step(step, ctx, &mut r).await {
            r.status = StepStatus::Error;
            r.detail = e.to_string();
        }
        match r.status {
            StepStatus::Pass => out.passed += 1,
            StepStatus::Fail | StepStatus::Error => out.failed += 1,
            _ => {}
        }
        on_step(&r);
        let stop = r.status == StepStatus::Error; // the meter is in an unknown state
        out.results.push(r);
        if stop {
            break;
        }
    }
    out
}

/// The run as CSV (with a BOM): "# key: value" lines, then line,step,status,detail.
pub fn report_csv(results: &[ScriptStepResult], meta: &[(&str, &str)]) -> String {
    let q = |s: &str| format!("\"{}\"", s.replace('"', "\"\""));
    let mut lines: Vec<String> = meta.iter().map(|(k, v)| format!("# {k}: {v}")).collect();
    lines.push("line,step,status,detail".into());
    lines.extend(results.iter().map(|r| format!("{},{},{},{}", r.line, q(&r.src), r.status.as_str(), q(&r.detail))));
    format!("{CSV_BOM}{}\n", lines.join("\n"))
}
