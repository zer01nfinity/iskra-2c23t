// Firmware update: pick an image, check it, then flash on a background thread
// with openscope-flash. A connected meter with the BOOTLOADER command restarts
// into its bootloader by itself; the raw write runs elevated after the OS's
// administrator prompt. Never copies the file to the drive.
//
// Progress goes to the UI as "flash-stage" events carrying the whole firmware
// state (the same JSON as `status()`). OPENSCOPE_FLASH_DRY_RUN=1 plans the
// write without writing and leaves a connected meter alone.
use crate::commands::Res;
use crate::App;
use openscope_flash::{FirmwareInfo, FlashOptions, Stage};
use serde_json::{json, Value};
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::Duration;
use tauri::{AppHandle, Emitter};
use tauri_plugin_dialog::DialogExt;

struct Picked {
    path: PathBuf,
    file: String,
    info: FirmwareInfo,
}

struct Job {
    stage: Option<Stage>,
    /// What happens before the flasher runs: "restarting", or an error text.
    note: Option<String>,
    /// Ok(report text) or Err(error text) once finished.
    result: Option<Result<String, String>>,
    cancel: Arc<AtomicBool>,
    dry_run: bool,
}

#[derive(Default)]
struct Firmware {
    picked: Option<Picked>,
    job: Option<Job>,
}

fn fw() -> &'static Mutex<Firmware> {
    static F: OnceLock<Mutex<Firmware>> = OnceLock::new();
    F.get_or_init(Default::default)
}

fn stage_json(s: &Stage) -> Value {
    match s {
        Stage::CheckingImage => json!({ "kind": "checking" }),
        Stage::WaitingForBootloader { remaining_s } => {
            json!({ "kind": "waitingBootloader", "remainingS": remaining_s })
        }
        Stage::BootloaderFound(v) => json!({ "kind": "found", "device": v.device, "size": v.size }),
        Stage::Authorizing => json!({ "kind": "authorizing" }),
        Stage::Writing { done, total } => json!({ "kind": "writing", "done": done, "total": total }),
        Stage::WaitingForMeter => json!({ "kind": "waitingMeter" }),
        Stage::Finished => json!({ "kind": "finished" }),
    }
}

fn state_json(f: &Firmware) -> Value {
    json!({
        "picked": f.picked.as_ref().map(|p| json!({
            "path": p.path.to_string_lossy(),
            "file": p.file,
            "version": p.info.version,
            "hw": p.info.hw,
            "base": p.info.base,
            "size": p.info.size,
        })),
        "job": f.job.as_ref().map(|j| json!({
            "stage": j.stage.as_ref().map(stage_json),
            "note": j.note,
            "busy": j.result.is_none(),
            "dryRun": j.dry_run,
            "result": j.result.as_ref().map(|r| match r {
                Ok(text) => json!({ "ok": true, "text": text }),
                Err(text) => json!({ "ok": false, "text": text }),
            }),
        })),
    })
}

pub fn status() -> Value {
    state_json(&fw().lock().unwrap())
}

fn busy(f: &Firmware) -> bool {
    f.job.as_ref().is_some_and(|j| j.result.is_none())
}

pub fn check(path: PathBuf) -> Res<()> {
    let mut f = fw().lock().unwrap();
    if busy(&f) {
        return Err("busy".into());
    }
    f.job = None;
    match openscope_flash::check_image(&path) {
        Ok((_, info)) => {
            let file = path.file_name().map(|n| n.to_string_lossy().into_owned()).unwrap_or_default();
            f.picked = Some(Picked { path, file, info });
            Ok(())
        }
        Err(e) => {
            f.picked = None;
            Err(e.to_string())
        }
    }
}

pub async fn pick(handle: &AppHandle) -> Res<()> {
    let dialog = handle.dialog().file().add_filter("BIN", &["bin"]);
    let picked =
        tauri::async_runtime::spawn_blocking(move || dialog.blocking_pick_file()).await.map_err(|e| e.to_string())?;
    let Some(path) = picked else { return Ok(()) };
    check(path.into_path().map_err(|e| e.to_string())?)
}

pub fn cancel() {
    if let Some(j) = &fw().lock().unwrap().job {
        j.cancel.store(true, Ordering::Relaxed);
    }
}

pub fn close() {
    let mut f = fw().lock().unwrap();
    if !busy(&f) {
        f.job = None;
    }
}

fn update(handle: &AppHandle, change: impl FnOnce(&mut Job)) {
    let mut f = fw().lock().unwrap();
    if let Some(j) = f.job.as_mut() {
        change(j);
    }
    let _ = handle.emit("flash-stage", state_json(&f));
}

/// Starts flashing the picked image on a thread.
pub fn start(app: &App, handle: &AppHandle) -> Res<()> {
    let dry_run = std::env::var_os("OPENSCOPE_FLASH_DRY_RUN").is_some_and(|v| v == "1");
    let cancel = Arc::new(AtomicBool::new(false));
    let path = {
        let mut f = fw().lock().unwrap();
        if busy(&f) {
            return Err("busy".into());
        }
        let Some(p) = &f.picked else { return Err("no image".into()) };
        let path = p.path.clone();
        f.job = Some(Job { stage: None, note: None, result: None, cancel: cancel.clone(), dry_run });
        path
    };
    let mut opts = FlashOptions { dry_run, cancel: Some(cancel), ..Default::default() };
    if dry_run {
        opts.bootloader_timeout = Duration::from_secs(10);
    }
    let session = app.session.clone();
    let st = session.state();
    let (connected, demo, bootloader) = (st.connected(), st.demo, st.caps.bootloader);
    let handle = handle.clone();
    std::thread::spawn(move || {
        // the session must not grab the meter while it restarts and flashes
        session.stop_watching();
        if connected && !demo && !dry_run {
            if bootloader {
                update(&handle, |j| j.note = Some("restarting".into()));
                if let Err(e) = session.runtime().block_on(session.enter_bootloader()) {
                    update(&handle, |j| j.note = Some(e.to_string()));
                }
            } else {
                // older firmware: the user starts the bootloader by hand
                session.runtime().block_on(session.disconnect());
            }
        }
        let result = openscope_flash::flash(&path, opts, |stage| {
            update(&handle, |j| {
                j.note = None;
                j.stage = Some(stage);
            });
        });
        session.start_watching();
        update(&handle, |j| j.result = Some(result.map(|r| r.to_string()).map_err(|e| e.to_string())));
    });
    Ok(())
}
