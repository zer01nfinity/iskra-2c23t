// Ported from the Swift AnalysisScriptTests (originally apps/desktop/test/
// features.test.mjs): test scripts.
use async_trait::async_trait;
use openscope_core::analysis::test_script::*;
use openscope_core::error::{Error, Result};
use openscope_core::protocol::commands::CommandRunner;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};

/// A meter that answers OK and refuses "BAD"; records what was sent.
#[derive(Default)]
struct FakeRunner {
    log: Mutex<Vec<String>>,
}

impl FakeRunner {
    fn sent(&self) -> Vec<String> {
        self.log.lock().unwrap().clone()
    }
}

#[async_trait]
impl CommandRunner for FakeRunner {
    async fn command(&self, text: &str) -> Result<String> {
        self.log.lock().unwrap().push(text.to_string());
        match text {
            "BAD" => Err(Error::Device("unknown command, try HELP".into())),
            "ERRREPLY" => Ok("ERR out of range".into()),
            _ => Ok("OK".into()),
        }
    }

    async fn block(&self, _text: &str) -> Result<Vec<u8>> {
        Ok(Vec::new())
    }
}

/// A clock that only moves when a reading is taken or the script sleeps.
#[derive(Default)]
struct FakeClock(Mutex<f64>);

impl FakeClock {
    fn now(&self) -> f64 {
        *self.0.lock().unwrap()
    }

    fn advance(&self, ms: f64) {
        *self.0.lock().unwrap() += ms;
    }
}

/// A context on a fake clock whose readings each take `step_ms` and return `reading`.
fn fake_context(runner: Arc<FakeRunner>, clock: Arc<FakeClock>, step_ms: f64, reading: ScriptReading) -> ScriptContext {
    let (c1, c2, c3) = (clock.clone(), clock.clone(), clock);
    ScriptContext::new(runner, move |_| {
        c1.advance(step_ms);
        let r = reading.clone();
        Box::pin(async move { Some(r) })
    })
    .with_sleep(move |ms| {
        c2.advance(ms);
        Box::pin(async { Ok(()) })
    })
    .with_clock(move || c3.now())
    .with_abort(|| false)
}

#[test]
fn parsing() {
    let parsed = parse(
        "
# rail check
mode dcv
wait 1s
expect 4.9..5.1 V
expect 5 ±2% V within 2s
expect 4700m..5200m v
expect 10k ±1% Ω
expect OPEN
gen freq 1k
gen out on
key f1 long
send SCOPE:RUN   # comment
note \"board 17\"
bogus
mode XYZ
expect 5..4 V",
    );
    let steps = &parsed.steps;
    assert_eq!(parsed.errors.iter().map(|e| e.line).collect::<Vec<_>>(), vec![15, 16, 17]);
    assert_eq!(parsed.errors[0].msg, "unknown step \"bogus\"");
    assert_eq!(parsed.errors[1].msg, "unknown mode \"XYZ\"");
    assert_eq!(parsed.errors[2].msg, "bad limits \"5..4\"");
    assert_eq!(steps[0].command(), Some("MEAS:MODE DCV"));
    assert_eq!(steps[1].ms(), Some(1000.0));
    assert_eq!(steps[2].lo(), Some(4.9));
    assert_eq!(steps[2].hi(), Some(5.1));
    assert_eq!(steps[2].base(), Some("V"));
    assert_eq!(steps[2].within(), Some(3000.0));
    assert!((steps[3].lo().unwrap_or(0.0) - 4.9).abs() <= 1e-9);
    assert_eq!(steps[3].within(), Some(2000.0));
    assert!((steps[4].lo().unwrap_or(0.0) - 4.7).abs() <= 1e-9);
    assert_eq!(steps[4].base(), Some("V"));
    assert_eq!(steps[5].lo(), Some(9900.0));
    assert_eq!(steps[5].hi(), Some(10100.0));
    assert_eq!(steps[5].base(), Some("Ω"));
    assert_eq!(steps[6].action, ScriptAction::ExpectText { text: "OPEN".into(), within_ms: 3000.0 });
    assert_eq!(steps[7].command(), Some("GEN:FREQ 1k"));
    assert_eq!(steps[8].command(), Some("GEN:OUT ON"));
    assert_eq!(steps[9].command(), Some("KEY F1 LONG"));
    assert_eq!(steps[10].command(), Some("SCOPE:RUN"));
    assert_eq!(steps[10].src, "send SCOPE:RUN");
    assert_eq!(steps[11].text(), Some("board 17"));
    assert_eq!(steps[11].op, "note");
}

#[test]
fn parsing_errors_and_forms() {
    let p = parse(
        "gen wave sine
gen wave bogus
screen scope
screen moon
key OK
key NOPE
send
wait 2x
wait 2m
expect 5 +-0.1 mA
expect 5 ±0.1 parsecs
expect 5 V within soon
expect 5
expect -1..1
expect \"LIVE\"\r",
    );
    assert_eq!(p.steps.iter().map(|s| s.line).collect::<Vec<_>>(), vec![1, 3, 5, 9, 10, 14, 15]);
    assert_eq!(p.steps[0].command(), Some("GEN:WAVE SINE"));
    assert_eq!(p.steps[1].command(), Some("SCREEN SCOPE"));
    assert_eq!(p.steps[2].command(), Some("KEY OK"));
    assert_eq!(p.steps[3].ms(), Some(120_000.0));
    assert!((p.steps[4].lo().unwrap_or(0.0) - 4.9e-3).abs() <= 1e-12);
    assert_eq!(p.steps[4].base(), Some("A"));
    assert_eq!(p.steps[5].base(), None);
    assert_eq!(p.steps[6].text(), Some("LIVE"));
    assert_eq!(
        p.errors.iter().map(|e| e.msg.as_str()).collect::<Vec<_>>(),
        vec![
            "gen wave <name> | freq <hz> | duty <%> | amp <V> | out on|off",
            "unknown screen \"moon\"",
            "unknown key \"NOPE\"",
            "send <command>",
            "bad duration \"2x\"",
            "unknown unit \"parsecs\"",
            "bad duration \"soon\"",
            "expected \"lo..hi\" or \"nominal ±tol[%]\", got \"5\"",
        ]
    );
}

#[tokio::test]
async fn running_against_a_meter() {
    let steps =
        parse("mode DCV\nexpect 4.9..5.1 V within 200ms\nexpect 11..13 V within 100ms\nsend BAD\nnote never").steps;
    let runner = Arc::new(FakeRunner::default());
    let clock = Arc::new(FakeClock::default());
    let ctx = fake_context(runner.clone(), clock.clone(), 5.0, ScriptReading::new("5.002", Some(5.002), "V"));
    let mut seen = Vec::new();
    let res = run(&steps, &ctx, |r| seen.push(r.status)).await;
    assert_eq!(seen, vec![StepStatus::Done, StepStatus::Pass, StepStatus::Fail, StepStatus::Error]); // stops at the error
    assert_eq!(res.passed, 1);
    assert_eq!(res.failed, 2);
    assert_eq!(res.results.len(), 4);
    assert_eq!(res.results[0].detail, "OK");
    assert_eq!(res.results[1].detail, "5.002 V (4.9..5.1 V)");
    assert_eq!(res.results[2].detail, "5.002 V (11..13 V)");
    assert_eq!(res.results[2].measured, Some(5.002));
    assert_eq!(res.results[3].detail, "unknown command, try HELP");
    assert_eq!(runner.sent(), vec!["MEAS:MODE DCV", "BAD"]);
    assert!(clock.now() >= 100.0); // the failing expect waited its 100 ms
    let csv = report_csv(&res.results, &[("board", "17")]);
    assert!(csv.starts_with("\u{FEFF}# board: 17\nline,step,status,detail\n"), "{csv}");
    assert!(csv.contains("3,\"expect 11..13 V within 100ms\",fail,"), "{csv}");
}

#[tokio::test]
async fn run_text_expectations_waits_error_replies_and_abort() {
    let steps = parse("wait 1s\nexpect OPEN within 50ms\nexpect 1..2 within 60ms\nsend ERRREPLY\nnote x").steps;
    let clock = Arc::new(FakeClock::default());
    let ctx = fake_context(Arc::new(FakeRunner::default()), clock.clone(), 20.0, ScriptReading::new("OPEN", None, "Ω"));
    let res = run(&steps, &ctx, |_| {}).await;
    assert_eq!(
        res.results.iter().map(|r| r.status).collect::<Vec<_>>(),
        vec![StepStatus::Done, StepStatus::Pass, StepStatus::Fail, StepStatus::Error]
    );
    assert_eq!(res.results[1].detail, "OPEN (OPEN)");
    assert_eq!(res.results[2].detail, "OPEN (1..2)");
    assert_eq!(res.results[2].measured, None);
    assert_eq!(res.results[3].detail, "out of range");
    assert!(clock.now() >= 1000.0);

    // no readings at all, then an abort
    let aborted = Arc::new(AtomicBool::new(false));
    let (a1, a2) = (aborted.clone(), aborted);
    let quiet = ScriptContext::new(Arc::new(FakeRunner::default()), move |_| {
        a1.store(true, Ordering::SeqCst);
        Box::pin(async { None })
    })
    .with_sleep(|_| Box::pin(async { Ok(()) }))
    .with_clock(|| 0.0)
    .with_abort(move || a2.load(Ordering::SeqCst));
    let r2 = run(&parse("expect 1..2 V\nmode DCV\nnote y").steps, &quiet, |_| {}).await;
    assert_eq!(
        r2.results.iter().map(|r| r.status).collect::<Vec<_>>(),
        vec![StepStatus::Fail, StepStatus::Skipped, StepStatus::Skipped]
    );
    assert_eq!(r2.results[0].detail, "no reading (1..2 V)");
    assert_eq!(r2.results[1].detail, "aborted");
    assert_eq!(r2.failed, 1);
    assert_eq!(fmt(12345.0), "1.2345e+4");
    assert_eq!(fmt(0.0001), "1.0000e-4");
    assert_eq!(fmt(4.9), "4.9");
    assert_eq!(fmt(0.0), "0");
}
