// The generator section: waveform / frequency / amplitude / duty, the
// output, the servo tester and the arbitrary-waveform upload (LTspice PWL or
// CSV -> ARB:LOAD on firmware u9). The UI keeps the file text; parsing and
// resampling are cheap, so every op that needs the waveform gets it again.
use crate::commands::Res;
use crate::App;
use openscope_core::analysis::pwl::{self, PwlPoint};
use openscope_core::analysis::servo;
use openscope_core::protocol::commands as cmd;
use serde::Deserialize;
use serde_json::{json, Value};
use std::sync::Arc;
use tauri::{AppHandle, Emitter, State};
use tauri_plugin_dialog::DialogExt;

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
enum Op {
    /// GEN:WAVE, GEN:FREQ, GEN:AMP, GEN:DUTY in order; stops at the first
    /// error. Apply, Output and Upload answer with {gen}.
    Apply {
        wave: String,
        freq: f64,
        amp: f64,
        duty: f64,
    },
    Output {
        on: bool,
    },
    /// The servo settings for a pulse; with `apply`, also sent to the meter.
    Servo {
        pulse: f64,
        apply: bool,
    },
    /// The system's open dialog; the chosen file's name and text, or null.
    Pick,
    /// A PWL / CSV file -> the resampled ARB bytes and the period.
    Arb {
        name: String,
        text: String,
        n: usize,
    },
    /// Uploads the waveform ("arb-progress" events, 0..1); returns the saved name.
    Upload {
        name: String,
        text: String,
        n: usize,
        save: bool,
        freq_from_file: bool,
    },
}

fn parse(name: &str, text: &str) -> Res<Vec<PwlPoint>> {
    let csv = name.to_lowercase().ends_with(".csv");
    if csv { pwl::from_csv(text) } else { pwl::from_pwl(text) }.map_err(|e| e.to_string())
}

fn arb_bytes(points: &[PwlPoint], n: usize) -> Vec<u8> {
    pwl::to_arb_bytes(&pwl::resample(points, n)).bytes
}

async fn run_all(app: &App, commands: &[String]) -> Res<()> {
    for c in commands {
        app.session.send(c).await.map_err(|e| e.to_string())?;
    }
    Ok(())
}

/// The generator state after a change, for the UI to show at once.
async fn gen_state(app: &App) -> Value {
    json!({ "gen": app.session.gen().await.ok().flatten() })
}

#[tauri::command]
pub async fn generator(handle: AppHandle, app: State<'_, Arc<App>>, req: Value) -> Res<Value> {
    let op: Op = serde_json::from_value(req).map_err(|e| e.to_string())?;
    match op {
        Op::Apply { wave, freq, amp, duty } => {
            if !(1.0..=2_000_000.0).contains(&freq) {
                return Err("1 Hz … 2 MHz".into());
            }
            let c = [cmd::gen_wave(&wave), cmd::gen_freq(freq), cmd::gen_amp(amp), cmd::gen_duty(duty)];
            run_all(&app, &c).await?;
            Ok(gen_state(&app).await)
        }
        Op::Output { on } => {
            app.session.send(&cmd::gen_out(on)).await.map_err(|e| e.to_string())?;
            Ok(gen_state(&app).await)
        }
        Op::Servo { pulse, apply } => {
            let Some(s) = servo::settings(pulse) else { return Ok(Value::Null) };
            if apply {
                let c = [cmd::gen_wave("SQUARE"), cmd::gen_freq(s.freq_hz as f64), cmd::gen_duty(s.duty as f64)];
                run_all(&app, &c).await?;
            }
            Ok(json!({ "freqHz": s.freq_hz, "duty": s.duty, "pulseMs": s.pulse_ms, "errorUs": s.error_us }))
        }
        Op::Pick => {
            let dialog = handle.dialog().file().add_filter("PWL / CSV", &["pwl", "csv", "txt"]);
            let picked = tauri::async_runtime::spawn_blocking(move || dialog.blocking_pick_file())
                .await
                .map_err(|e| e.to_string())?;
            let Some(path) = picked else { return Ok(Value::Null) };
            let path = path.into_path().map_err(|e| e.to_string())?;
            let text = std::fs::read_to_string(&path).map_err(|e| e.to_string())?;
            let name = path.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default();
            Ok(json!({ "name": name, "text": text }))
        }
        Op::Arb { name, text, n } => {
            let points = parse(&name, &text)?;
            Ok(json!({
                "bytes": arb_bytes(&points, n),
                "points": points.len(),
                "period": pwl::period_of(&points),
            }))
        }
        Op::Upload { name, text, n, save, freq_from_file } => {
            let points = parse(&name, &text)?;
            let bytes = arb_bytes(&points, n);
            let h = handle.clone();
            let progress = move |p: f64| {
                let _ = h.emit("arb-progress", p);
            };
            let saved = app.session.upload_arb(&bytes, save, Some(&progress)).await.map_err(|e| e.to_string())?;
            if freq_from_file {
                if let Some(period) = pwl::period_of(&points).filter(|p| *p > 0.0) {
                    let hz = (1.0 / period).clamp(1.0, 2_000_000.0);
                    app.session.send(&cmd::gen_freq(hz)).await.map_err(|e| e.to_string())?;
                }
            }
            let mut out = gen_state(&app).await;
            out["saved"] = json!(saved);
            Ok(out)
        }
    }
}
