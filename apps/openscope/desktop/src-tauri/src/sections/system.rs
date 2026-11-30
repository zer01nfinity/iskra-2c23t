// System: the meter (connect / disconnect), its data logger, firmware updates
// through the flasher (system/firmware.rs), and the local servers (HTTP API,
// SCPI, MQTT).
//
// The servers live for the whole run: `init` creates them at launch and
// starts the ones the saved settings enable; a task on the session's runtime
// forwards every reading to the API's SSE stream and to MQTT (with the
// retained device status when it changes).
mod firmware;

use crate::commands::Res;
use crate::App;
use openscope_core::servers::{
    forward_readings, ApiEndpoint, DeviceAccess, LocalApiServer, MqttConfig, MqttPublisher, MqttState, ScpiServer,
};
use openscope_core::session::LogAction;
use serde::Deserialize;
use serde_json::{json, Value};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::Instant;
use tauri::{AppHandle, Emitter, State};

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
enum Req {
    /// Servers and firmware state.
    Status,
    Connect,
    Disconnect,
    /// The meter's logger: "status" | "start" | "stop".
    Log {
        action: String,
        #[serde(default)]
        interval: i64,
    },
    /// Start / stop with the saved settings (port, options).
    ApiStart,
    ApiStop,
    ScpiStart,
    ScpiStop,
    /// `password` stays in memory for this run only.
    MqttStart {
        #[serde(default)]
        password: Option<String>,
    },
    MqttStop,
    /// Opens the file dialog and checks the picked image.
    FwPick,
    /// Checks an image by path.
    FwCheck {
        path: String,
    },
    FwFlash,
    FwCancel,
    /// Forgets a finished job.
    FwClose,
}

/// The local servers and the task that feeds them readings.
struct Servers {
    api: Arc<LocalApiServer>,
    scpi: Arc<ScpiServer>,
    mqtt: Arc<MqttPublisher>,
    /// Minimum seconds between MQTT reading publishes, as f64 bits.
    mqtt_interval: Arc<AtomicU64>,
    api_info: Mutex<Option<ApiEndpoint>>,
    scpi_info: Mutex<Option<(String, u16)>>,
    /// The MQTT password: kept in memory for this run only, never written to disk.
    mqtt_password: Mutex<String>,
}

static SERVERS: OnceLock<Servers> = OnceLock::new();

fn servers() -> Res<&'static Servers> {
    SERVERS.get().ok_or_else(|| "servers not ready".to_string())
}

/// At launch: creates the servers and starts the ones the settings enable.
pub fn init(handle: &AppHandle, app: &Arc<App>) {
    let session = &app.session;
    let settings = app.settings();
    let device = DeviceAccess::from_session(session);
    let api = Arc::new(LocalApiServer::new(device.clone()));
    let scpi = Arc::new(ScpiServer::with_runner(device.runner.clone()));
    let mqtt = Arc::new(MqttPublisher::new(session.runtime().clone()));
    let mqtt_interval = Arc::new(AtomicU64::new(settings.mqtt_interval_s.max(0.0).to_bits()));
    {
        let _rt = session.runtime().enter();
        let (api, mqtt, interval, s) = (api.clone(), mqtt.clone(), mqtt_interval.clone(), session.clone());
        let last_sent: Mutex<Option<Instant>> = Mutex::new(None);
        let last_status = Mutex::new(String::new());
        // runs for the whole app (dropping the handle detaches the task)
        let _forever = forward_readings(session.subscribe(), move |r, t| {
            if api.is_running() {
                api.broadcast_reading(r, t);
            }
            if mqtt.status().state != MqttState::On {
                return;
            }
            let every = f64::from_bits(interval.load(Ordering::Relaxed));
            let mut last = last_sent.lock().unwrap();
            if last.is_none_or(|l| l.elapsed().as_secs_f64() >= every) && mqtt.reading_at(r, t) {
                *last = Some(Instant::now());
            }
            // the retained status, when connection, screen or battery changed
            let snap = s.snapshot();
            let key =
                format!("{} {} {}", snap.connected, snap.screen, snap.system.as_ref().map_or(-1, |x| x.battery_pct));
            let mut prev = last_status.lock().unwrap();
            if *prev != key && mqtt.device_status(&snap) {
                *prev = key;
            }
        });
    }
    let h = handle.clone();
    mqtt.set_on_change(Some(Arc::new(move |_| {
        let _ = h.emit("system-changed", ());
    })));
    let _ = SERVERS.set(Servers {
        api,
        scpi,
        mqtt,
        mqtt_interval,
        api_info: Mutex::new(None),
        scpi_info: Mutex::new(None),
        mqtt_password: Mutex::new(String::new()),
    });

    let (app, h) = (app.clone(), handle.clone());
    tauri::async_runtime::spawn(async move {
        if settings.api_enabled {
            let _ = start_api(&app, false).await;
        }
        if settings.scpi_enabled {
            let _ = start_scpi(&app, false).await;
        }
        // a broker that needs a password waits for it (the password is not saved)
        if settings.mqtt_enabled && settings.mqtt_user.is_empty() {
            let _ = start_mqtt(&app, false);
        }
        let _ = h.emit("system-changed", ());
    });
}

fn set_enabled(app: &App, f: impl FnOnce(&mut crate::settings::Settings)) {
    let mut s = app.settings.lock().unwrap();
    f(&mut s);
    s.save();
}

/// `by_user`: a failed start switches the setting off (at launch it stays).
async fn start_api(app: &App, by_user: bool) -> Res<()> {
    let s = servers()?;
    let set = app.settings();
    match s.api.start(set.api_port, set.api_allow_control).await {
        Ok(ep) => {
            *s.api_info.lock().unwrap() = Some(ep);
            if by_user {
                set_enabled(app, |x| x.api_enabled = true);
            }
            Ok(())
        }
        Err(e) => {
            if by_user {
                set_enabled(app, |x| x.api_enabled = false);
            }
            Err(e.to_string())
        }
    }
}

async fn start_scpi(app: &App, by_user: bool) -> Res<()> {
    let s = servers()?;
    let set = app.settings();
    match s.scpi.start(set.scpi_port, set.scpi_network).await {
        Ok(info) => {
            *s.scpi_info.lock().unwrap() = Some(info);
            if by_user {
                set_enabled(app, |x| x.scpi_enabled = true);
            }
            Ok(())
        }
        Err(e) => {
            if by_user {
                set_enabled(app, |x| x.scpi_enabled = false);
            }
            Err(e.to_string())
        }
    }
}

fn start_mqtt(app: &App, by_user: bool) -> Res<()> {
    let s = servers()?;
    let set = app.settings();
    s.mqtt_interval.store(set.mqtt_interval_s.max(0.0).to_bits(), Ordering::Relaxed);
    let mut config = MqttConfig::new(&set.mqtt_host);
    config.port = Some(set.mqtt_port);
    config.tls = set.mqtt_tls;
    config.prefix = set.mqtt_prefix.clone();
    config.username = set.mqtt_user.clone();
    config.password = s.mqtt_password.lock().unwrap().clone();
    match s.mqtt.start(&config) {
        Ok(_) => {
            // the retained status goes out on connect
            s.mqtt.device_status(&app.session.snapshot());
            if by_user {
                set_enabled(app, |x| x.mqtt_enabled = true);
            }
            Ok(())
        }
        Err(e) => {
            if by_user {
                set_enabled(app, |x| x.mqtt_enabled = false);
            }
            Err(e.to_string())
        }
    }
}

fn mqtt_state(s: MqttState) -> &'static str {
    match s {
        MqttState::Off => "off",
        MqttState::Connecting => "connecting",
        MqttState::On => "on",
        MqttState::Waiting => "waiting",
    }
}

fn status_json() -> Value {
    let Some(s) = SERVERS.get() else { return Value::Null };
    let api = s.api_info.lock().unwrap().clone();
    let scpi = s.scpi_info.lock().unwrap().clone();
    let m = s.mqtt.status();
    let st = s.api.status();
    json!({
        "api": api.map(|a| json!({ "url": a.url, "port": a.port, "token": a.token, "clients": st.clients })),
        "scpi": scpi.map(|(host, port)| json!({ "host": host, "port": port, "clients": s.scpi.client_count() })),
        "mqtt": { "state": mqtt_state(m.state), "broker": m.broker, "sent": m.sent, "error": m.error },
        "hasPassword": !s.mqtt_password.lock().unwrap().is_empty(),
        "firmware": firmware::status(),
    })
}

#[tauri::command]
pub async fn system(app: State<'_, Arc<App>>, handle: AppHandle, req: Value) -> Res<Value> {
    let req: Req = serde_json::from_value(req).map_err(|e| e.to_string())?;
    let session = &app.session;
    match req {
        Req::Status => {}
        Req::Connect => {
            session.start_watching();
            if !session.connect().await {
                return Err(session.state().last_error.unwrap_or_else(|| "Meter not found".into()));
            }
        }
        Req::Disconnect => session.disconnect().await,
        Req::Log { action, interval } => {
            let action = match action.as_str() {
                "start" => LogAction::Start(interval.clamp(1, 3600)),
                "stop" => LogAction::Stop,
                _ => LogAction::Status,
            };
            let log = session.device_log(action).await.map_err(|e| e.to_string())?;
            return Ok(json!({ "log": log }));
        }
        Req::ApiStart => start_api(&app, true).await?,
        Req::ApiStop => {
            let s = servers()?;
            s.api.stop();
            *s.api_info.lock().unwrap() = None;
            set_enabled(&app, |x| x.api_enabled = false);
        }
        Req::ScpiStart => start_scpi(&app, true).await?,
        Req::ScpiStop => {
            let s = servers()?;
            s.scpi.stop();
            *s.scpi_info.lock().unwrap() = None;
            set_enabled(&app, |x| x.scpi_enabled = false);
        }
        Req::MqttStart { password } => {
            if let Some(p) = password {
                *servers()?.mqtt_password.lock().unwrap() = p;
            }
            start_mqtt(&app, true)?;
        }
        Req::MqttStop => {
            servers()?.mqtt.stop();
            set_enabled(&app, |x| x.mqtt_enabled = false);
        }
        Req::FwPick => firmware::pick(&handle).await?,
        Req::FwCheck { path } => firmware::check(std::path::PathBuf::from(path))?,
        Req::FwFlash => firmware::start(&app, &handle)?,
        Req::FwCancel => firmware::cancel(),
        Req::FwClose => firmware::close(),
    }
    Ok(status_json())
}
