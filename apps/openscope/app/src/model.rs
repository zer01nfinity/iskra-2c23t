// The app's state: the meter session, the selected section, short status
// messages and the results of background commands. The UI is not async:
// commands run on the session's runtime and hand their results back as jobs
// that `drain` applies on the UI thread.
use crate::l;
use crate::settings::Settings;
use crate::theme::{self, Conn};
use eframe::egui::{self, Color32};
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::{GenState, LogState, MeterReading};
use openscope_core::session::{ConnState, LogAction, Session, SessionEvent, SessionState};
use std::future::Future;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::sync::broadcast;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Section {
    Dmm,
    Scope,
    Gen,
    Panel,
    Tests,
    System,
}

impl Section {
    pub const ALL: [Section; 6] =
        [Section::Dmm, Section::Scope, Section::Gen, Section::Panel, Section::Tests, Section::System];

    pub fn title(self) -> &'static str {
        match self {
            Section::Dmm => l!("Мультиметр", "Multimeter"),
            Section::Scope => l!("Осцилограф", "Oscilloscope"),
            Section::Gen => l!("Генератор", "Generator"),
            Section::Panel => l!("Панель", "Front panel"),
            Section::Tests => l!("Тести", "Tests"),
            Section::System => l!("Система", "System"),
        }
    }

    pub fn icon(self) -> &'static str {
        match self {
            Section::Dmm => "◔",
            Section::Scope => "∿",
            Section::Gen => "⏦",
            Section::Panel => "▦",
            Section::Tests => "☑",
            Section::System => "⚙",
        }
    }

    pub fn accent(self) -> Color32 {
        match self {
            Section::Dmm => theme::AMBER,
            Section::Scope => theme::CYAN,
            Section::Gen => theme::VIOLET,
            _ => theme::ORANGE,
        }
    }

    /// The meter screen that goes with this section, if any.
    pub fn device_screen(self) -> Option<&'static str> {
        match self {
            Section::Dmm => Some("DMM"),
            Section::Scope => Some("SCOPE"),
            Section::Gen => Some("GEN"),
            _ => None,
        }
    }

    pub fn for_device_screen(s: &str) -> Option<Section> {
        Section::ALL.into_iter().find(|x| x.device_screen() == Some(s))
    }

    pub fn from_arg(s: &str) -> Option<Section> {
        Some(match s {
            "dmm" => Section::Dmm,
            "scope" => Section::Scope,
            "gen" => Section::Gen,
            "panel" => Section::Panel,
            "tests" => Section::Tests,
            "system" => Section::System,
            _ => return None,
        })
    }
}

pub type Job = Box<dyn FnOnce(&mut Model) + Send>;

pub use openscope_core::analysis::meter::MeterSample as Sample;
use openscope_core::analysis::alarm::{Alarm, AlarmState};
use openscope_core::analysis::battery_test::{BatteryEnd, BatteryTest};
use openscope_core::analysis::recorder::Recorder;

/// What the multimeter section shows (kept across section switches).
pub struct DmmState {
    pub chart: crate::views::dmm::ChartKind,
    /// Trend window in seconds, 0 for all.
    pub window: f64,
}

pub const MAX_SAMPLES: usize = 36_000;

pub struct Message {
    pub text: String,
    pub error: bool,
    until: Instant,
}

pub struct Model {
    pub session: Session,
    pub ctx: egui::Context,
    pub settings: Settings,
    section: Section,
    pub message: Option<Message>,
    /// The session's state, copied once per frame.
    pub st: SessionState,
    inbox: Arc<Mutex<Vec<Job>>>,
    events: broadcast::Receiver<SessionEvent>,
    last_screen: String,
    /// Readings that arrived since the last frame (for the views' tools).
    pub fresh: Vec<(openscope_core::protocol::replies::MeterReading, std::time::SystemTime)>,
    /// Generator, data logger and scope RUN state as last read (widget, generator).
    pub gen: Option<GenState>,
    pub log: Option<LogState>,
    pub scope_running: Option<bool>,
    /// History of numeric readings (newest last).
    pub samples: Vec<Sample>,
    pub dmm: DmmState,
    pub panel: crate::views::panel::PanelState,
    // multimeter tools fed by every reading
    pub alarm: Alarm,
    pub recorder: Recorder,
    pub battery: BatteryTest,
    pub dmm_extras: crate::views::dmm_extras::ExtrasState,
    pub scope: crate::views::scope::ScopeState,
    pub generator: crate::views::generator::GeneratorState,
    pub tests: crate::views::tests::TestsState,
    pub system: crate::views::system::SystemState,
}

impl Model {
    pub fn new(session: Session, ctx: egui::Context, settings: Settings) -> Model {
        let events = session.subscribe();
        let st = session.state();
        Model {
            session,
            ctx,
            settings,
            section: Section::Dmm,
            message: None,
            st,
            inbox: Arc::new(Mutex::new(Vec::new())),
            events,
            last_screen: String::new(),
            fresh: Vec::new(),
            gen: None,
            log: None,
            scope_running: None,
            samples: Vec::new(),
            dmm: DmmState { chart: Default::default(), window: 120.0 },
            panel: Default::default(),
            alarm: Alarm::default(),
            recorder: Recorder::default(),
            battery: BatteryTest::new(Default::default()),
            dmm_extras: Default::default(),
            scope: Default::default(),
            generator: Default::default(),
            tests: Default::default(),
            system: Default::default(),
        }
    }

    pub fn section(&self) -> Section {
        self.section
    }

    /// Opens a section; the meter follows to the matching screen.
    pub fn set_section(&mut self, s: Section) {
        if s == self.section {
            return;
        }
        self.section = s;
        if let Some(screen) = s.device_screen() {
            if self.st.connected() && self.st.screen != screen {
                self.run(cmd::set_screen(screen));
            }
        }
    }

    /// Runs `fut` on the session's runtime; `done` gets its output on the UI thread.
    pub fn spawn<T, F, D>(&self, fut: F, done: D)
    where
        T: Send + 'static,
        F: Future<Output = T> + Send + 'static,
        D: FnOnce(&mut Model, T) + Send + 'static,
    {
        let inbox = self.inbox.clone();
        let ctx = self.ctx.clone();
        self.session.spawn(async move {
            let out = fut.await;
            inbox.lock().unwrap().push(Box::new(move |m: &mut Model| done(m, out)));
            ctx.request_repaint();
        });
    }

    /// Runs a command; errors become a short message.
    pub fn run(&self, command: impl Into<String>) {
        self.run_then(command, |_, _| {});
    }

    /// `run`, then `done` with the reply on success.
    pub fn run_then(&self, command: impl Into<String>, done: impl FnOnce(&mut Model, String) + Send + 'static) {
        let s = self.session.clone();
        let command = command.into();
        self.spawn(async move { s.send(&command).await }, move |m, r| match r {
            Ok(reply) => done(m, reply),
            Err(e) => m.flash(&e.to_string(), true),
        });
    }

    /// Reloads the generator, logger and scope RUN state from the meter.
    pub fn refresh_device_state(&mut self) {
        if !self.st.connected() {
            self.gen = None;
            self.log = None;
            self.scope_running = None;
            return;
        }
        let s = self.session.clone();
        let (u8, scope) = (self.st.caps.u8, self.st.screen == "SCOPE");
        self.spawn(
            async move {
                let gen = s.gen().await.ok().flatten();
                let log = if u8 { s.device_log(LogAction::Status).await.ok().flatten() } else { None };
                let run = if scope { Some(s.send(cmd::SCOPE_RUN_QUERY).await.is_ok_and(|r| r == "1")) } else { None };
                (gen, log, run)
            },
            |m, (gen, log, run)| {
                m.gen = gen;
                m.log = log;
                m.scope_running = run;
            },
        );
    }

    /// Runs a command, then reloads the generator / logger / scope state.
    pub fn run_refresh(&self, command: impl Into<String>) {
        self.run_then(command, |m, _| m.refresh_device_state());
    }

    pub fn flash(&mut self, text: &str, error: bool) {
        let secs = if error { 5 } else { 3 };
        self.message = Some(Message { text: text.to_string(), error, until: Instant::now() + Duration::from_secs(secs) });
        self.ctx.request_repaint_after(Duration::from_secs(secs));
    }

    /// Once per frame: background results, session state, new readings, and
    /// following the meter's own screen.
    pub fn drain(&mut self) {
        let jobs: Vec<Job> = std::mem::take(&mut *self.inbox.lock().unwrap());
        for job in jobs {
            job(self);
        }
        self.st = self.session.state();
        self.fresh.clear();
        loop {
            match self.events.try_recv() {
                Ok(SessionEvent::Reading(r, t)) => {
                    self.received(&r, t);
                    self.fresh.push((r, t));
                }
                Ok(SessionEvent::Lost) => self.flash(l!("Прилад відключився", "The meter disconnected"), true),
                Err(broadcast::error::TryRecvError::Lagged(_)) => continue,
                Err(_) => break,
            }
        }
        if self.message.as_ref().is_some_and(|m| Instant::now() >= m.until) {
            self.message = None;
        }
        self.follow_device_screen();
    }

    /// Every reading: history, recorder, alarm, battery test.
    fn received(&mut self, r: &MeterReading, t: std::time::SystemTime) {
        let ms = openscope_core::snapshot::unix_ms(t) as f64;
        let sample = Sample::from_reading(r, ms);
        if let Some(s) = &sample {
            self.samples.push(s.clone());
            if self.samples.len() > MAX_SAMPLES {
                let extra = self.samples.len() - MAX_SAMPLES;
                self.samples.drain(..extra);
            }
        }
        if self.recorder.active() {
            self.recorder.add(sample.as_ref());
        }
        if let Some(change) = self.alarm.update(sample.as_ref()) {
            if change != AlarmState::Ok {
                self.alarm_fired(change, r);
            }
        }
        if self.battery.active() && self.battery.add_sample(sample.as_ref()) == Some(BatteryEnd::Cutoff) {
            let body = format!("{:.0} mAh · {:.2} Wh", self.battery.m_ah(), self.battery.wh());
            crate::notify::notify(l!("Тест батареї завершено", "Battery test finished"), &body);
        }
    }

    fn alarm_fired(&mut self, state: AlarmState, r: &MeterReading) {
        let d = crate::views::reading::describe(r);
        let what = if state == AlarmState::Low { l!("нижче порогу", "below the limit") } else { l!("вище порогу", "above the limit") };
        if self.settings.alarm_sound {
            crate::notify::alarm_sound();
        }
        if self.settings.alarm_notify {
            crate::notify::notify(&format!("OpenScope: {} {}", d.text, d.unit), what);
        }
    }

    /// When the meter's own screen changes (keys pressed on it), follow it.
    fn follow_device_screen(&mut self) {
        let s = self.st.screen.clone();
        if s == self.last_screen {
            return;
        }
        let first = self.last_screen.is_empty();
        self.last_screen = s.clone();
        if first && !s.is_empty() {
            if let Some(mine) = self.section.device_screen() {
                if mine != s {
                    // just connected: the meter follows the section open in the app
                    self.run(cmd::set_screen(mine));
                    self.last_screen = mine.to_string();
                }
            }
        } else if let Some(sec) = Section::for_device_screen(&s) {
            if sec != self.section && self.section.device_screen().is_some() {
                self.section = sec;
            }
        }
    }

    pub fn conn(&self) -> Conn {
        match self.st.state {
            ConnState::On if self.st.demo => Conn::Demo,
            ConnState::On => Conn::On,
            ConnState::Connecting => Conn::Connecting,
            ConnState::Off => Conn::Off,
        }
    }

    pub fn conn_text(&self) -> &'static str {
        match self.st.state {
            ConnState::On if self.st.demo => l!("Демо-прилад", "Demo meter"),
            ConnState::On => l!("Прилад підключено", "Meter connected"),
            ConnState::Connecting => l!("Підключення…", "Connecting…"),
            ConnState::Off => l!("Прилад не підключено", "No meter"),
        }
    }

    pub fn set_demo(&mut self, demo: bool) {
        self.settings.demo = demo;
        self.settings.save();
        self.session.set_demo(demo);
    }

    pub fn set_lang(&mut self, code: &str) {
        if crate::i18n::set_code(code) {
            self.settings.lang = code.to_string();
            self.settings.save();
        }
    }

    /// Saves bytes through the system's save dialog.
    pub fn save_file(&mut self, data: Vec<u8>, name: &str, ext: &[&str]) {
        let mut dialog = rfd::FileDialog::new().set_file_name(name);
        if !ext.is_empty() {
            dialog = dialog.add_filter(ext[0].to_uppercase(), ext);
        }
        let Some(path) = dialog.save_file() else { return };
        match std::fs::write(&path, data) {
            Ok(()) => {
                let name = path.file_name().map(|n| n.to_string_lossy().to_string()).unwrap_or_default();
                self.flash(&format!("{}{}", l!("Збережено: ", "Saved: "), name), false);
            }
            Err(e) => self.flash(&e.to_string(), true),
        }
    }
}
