// OpenScope desktop app: a Tauri shell around openscope-core with the UI in
// Vue (../src). The backend owns the meter session, the multimeter tools and
// the tray item; the UI gets the state and readings as events and calls the
// commands below. Each section of the UI has its own command module.
mod commands;
mod i18n;
mod notify;
mod sections;
pub mod settings;
mod tools;
mod tray;
mod view;

use crate::settings::Settings;
use crate::tools::Tools;
use crate::view::{ReadingView, StateView};
use openscope_core::session::{Session, SessionEvent};
use std::sync::{Arc, Mutex};
use std::time::Duration;
#[cfg(target_os = "macos")]
use tauri::RunEvent;
use tauri::{Emitter, Manager, WindowEvent};

/// Shared by every command.
pub struct App {
    pub session: Session,
    pub settings: Mutex<Settings>,
    pub tools: Mutex<Tools>,
    pub last_reading: Mutex<Option<ReadingView>>,
    /// The tray item (None when the desktop has no tray).
    tray: Mutex<Option<tauri::tray::TrayIcon>>,
    tray_title: Mutex<(String, bool)>,
}

impl App {
    pub fn settings(&self) -> Settings {
        self.settings.lock().unwrap().clone()
    }

    /// Text next to the tray icon: the reading on the multimeter, else the screen.
    fn update_tray(&self) {
        let st = self.session.state();
        let held = st.reading.as_ref().is_some_and(|r| r.flags.hold) && st.screen == "DMM";
        let title = if !st.connected() {
            String::new()
        } else {
            match (&st.reading, st.screen.as_str()) {
                (Some(r), "DMM") if !r.value.is_empty() => {
                    let d = openscope_core::analysis::meter::describe_reading(r);
                    format!(" {} {}", tray::short(&d.text), d.unit)
                }
                (_, "SCOPE") => " OSC".into(),
                (_, "") => String::new(),
                (_, s) => format!(" {s}"),
            }
        };
        let mut last = self.tray_title.lock().unwrap();
        if *last == (title.clone(), held) {
            return;
        }
        let tray = self.tray.lock().unwrap();
        if let Some(t) = tray.as_ref() {
            let _ = t.set_title(if title.is_empty() { None } else { Some(title.as_str()) });
            let tip = match &st.idn {
                Some(i) if st.connected() => format!("OpenScope · {}", i.version),
                _ => "OpenScope".into(),
            };
            let _ = t.set_tooltip(Some(tip));
            if last.1 != held {
                let _ = t.set_icon(Some(tray::icon(held)));
                #[cfg(target_os = "macos")]
                let _ = t.set_icon_as_template(true);
            }
        }
        *last = (title, held);
    }
}

pub fn run() {
    let settings = Settings::load();
    let args: Vec<String> = std::env::args().collect();
    // --demo for this run only; the saved choice is the switch in the app
    let demo = settings.demo || args.iter().any(|a| a == "--demo");
    i18n::set_lang(&settings.lang);
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .setup(move |app| {
            let rt = tauri::async_runtime::handle().inner().clone();
            let session = Session::new(rt, demo);
            let state = Arc::new(App {
                session: session.clone(),
                settings: Mutex::new(settings),
                tools: Mutex::new(Tools::default()),
                last_reading: Mutex::new(None),
                tray: Mutex::new(None),
                tray_title: Mutex::new((String::from("-"), false)),
            });
            app.manage(state.clone());
            match tray::create(app.handle()) {
                Ok(t) => *state.tray.lock().unwrap() = Some(t),
                Err(e) => eprintln!("no tray: {e}"),
            }

            // state changes -> "state" event (coalesced), tray title
            let (tx, mut rx) = tokio::sync::mpsc::unbounded_channel::<()>();
            session.set_notify(Some(Arc::new(move || {
                let _ = tx.send(());
            })));
            let handle = app.handle().clone();
            let st2 = state.clone();
            tauri::async_runtime::spawn(async move {
                let mut last: Option<StateView> = None;
                while rx.recv().await.is_some() {
                    tokio::time::sleep(Duration::from_millis(30)).await;
                    while rx.try_recv().is_ok() {}
                    let view = StateView::from(&st2.session.state());
                    if last.as_ref() != Some(&view) {
                        let _ = handle.emit("state", &view);
                        last = Some(view);
                    }
                    st2.update_tray();
                }
            });

            // readings -> tools, "reading" event; a lost meter -> "lost"
            let mut events = session.subscribe();
            let handle = app.handle().clone();
            let st3 = state.clone();
            tauri::async_runtime::spawn(async move {
                loop {
                    match events.recv().await {
                        Ok(SessionEvent::Reading(r, t)) => {
                            let view = ReadingView::from(&r, t);
                            {
                                let settings = st3.settings();
                                st3.tools.lock().unwrap().received(&r, t, &settings);
                            }
                            *st3.last_reading.lock().unwrap() = Some(view.clone());
                            let _ = handle.emit("reading", &view);
                        }
                        Ok(SessionEvent::Lost) => {
                            let _ = handle.emit("lost", ());
                        }
                        Err(tokio::sync::broadcast::error::RecvError::Lagged(_)) => continue,
                        Err(_) => break,
                    }
                }
            });
            sections::system::init(app.handle(), &state);
            session.start_watching();
            Ok(())
        })
        .on_window_event(|window, event| match event {
            // closing the main window keeps the app in the tray
            WindowEvent::CloseRequested { api, .. } if window.label() == tray::MAIN => {
                let has_tray = window.app_handle().state::<Arc<App>>().tray.lock().unwrap().is_some();
                if has_tray {
                    api.prevent_close();
                    let _ = window.hide();
                }
            }
            // the widget is transient, like a popover
            WindowEvent::Focused(false) if window.label() == tray::WIDGET => {
                let _ = window.hide();
            }
            _ => {}
        })
        .invoke_handler(tauri::generate_handler![
            commands::get_state,
            commands::get_reading,
            commands::send,
            commands::set_demo,
            commands::reconnect,
            commands::get_settings,
            commands::set_settings,
            commands::show_main,
            commands::quit,
            commands::device_state,
            commands::save_file,
            commands::dmm_history,
            commands::dmm_stats,
            commands::dmm_tool,
            sections::scope::scope,
            sections::generator::generator,
            sections::panel::front_panel,
            sections::tests::tests,
            sections::system::system,
        ])
        .build(tauri::generate_context!())
        .expect("OpenScope failed to start")
        .run(|_app, _event| {
            // macOS: a click on the Dock icon brings the window back
            #[cfg(target_os = "macos")]
            if let RunEvent::Reopen { .. } = _event {
                commands::open_main(_app);
            }
        });
}
