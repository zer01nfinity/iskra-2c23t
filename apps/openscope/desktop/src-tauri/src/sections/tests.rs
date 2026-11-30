// Test scripts: a short script runs against the meter and checks readings
// (incoming inspection of a board: supply rails, resistors, signal path).
//
// The script runs on the session's runtime. Readings come straight from the
// session's broadcast: every `expect` subscribes and waits for the next
// reading, so nothing depends on the window being open. Each finished step
// goes to the UI as a "test-step" event, the end as "test-done". Stop aborts
// the task (dropping a pending wait, sleep or command) and sets the abort flag.
use crate::commands::Res;
use crate::App;
use openscope_core::analysis::test_script::{self, ScriptContext, ScriptReading, ScriptStepResult, StepStatus};
use openscope_core::session::{Session, SessionEvent};
use serde::Deserialize;
use serde_json::{json, Value};
use std::future::Future;
use std::pin::Pin;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::Duration;
use tauri::{AppHandle, Emitter, State};
use tokio::sync::broadcast::error::RecvError;
use tokio::task::JoinHandle;

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
enum Req {
    /// Results so far, the summary, whether a run is going, the script.
    Status,
    /// Errors (with line numbers) and the number of steps.
    Parse {
        script: String,
    },
    /// Saves the script in the settings.
    Save {
        script: String,
    },
    Run {
        script: String,
    },
    Stop,
    /// The CSV report of the last results.
    Report,
}

struct Running {
    task: JoinHandle<()>,
    abort: Arc<AtomicBool>,
}

#[derive(Default)]
struct Tests {
    run_id: u64,
    results: Vec<ScriptStepResult>,
    summary: Option<(usize, usize)>,
    aborted: bool,
    running: Option<Running>,
}

fn shared() -> &'static Mutex<Tests> {
    static T: OnceLock<Mutex<Tests>> = OnceLock::new();
    T.get_or_init(Default::default)
}

fn step_json(r: &ScriptStepResult) -> Value {
    json!({
        "line": r.line,
        "src": r.src,
        "status": r.status.as_str(),
        "detail": r.detail,
        "measured": r.measured,
    })
}

fn counts(results: &[ScriptStepResult]) -> (usize, usize) {
    let passed = results.iter().filter(|r| r.status == StepStatus::Pass).count();
    let failed = results.iter().filter(|r| matches!(r.status, StepStatus::Fail | StepStatus::Error)).count();
    (passed, failed)
}

fn status_json(t: &Tests, script: &str) -> Value {
    json!({
        "runId": t.run_id,
        "running": t.running.is_some(),
        "results": t.results.iter().map(step_json).collect::<Vec<_>>(),
        "summary": t.summary.map(|(p, f)| json!({ "passed": p, "failed": f, "aborted": t.aborted })),
        "script": script,
    })
}

fn parse_json(script: &str) -> Value {
    let parsed = test_script::parse(script);
    json!({
        "errors": parsed.errors.iter().map(|e| json!({ "line": e.line, "msg": e.msg })).collect::<Vec<_>>(),
        "steps": parsed.steps.len(),
    })
}

/// The next reading from the session, waiting at most `ms`.
fn next_reading(session: &Session, ms: f64) -> Pin<Box<dyn Future<Output = Option<ScriptReading>> + Send>> {
    let mut rx = session.subscribe();
    Box::pin(async move {
        let wait = async {
            loop {
                match rx.recv().await {
                    Ok(SessionEvent::Reading(r, _)) => return Some(ScriptReading::from_reading(&r)),
                    Ok(SessionEvent::Lost) | Err(RecvError::Lagged(_)) => continue,
                    Err(RecvError::Closed) => return None,
                }
            }
        };
        tokio::time::timeout(Duration::from_secs_f64(ms.max(1.0) / 1000.0), wait).await.ok().flatten()
    })
}

fn save_script(app: &App, script: &str) {
    let mut s = app.settings.lock().unwrap();
    if s.test_script != script {
        s.test_script = script.to_string();
        s.save();
    }
}

fn stop(handle: &AppHandle) {
    let mut t = shared().lock().unwrap();
    let Some(r) = t.running.take() else { return };
    r.abort.store(true, Ordering::Relaxed);
    r.task.abort();
    t.summary = Some(counts(&t.results));
    t.aborted = true;
    let (passed, failed) = t.summary.unwrap();
    let _ = handle.emit("test-done", json!({ "runId": t.run_id, "passed": passed, "failed": failed, "aborted": true }));
}

fn start(app: &App, handle: &AppHandle, script: &str) -> Res<()> {
    let parsed = test_script::parse(script);
    if let Some(e) = parsed.errors.first() {
        return Err(format!("{}: {}", e.line, e.msg));
    }
    if !app.session.connected() {
        return Err(openscope_core::Error::NotConnected.to_string());
    }
    stop(handle);
    let abort = Arc::new(AtomicBool::new(false));
    let session = app.session.clone();
    let flag = abort.clone();
    let ctx = ScriptContext::new(Arc::new(session.runner()), move |ms| next_reading(&session, ms))
        .with_abort(move || flag.load(Ordering::Relaxed));
    let mut t = shared().lock().unwrap();
    t.run_id += 1;
    t.results.clear();
    t.summary = None;
    t.aborted = false;
    let id = t.run_id;
    let h = handle.clone();
    let task = app.session.spawn(async move {
        let h2 = h.clone();
        let run = test_script::run(&parsed.steps, &ctx, move |r| {
            let mut t = shared().lock().unwrap();
            if t.run_id != id {
                return;
            }
            t.results.push(r.clone());
            let index = t.results.len() - 1;
            let _ = h2.emit("test-step", json!({ "runId": id, "index": index, "step": step_json(r) }));
        })
        .await;
        let mut t = shared().lock().unwrap();
        if t.run_id != id {
            return;
        }
        t.results = run.results.clone();
        t.summary = Some((run.passed, run.failed));
        t.running = None;
        let _ = h.emit(
            "test-done",
            json!({ "runId": id, "passed": run.passed, "failed": run.failed, "aborted": false,
                    "results": run.results.iter().map(step_json).collect::<Vec<_>>() }),
        );
    });
    t.running = Some(Running { task, abort });
    Ok(())
}

/// The current UTC time as ISO 8601 ("2026-11-30T12:34:56Z").
fn iso_now() -> String {
    let secs = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs()) as i64;
    let (days, rem) = (secs.div_euclid(86_400), secs.rem_euclid(86_400));
    // civil-from-days (Howard Hinnant)
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    let y = yoe + era * 400 + i64::from(m <= 2);
    format!("{y:04}-{m:02}-{d:02}T{:02}:{:02}:{:02}Z", rem / 3600, rem % 3600 / 60, rem % 60)
}

#[tauri::command]
pub async fn tests(app: State<'_, Arc<App>>, handle: AppHandle, req: Value) -> Res<Value> {
    let req: Req = serde_json::from_value(req).map_err(|e| e.to_string())?;
    match req {
        Req::Status => {}
        Req::Parse { script } => return Ok(parse_json(&script)),
        Req::Save { script } => save_script(&app, &script),
        Req::Run { script } => {
            save_script(&app, &script);
            start(&app, &handle, &script)?;
        }
        Req::Stop => stop(&handle),
        Req::Report => {
            let device = app.session.state().idn.map(|i| i.version).unwrap_or_default();
            let date = iso_now();
            let t = shared().lock().unwrap();
            let csv = test_script::report_csv(&t.results, &[("device", &device), ("date", &date)]);
            return Ok(json!({ "csv": csv, "name": "test-report.csv" }));
        }
    }
    let script = app.settings().test_script;
    Ok(status_json(&shared().lock().unwrap(), &script))
}
