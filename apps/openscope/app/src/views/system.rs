// System: the meter (firmware, battery, load), its data logger, firmware
// updates through the flasher, and the local servers (HTTP API, SCPI, MQTT).
//
// The servers live for the whole run (created by `init` at launch, which also
// starts the ones the saved settings enable); a task on the session's runtime
// forwards every reading to the API's SSE stream and to MQTT.
#[path = "system_flash.rs"]
mod firmware;

use crate::model::Model;
use crate::theme::{self, panel, panel_with};
use crate::{i18n, l};
use eframe::egui::{self, RichText};
use openscope_core::protocol::units;
use openscope_core::servers::{
    forward_readings, ApiEndpoint, DeviceAccess, LocalApiServer, MqttConfig, MqttPublisher,
    MqttState, MqttStatus, ScpiServer,
};
use openscope_core::session::{LogAction, Session};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::task::JoinHandle;

/// The local servers and the task that feeds them readings.
struct Servers {
    api: Arc<LocalApiServer>,
    scpi: Arc<ScpiServer>,
    mqtt: Arc<MqttPublisher>,
    /// Minimum seconds between MQTT reading publishes, as f64 bits.
    mqtt_interval: Arc<AtomicU64>,
    forward: JoinHandle<()>,
}

impl Drop for Servers {
    fn drop(&mut self) {
        self.forward.abort();
    }
}

/// What the section keeps between frames (stored in `Model`).
pub struct SystemState {
    servers: Option<Servers>,
    api_info: Option<ApiEndpoint>,
    scpi_info: Option<(String, u16)>,
    /// A start is in flight (the switch waits for it).
    api_busy: bool,
    scpi_busy: bool,
    /// The MQTT password: kept in memory for this run only, never written to disk.
    mqtt_password: String,
    log_interval: i64,
    log_polled: Option<Instant>,
    log_busy: bool,
    firmware: firmware::FirmwareState,
}

impl Default for SystemState {
    fn default() -> Self {
        SystemState {
            servers: None,
            api_info: None,
            scpi_info: None,
            api_busy: false,
            scpi_busy: false,
            mqtt_password: String::new(),
            log_interval: 1,
            log_polled: None,
            log_busy: false,
            firmware: Default::default(),
        }
    }
}

fn create_servers(session: &Session, interval_s: f64) -> Servers {
    let device = DeviceAccess::from_session(session);
    let api = Arc::new(LocalApiServer::new(device.clone()));
    let scpi = Arc::new(ScpiServer::with_runner(device.runner.clone()));
    let mqtt = Arc::new(MqttPublisher::new(session.runtime().clone()));
    let mqtt_interval = Arc::new(AtomicU64::new(interval_s.to_bits()));
    let forward = {
        let _rt = session.runtime().enter();
        let (api, mqtt, interval, s) = (
            api.clone(),
            mqtt.clone(),
            mqtt_interval.clone(),
            session.clone(),
        );
        let last_sent: Mutex<Option<Instant>> = Mutex::new(None);
        let last_status = Mutex::new(String::new());
        forward_readings(session.subscribe(), move |r, t| {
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
            let key = format!(
                "{} {} {}",
                snap.connected,
                snap.screen,
                snap.system.as_ref().map_or(-1, |x| x.battery_pct)
            );
            let mut prev = last_status.lock().unwrap();
            if *prev != key && mqtt.device_status(&snap) {
                *prev = key;
            }
        })
    };
    Servers {
        api,
        scpi,
        mqtt,
        mqtt_interval,
        forward,
    }
}

fn ensure_servers(model: &mut Model) {
    if model.system.servers.is_none() {
        let servers = create_servers(&model.session, model.settings.mqtt_interval_s);
        let ctx = model.ctx.clone();
        servers
            .mqtt
            .set_on_change(Some(Arc::new(move |_| ctx.request_repaint())));
        model.system.servers = Some(servers);
    }
}

/// At launch: creates the servers and starts the ones the settings enable.
pub fn init(model: &mut Model) {
    ensure_servers(model);
    if model.settings.api_enabled {
        start_api(model, false);
    }
    if model.settings.scpi_enabled {
        start_scpi(model, false);
    }
    // a broker that needs a password waits for it (the password is not saved)
    if model.settings.mqtt_enabled && model.settings.mqtt_user.is_empty() {
        start_mqtt(model, false);
    }
}

/// `by_user`: a failed start switches the setting off (at launch it stays).
fn start_api(model: &mut Model, by_user: bool) {
    let Some(s) = &model.system.servers else {
        return;
    };
    let api = s.api.clone();
    let (port, allow) = (model.settings.api_port, model.settings.api_allow_control);
    model.system.api_busy = true;
    model.spawn(async move { api.start(port, allow).await }, move |m, r| {
        m.system.api_busy = false;
        match r {
            Ok(ep) => m.system.api_info = Some(ep),
            Err(e) => {
                m.flash(&e.to_string(), true);
                if by_user {
                    m.settings.api_enabled = false;
                    m.settings.save();
                }
            }
        }
    });
}

fn start_scpi(model: &mut Model, by_user: bool) {
    let Some(s) = &model.system.servers else {
        return;
    };
    let scpi = s.scpi.clone();
    let (port, network) = (model.settings.scpi_port, model.settings.scpi_network);
    model.system.scpi_busy = true;
    model.spawn(
        async move { scpi.start(port, network).await },
        move |m, r| {
            m.system.scpi_busy = false;
            match r {
                Ok(info) => m.system.scpi_info = Some(info),
                Err(e) => {
                    m.flash(&e.to_string(), true);
                    if by_user {
                        m.settings.scpi_enabled = false;
                        m.settings.save();
                    }
                }
            }
        },
    );
}

fn start_mqtt(model: &mut Model, by_user: bool) {
    let Some(s) = &model.system.servers else {
        return;
    };
    let set = &model.settings;
    s.mqtt_interval
        .store(set.mqtt_interval_s.max(0.0).to_bits(), Ordering::Relaxed);
    let mut config = MqttConfig::new(&set.mqtt_host);
    config.port = Some(set.mqtt_port);
    config.tls = set.mqtt_tls;
    config.prefix = set.mqtt_prefix.clone();
    config.username = set.mqtt_user.clone();
    config.password = model.system.mqtt_password.clone();
    let session = model.session.clone();
    match s.mqtt.start(&config) {
        Ok(_) => {
            // the retained status goes out on connect
            s.mqtt.device_status(&session.snapshot());
        }
        Err(e) => {
            model.flash(&e.to_string(), true);
            if by_user {
                model.settings.mqtt_enabled = false;
                model.settings.save();
            }
        }
    }
}

pub fn ui(ui: &mut egui::Ui, model: &mut Model) {
    ensure_servers(model);
    ui.horizontal_top(|ui| {
        let half = ((ui.available_width() - 14.0) / 2.0).max(360.0);
        ui.vertical(|ui| {
            ui.set_width(half);
            device_panel(ui, model);
            ui.add_space(6.0);
            log_panel(ui, model);
            ui.add_space(6.0);
            firmware::panel(ui, model);
        });
        ui.add_space(6.0);
        ui.vertical(|ui| {
            ui.set_width(half);
            api_panel(ui, model);
            ui.add_space(6.0);
            scpi_panel(ui, model);
            ui.add_space(6.0);
            mqtt_panel(ui, model);
        });
    });
}

fn row(ui: &mut egui::Ui, k: &str, v: Option<String>) {
    ui.label(
        RichText::new(k)
            .font(theme::digits(12.5))
            .color(theme::secondary(ui)),
    );
    ui.add(
        egui::Label::new(RichText::new(v.unwrap_or_else(|| "—".into())).font(theme::digits(12.5)))
            .selectable(true),
    );
    ui.end_row();
}

fn device_panel(ui: &mut egui::Ui, model: &mut Model) {
    let st = &model.st;
    let connected = st.connected();
    let mut toggle = false;
    panel(ui, Some(l!("Прилад", "Meter")), |ui| {
        egui::Grid::new("device_rows")
            .num_columns(2)
            .spacing([16.0, 5.0])
            .show(ui, |ui| {
                row(
                    ui,
                    l!("Модель", "Model"),
                    st.idn.as_ref().map(|i| format!("{} {}", i.model, i.hw)),
                );
                row(
                    ui,
                    l!("Прошивка", "Firmware"),
                    st.idn.as_ref().map(|i| i.version.clone()),
                );
                row(
                    ui,
                    l!("Порт", "Port"),
                    connected.then(|| st.port_path.clone()),
                );
                let readings = if st.streaming {
                    l!("потік (MEAS:STREAM)", "stream (MEAS:STREAM)")
                } else {
                    l!("опитування", "polling")
                };
                row(
                    ui,
                    l!("Показання", "Readings"),
                    connected.then(|| readings.to_string()),
                );
                if let Some(sys) = &st.system {
                    let charging = if sys.charging {
                        l!(" · заряджається", " · charging")
                    } else {
                        ""
                    };
                    let volts = units::si4(Some(sys.battery_mv as f64 / 1000.0), "V");
                    row(
                        ui,
                        l!("Батарея", "Battery"),
                        Some(format!("{}% · {volts}{charging}", sys.battery_pct)),
                    );
                    row(
                        ui,
                        l!("Завантаження CPU", "CPU load"),
                        Some(format!(
                            "{}% ({} {}%)",
                            sys.load_pct as i64,
                            l!("пік", "peak"),
                            sys.peak_pct as i64
                        )),
                    );
                    row(
                        ui,
                        l!("Рендер", "Render"),
                        Some(format!("{:.1} ms", sys.render_ms)),
                    );
                    if sys.frame_ms > 0.0 {
                        row(
                            ui,
                            l!("Кадр осцилографа", "Scope frame"),
                            Some(format!("{:.0} ms", sys.frame_ms)),
                        );
                    }
                }
            });
        ui.horizontal(|ui| {
            let text = if connected {
                l!("Відключити", "Disconnect")
            } else {
                l!("Підключити", "Connect")
            };
            toggle = ui.button(text).clicked();
            if let (Some(e), false) = (&st.last_error, connected) {
                ui.add(egui::Label::new(RichText::new(e).small().color(theme::RED)).wrap());
            }
        });
    });
    if toggle {
        let s = model.session.clone();
        model.spawn(
            async move {
                if s.connected() {
                    s.disconnect().await;
                    true
                } else {
                    s.connect().await
                }
            },
            |m, ok| {
                if !ok {
                    let e = m
                        .session
                        .state()
                        .last_error
                        .unwrap_or_else(|| l!("Прилад не знайдено", "Meter not found").into());
                    m.flash(&e, true);
                }
            },
        );
    }
}

fn log_panel(ui: &mut egui::Ui, model: &mut Model) {
    let can = model.st.connected() && model.st.caps.u8;
    // the logger's state, every 2 s while the section is open
    if can
        && !model.system.log_busy
        && model
            .system
            .log_polled
            .is_none_or(|t| t.elapsed() >= Duration::from_secs(2))
    {
        model.system.log_busy = true;
        model.system.log_polled = Some(Instant::now());
        let s = model.session.clone();
        model.spawn(
            async move { s.device_log(LogAction::Status).await },
            |m, r| {
                m.system.log_busy = false;
                if let Ok(log) = r {
                    m.log = log;
                }
            },
        );
    }
    if can {
        ui.ctx().request_repaint_after(Duration::from_secs(2));
    }
    let active = model.log.as_ref().is_some_and(|l| l.active);
    let mut clicked = false;
    panel(
        ui,
        Some(l!("Журнал на приладі", "Logger on the meter")),
        |ui| {
            ui.add_enabled_ui(model.st.caps.u8, |ui| {
            ui.label(
                RichText::new(l!(
                    "Прилад сам пише показання мультиметра у LOG_nn.CSV на свій диск (384 виміри на файл).",
                    "The meter writes the multimeter readings to LOG_nn.CSV on its drive (384 samples per file)."
                ))
                .small()
                .color(theme::secondary(ui)),
            );
            ui.horizontal(|ui| {
                ui.label(l!("Інтервал: ", "Interval: "));
                ui.add(egui::DragValue::new(&mut model.system.log_interval).range(1..=3600).suffix(" s"));
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    let b = if active {
                        egui::Button::new(RichText::new(l!("Стоп і зберегти", "Stop and save")).color(egui::Color32::WHITE))
                            .fill(theme::RED)
                    } else {
                        egui::Button::new(l!("Почати", "Start"))
                    };
                    clicked = ui.add_enabled(can, b).clicked();
                });
            });
            if let Some(log) = &model.log {
                let text = if log.active {
                    i18n::fill(l!("пише: %d вим., кожні %d с", "recording: %d samples every %d s"), &[&log.samples, &log.interval_s])
                } else {
                    i18n::fill(l!("вимкнено · файлів: %d", "off · files: %d"), &[&log.files])
                };
                ui.label(RichText::new(text).font(theme::digits(11.5)));
            }
        });
        },
    );
    if clicked {
        let s = model.session.clone();
        let action = if active {
            LogAction::Stop
        } else {
            LogAction::Start(model.system.log_interval)
        };
        model.spawn(async move { s.device_log(action).await }, |m, r| match r {
            Ok(log) => m.log = log,
            Err(e) => m.flash(&e.to_string(), true),
        });
    }
}

/// The switch on the right of a server panel's title.
fn switch(ui: &mut egui::Ui, on: bool, busy: bool) -> Option<bool> {
    if busy {
        ui.spinner();
        return None;
    }
    let mut v = on;
    ui.checkbox(&mut v, "").changed().then_some(v)
}

fn port_field(ui: &mut egui::Ui, port: &mut u16) -> bool {
    ui.add(egui::DragValue::new(port).range(1..=65535).speed(0.0))
        .changed()
}

fn api_panel(ui: &mut egui::Ui, model: &mut Model) {
    let running = model.system.api_info.is_some();
    let mut toggled = None;
    let mut copy = None;
    let mut changed = false;
    panel_with(
        ui,
        Some(l!("Локальний HTTP API", "Local HTTP API")),
        |ui| toggled = switch(ui, running, model.system.api_busy),
        |ui| {
            ui.add_enabled_ui(!running, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new(l!("Порт", "Port")).color(theme::secondary(ui)));
                    changed |= port_field(ui, &mut model.settings.api_port);
                    changed |= ui
                        .checkbox(
                            &mut model.settings.api_allow_control,
                            l!("дозволити керування", "allow control"),
                        )
                        .changed();
                });
            });
            if let Some(info) = &model.system.api_info {
                egui::Grid::new("api_info")
                    .num_columns(2)
                    .spacing([12.0, 4.0])
                    .show(ui, |ui| {
                        ui.label(RichText::new("URL").color(theme::secondary(ui)));
                        ui.add(egui::Label::new(&info.url).selectable(true));
                        ui.end_row();
                        ui.label(RichText::new(l!("Токен", "Token")).color(theme::secondary(ui)));
                        ui.horizontal(|ui| {
                            ui.add(
                                egui::Label::new(
                                    RichText::new(&info.token).font(theme::digits(11.5)),
                                )
                                .selectable(true)
                                .truncate(),
                            );
                            if ui
                                .small_button("⎘")
                                .on_hover_text(l!("Копіювати", "Copy"))
                                .clicked()
                            {
                                copy = Some(info.token.clone());
                            }
                        });
                        ui.end_row();
                    });
                let control = if model.settings.api_allow_control {
                    "  POST /api/command"
                } else {
                    ""
                };
                ui.label(
                    RichText::new(format!("/api/state  /api/reading  /api/events (SSE)  /metrics (Prometheus){control}"))
                        .font(theme::digits(11.0))
                        .color(theme::secondary(ui)),
                );
            }
            ui.label(
                RichText::new(l!(
                    "Лише 127.0.0.1: Grafana, Home Assistant, скрипти на цьому Mac.",
                    "127.0.0.1 only: Grafana, Home Assistant, scripts on this Mac."
                ))
                .small()
                .color(theme::secondary(ui)),
            );
        },
    );
    if let Some(t) = copy {
        ui.ctx().copy_text(t);
        model.flash(l!("Скопійовано", "Copied"), false);
    }
    if changed {
        model.settings.save();
    }
    match toggled {
        Some(true) => {
            model.settings.api_enabled = true;
            model.settings.save();
            start_api(model, true);
        }
        Some(false) => {
            if let Some(s) = &model.system.servers {
                s.api.stop();
            }
            model.system.api_info = None;
            model.settings.api_enabled = false;
            model.settings.save();
        }
        None => {}
    }
}

fn scpi_panel(ui: &mut egui::Ui, model: &mut Model) {
    let running = model.system.scpi_info.is_some();
    let mut toggled = None;
    let mut changed = false;
    panel_with(
        ui,
        Some(l!("SCPI-сервер (PyVISA)", "SCPI server (PyVISA)")),
        |ui| toggled = switch(ui, running, model.system.scpi_busy),
        |ui| {
            ui.add_enabled_ui(!running, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new(l!("Порт", "Port")).color(theme::secondary(ui)));
                    changed |= port_field(ui, &mut model.settings.scpi_port);
                    changed |= ui
                        .checkbox(
                            &mut model.settings.scpi_network,
                            l!("доступ з мережі", "network access"),
                        )
                        .changed();
                });
            });
            if let Some((host, port)) = &model.system.scpi_info {
                let clients = model
                    .system
                    .servers
                    .as_ref()
                    .map_or(0, |s| s.scpi.client_count());
                ui.horizontal(|ui| {
                    ui.add(
                        egui::Label::new(
                            RichText::new(format!("TCPIP::{host}::{port}::SOCKET"))
                                .font(theme::digits(11.5)),
                        )
                        .selectable(true),
                    );
                    if clients > 0 {
                        ui.label(
                            RichText::new(format!("· {clients}"))
                                .small()
                                .color(theme::secondary(ui)),
                        );
                    }
                });
            }
            ui.label(
                RichText::new(l!(
                    "Відповідь мають лише запити з «?», помилки — SYST:ERR?. BOOTLOADER заборонено.",
                    "Only queries (with “?”) are answered, errors via SYST:ERR?. BOOTLOADER is refused."
                ))
                .small()
                .color(theme::secondary(ui)),
            );
        },
    );
    if changed {
        model.settings.save();
    }
    match toggled {
        Some(true) => {
            model.settings.scpi_enabled = true;
            model.settings.save();
            start_scpi(model, true);
        }
        Some(false) => {
            if let Some(s) = &model.system.servers {
                s.scpi.stop();
            }
            model.system.scpi_info = None;
            model.settings.scpi_enabled = false;
            model.settings.save();
        }
        None => {}
    }
}

fn mqtt_state_text(s: MqttState) -> &'static str {
    match s {
        MqttState::Off => "off",
        MqttState::Connecting => "connecting",
        MqttState::On => "on",
        MqttState::Waiting => "waiting",
    }
}

fn mqtt_panel(ui: &mut egui::Ui, model: &mut Model) {
    let status: MqttStatus = model
        .system
        .servers
        .as_ref()
        .map(|s| s.mqtt.status())
        .unwrap_or_default();
    let running = status.state != MqttState::Off;
    if running {
        ui.ctx().request_repaint_after(Duration::from_secs(1));
    }
    let mut toggled = None;
    let mut changed = false;
    panel_with(
        ui,
        Some("MQTT"),
        |ui| toggled = switch(ui, running, false),
        |ui| {
            let set = &mut model.settings;
            ui.add_enabled_ui(!running, |ui| {
                egui::Grid::new("mqtt_form")
                    .num_columns(3)
                    .spacing([8.0, 6.0])
                    .show(ui, |ui| {
                        ui.label(RichText::new(l!("Брокер", "Broker")).color(theme::secondary(ui)));
                        changed |= ui
                            .add_sized(
                                [180.0, 24.0],
                                egui::TextEdit::singleline(&mut set.mqtt_host)
                                    .hint_text("192.168.1.10"),
                            )
                            .changed();
                        changed |= port_field(ui, &mut set.mqtt_port);
                        ui.end_row();
                        ui.label(
                            RichText::new(l!("Префікс", "Prefix")).color(theme::secondary(ui)),
                        );
                        changed |= ui
                            .add_sized(
                                [180.0, 24.0],
                                egui::TextEdit::singleline(&mut set.mqtt_prefix)
                                    .hint_text("openscope"),
                            )
                            .changed();
                        changed |= ui.checkbox(&mut set.mqtt_tls, "TLS").changed();
                        ui.end_row();
                        ui.label(RichText::new(l!("Логін", "User")).color(theme::secondary(ui)));
                        changed |= ui
                            .add_sized(
                                [180.0, 24.0],
                                egui::TextEdit::singleline(&mut set.mqtt_user),
                            )
                            .changed();
                        ui.add_sized(
                            [110.0, 24.0],
                            egui::TextEdit::singleline(&mut model.system.mqtt_password)
                                .password(true)
                                .hint_text(l!("пароль", "password")),
                        );
                        ui.end_row();
                        ui.label(
                            RichText::new(
                                l!("Інтервал: ", "Interval: ")
                                    .trim_end()
                                    .trim_end_matches(':'),
                            )
                            .color(theme::secondary(ui)),
                        );
                        changed |= ui
                            .add(
                                egui::DragValue::new(&mut set.mqtt_interval_s)
                                    .range(0.0..=3600.0)
                                    .speed(0.1)
                                    .suffix(" s"),
                            )
                            .changed();
                        ui.end_row();
                    });
            });
            if !set.mqtt_user.is_empty() {
                ui.label(
                    RichText::new(l!(
                        "Пароль не зберігається: лише до закриття програми.",
                        "The password is not saved: it is kept only until the app quits."
                    ))
                    .small()
                    .color(theme::secondary(ui)),
                );
            }
            if running || !status.error.is_empty() {
                let mut text = mqtt_state_text(status.state).to_string();
                if !status.broker.is_empty() {
                    text += &format!(" · {}", status.broker);
                }
                text += &format!(" · {}", status.sent);
                if !status.error.is_empty() {
                    text += &format!(" · {}", status.error);
                }
                let color = if status.error.is_empty() {
                    theme::secondary(ui)
                } else {
                    theme::RED
                };
                ui.label(RichText::new(text).font(theme::digits(11.5)).color(color));
            }
            let p = if set.mqtt_prefix.is_empty() {
                "openscope"
            } else {
                set.mqtt_prefix.as_str()
            };
            ui.label(
                RichText::new(format!("{p}/reading · {p}/status · {p}/online"))
                    .font(theme::digits(11.0))
                    .color(theme::secondary(ui)),
            );
        },
    );
    if changed {
        model.settings.save();
    }
    match toggled {
        Some(true) => {
            model.settings.mqtt_enabled = true;
            model.settings.save();
            start_mqtt(model, true);
        }
        Some(false) => {
            if let Some(s) = &model.system.servers {
                s.mqtt.stop();
            }
            model.settings.mqtt_enabled = false;
            model.settings.save();
        }
        None => {}
    }
}
