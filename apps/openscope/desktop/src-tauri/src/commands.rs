// Commands shared by the whole UI: state, raw commands, settings, windows,
// saving files, and the multimeter tools (history, statistics, recorder,
// alarm, battery test). Errors come back as their display text.
use crate::tray;
use crate::view::{ReadingView, StateView};
use crate::App;
use base64::Engine;
use openscope_core::analysis::battery_test::{BatteryEnd, BatteryMode, BatteryTest};
use openscope_core::analysis::recorder::Recorder;
use openscope_core::analysis::statistics::{allan_deviation, median_step, Drift, Histogram};
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::SortState;
use openscope_core::session::LogAction;
use openscope_core::snapshot::unix_ms;
use serde::Deserialize;
use serde_json::{json, Value};
use std::sync::Arc;
use std::time::SystemTime;
use tauri::{AppHandle, Manager, Runtime, State};
use tauri_plugin_dialog::DialogExt;

pub type Res<T> = Result<T, String>;

fn err(e: impl std::fmt::Display) -> String {
    e.to_string()
}

#[tauri::command]
pub fn get_state(app: State<'_, Arc<App>>) -> StateView {
    StateView::from(&app.session.state())
}

#[tauri::command]
pub fn get_reading(app: State<'_, Arc<App>>) -> Option<ReadingView> {
    app.last_reading.lock().unwrap().clone()
}

/// One protocol command; the reply, or the meter's ERR text.
#[tauri::command]
pub async fn send(app: State<'_, Arc<App>>, command: String) -> Res<String> {
    app.session.send(&command).await.map_err(err)
}

#[tauri::command]
pub fn set_demo(app: State<'_, Arc<App>>, on: bool) {
    let mut s = app.settings.lock().unwrap();
    s.demo = on;
    s.save();
    app.session.set_demo(on);
}

#[tauri::command]
pub async fn reconnect(app: State<'_, Arc<App>>, connect: bool) -> Res<()> {
    if connect {
        app.session.start_watching();
        app.session.connect().await;
    } else {
        app.session.stop_watching();
        app.session.disconnect().await;
    }
    Ok(())
}

#[tauri::command]
pub fn get_settings(app: State<'_, Arc<App>>) -> Value {
    serde_json::to_value(app.settings()).unwrap_or(Value::Null)
}

/// Merges `patch` (any subset of the settings) and saves.
#[tauri::command]
pub fn set_settings(app: State<'_, Arc<App>>, patch: Value) -> Res<Value> {
    let mut s = app.settings.lock().unwrap();
    let mut v = serde_json::to_value(&*s).map_err(err)?;
    if let (Value::Object(base), Value::Object(p)) = (&mut v, patch) {
        base.extend(p);
    }
    *s = serde_json::from_value(v.clone()).map_err(err)?;
    crate::i18n::set_lang(&s.lang);
    s.save();
    Ok(v)
}

pub fn open_main<R: Runtime>(app: &AppHandle<R>) {
    if let Some(w) = app.get_webview_window(tray::MAIN) {
        let _ = w.show();
        let _ = w.unminimize();
        let _ = w.set_focus();
    }
}

#[tauri::command]
pub fn show_main(app: AppHandle) {
    if let Some(w) = app.get_webview_window(tray::WIDGET) {
        let _ = w.hide();
    }
    open_main(&app);
}

#[tauri::command]
pub fn quit(app: AppHandle) {
    app.exit(0);
}

/// Generator, the meter's data logger and the scope RUN state.
#[tauri::command]
pub async fn device_state(app: State<'_, Arc<App>>) -> Res<Value> {
    let s = &app.session;
    let st = s.state();
    if !st.connected() {
        return Ok(json!({ "gen": null, "log": null, "scopeRunning": null }));
    }
    let gen = s.gen().await.ok().flatten();
    let log = if st.caps.u8 { s.device_log(LogAction::Status).await.ok().flatten() } else { None };
    let run =
        if st.screen == "SCOPE" { Some(s.send(cmd::SCOPE_RUN_QUERY).await.is_ok_and(|r| r == "1")) } else { None };
    Ok(json!({ "gen": gen, "log": log, "scopeRunning": run }))
}

/// Saves text or base64 bytes through the system's save dialog; returns the
/// file name, or null when cancelled.
#[tauri::command]
pub async fn save_file(
    app: AppHandle,
    name: String,
    content: String,
    base64: bool,
    filter: Option<String>,
) -> Res<Option<String>> {
    let data = if base64 {
        base64::engine::general_purpose::STANDARD.decode(content).map_err(err)?
    } else {
        content.into_bytes()
    };
    let mut dialog = app.dialog().file().set_file_name(&name);
    if let Some(ext) = filter {
        dialog = dialog.add_filter(ext.to_uppercase(), &[ext.as_str()]);
    }
    let Some(path) = tauri::async_runtime::spawn_blocking(move || dialog.blocking_save_file()).await.map_err(err)?
    else {
        return Ok(None);
    };
    let path = path.into_path().map_err(err)?;
    std::fs::write(&path, data).map_err(err)?;
    Ok(path.file_name().map(|n| n.to_string_lossy().to_string()))
}

/// The trend: times (ms since 1970) and values of the last `window_s` seconds.
#[tauri::command]
pub fn dmm_history(app: State<'_, Arc<App>>, window_s: f64) -> Value {
    let tools = app.tools.lock().unwrap();
    let w = tools.window(window_s);
    let base = w.last().map(|s| s.base.clone()).unwrap_or_default();
    json!({
        "t": w.iter().map(|s| s.t).collect::<Vec<_>>(),
        "v": w.iter().map(|s| s.v).collect::<Vec<_>>(),
        "base": base,
    })
}

/// Histogram or Allan deviation of the whole history.
#[tauri::command]
pub fn dmm_stats(app: State<'_, Arc<App>>, kind: String) -> Value {
    let tools = app.tools.lock().unwrap();
    let w = tools.window(0.0);
    let base = w.last().map(|s| s.base.clone()).unwrap_or_default();
    let values: Vec<f64> = w.iter().map(|s| s.v).collect();
    if kind == "histogram" {
        return match Histogram::new(&values, 0) {
            Some(h) => json!({
                "base": base, "min": h.min, "width": h.width, "counts": h.counts,
                "n": h.n, "mean": h.mean, "std": h.std,
            }),
            None => Value::Null,
        };
    }
    let times: Vec<f64> = w.iter().map(|s| s.t / 1000.0).collect();
    let tau0 = median_step(&times).unwrap_or(1.0);
    let pts = allan_deviation(&values, tau0, 3);
    if pts.is_empty() {
        return Value::Null;
    }
    json!({
        "base": base,
        "tau0": tau0,
        "tau": pts.iter().map(|p| p.tau).collect::<Vec<_>>(),
        "adev": pts.iter().map(|p| p.adev).collect::<Vec<_>>(),
        "driftPerHour": Drift::new(&times, &values).map(|d| d.per_hour),
    })
}

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
pub enum DmmTool {
    Status,
    RecorderToggle,
    RecorderMark { text: String },
    RecorderClear,
    RecorderCsv,
    Alarm { enabled: bool, low: String, high: String },
    BatteryStart { current: bool, load: f64, cutoff: f64 },
    BatteryStop,
    BatteryCsv,
    Sort,
    Tolerance { value: String },
}

fn now_ms() -> f64 {
    unix_ms(SystemTime::now()) as f64
}

fn tools_status(app: &App) -> Value {
    let t = app.tools.lock().unwrap();
    let r = &t.recorder;
    let b = &t.battery;
    let a = t.alarm.config();
    json!({
        "recorder": { "active": r.active(), "count": r.count(), "duration": BatteryTest::hms(r.duration_s() as f64) },
        "alarm": { "enabled": a.enabled, "state": t.alarm.state().as_str(), "low": a.low, "high": a.high },
        "battery": {
            "active": b.active(),
            "started": b.start().is_some(),
            "rows": b.rows().len(),
            "mAh": b.m_ah(),
            "wh": b.wh(),
            "volts": b.last().map(|l| l.volts),
            "amps": b.last().map(|l| l.amps),
            "elapsed": BatteryTest::hms(b.elapsed_s(now_ms())),
            "cutoff": b.done() == Some(BatteryEnd::Cutoff),
        },
    })
}

/// The multimeter tools; every op answers with the tools' status (or a CSV /
/// the sorting state).
#[tauri::command]
pub async fn dmm_tool(app: State<'_, Arc<App>>, req: DmmTool) -> Res<Value> {
    match req {
        DmmTool::Status => {}
        DmmTool::RecorderToggle => app.tools.lock().unwrap().recorder.toggle(now_ms()),
        DmmTool::RecorderMark { text } => {
            app.tools.lock().unwrap().recorder.mark(&text);
        }
        DmmTool::RecorderClear => app.tools.lock().unwrap().recorder.clear(now_ms()),
        DmmTool::RecorderCsv => {
            let t = app.tools.lock().unwrap();
            let name = format!("openscope-{}.csv", Recorder::file_stamp(SystemTime::now()));
            return Ok(json!({ "csv": t.recorder.csv(), "name": name }));
        }
        DmmTool::Alarm { enabled, low, high } => {
            use openscope_core::analysis::alarm::parse_si;
            let base = app.session.state().reading.map(|r| r.base_unit()).unwrap_or_default();
            app.tools.lock().unwrap().alarm.configure(|c| {
                c.enabled = enabled;
                c.low = parse_si(Some(&low));
                c.high = parse_si(Some(&high));
                c.base = base;
            });
        }
        DmmTool::BatteryStart { current, load, cutoff } => {
            let mut t = app.tools.lock().unwrap();
            t.battery.configure_with(|c| {
                c.mode = if current { BatteryMode::Current } else { BatteryMode::Load };
                c.load_ohm = load;
                c.cutoff_v = cutoff;
            });
            t.battery.begin(now_ms()).map_err(err)?;
        }
        DmmTool::BatteryStop => app.tools.lock().unwrap().battery.stop(BatteryEnd::Stopped),
        DmmTool::BatteryCsv => {
            return Ok(json!({ "csv": app.tools.lock().unwrap().battery.csv(), "name": "battery.csv" }))
        }
        DmmTool::Sort | DmmTool::Tolerance { .. } => {
            let s = &app.session;
            if let DmmTool::Tolerance { value } = req {
                s.send(&cmd::tolerance(&value)).await.map_err(err)?;
            }
            let sort = s.send(cmd::TOLERANCE_QUERY).await.ok().and_then(|t| SortState::parse(&t));
            let e = s.send(cmd::ESERIES).await.unwrap_or_else(|_| "NONE".into());
            let b = s.send(cmd::BREAKS).await.unwrap_or_else(|_| "NONE".into());
            return Ok(json!({
                "tolerance": sort.as_ref().map(|s| s.tolerance.clone()),
                "deviation": sort.as_ref().and_then(|s| s.deviation.clone()),
                "verdict": sort.map(|s| s.verdict).unwrap_or_else(|| "NONE".into()),
                "eseries": if e == "NONE" { String::new() } else { e.replace('=', " ") },
                "breaks": if b == "NONE" { String::new() } else { b },
            }));
        }
    }
    Ok(tools_status(&app))
}
