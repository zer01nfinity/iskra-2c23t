// Connection state machine and polling: off -> connecting -> on -> off.
// One connection attempt at a time. Firmware u8+ pushes readings
// (MEAS:STREAM); older firmware is polled with MEAS:ALL?. The session finds
// the meter by its USB ids and reconnects when it comes back.
use crate::error::{Error, Result};
use crate::protocol::commands::{self as cmd, CommandRunner};
use crate::protocol::image::{decode_bmp, decode_rle565, RgbaImage};
use crate::protocol::replies::*;
use crate::snapshot::DeviceSnapshot;
use crate::transport::demo::{DemoFirmware, DemoTransport, SharedDemo};
use crate::transport::link::{Link, LinkOptions};
use crate::transport::serial::{find_openscope, SerialTransport};
use crate::transport::Transport;
use async_trait::async_trait;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, RwLock, Weak};
use std::time::{Duration, Instant, SystemTime};
use tokio::sync::broadcast;
use tokio::task::JoinHandle;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ConnState {
    #[default]
    Off,
    Connecting,
    On,
}

#[derive(Debug, Clone, Default)]
pub struct SessionState {
    pub state: ConnState,
    pub idn: Option<Idn>,
    pub caps: Capabilities,
    pub screen: String,
    pub reading: Option<MeterReading>,
    pub reading_time: Option<SystemTime>,
    pub system: Option<SystemInfo>,
    pub streaming: bool,
    pub port_path: String,
    pub last_error: Option<String>,
    /// Readings per second, smoothed.
    pub rate: f64,
    pub demo: bool,
    last_reading_at: Option<Instant>,
}

impl SessionState {
    pub fn connected(&self) -> bool {
        self.state == ConnState::On
    }

    pub fn snapshot(&self) -> DeviceSnapshot {
        DeviceSnapshot {
            connected: self.connected(),
            demo: self.demo,
            idn: self.idn.clone(),
            reading: if self.connected() { self.reading.clone() } else { None },
            reading_time: self.reading_time,
            system: self.system.clone(),
            screen: self.screen.clone(),
        }
    }
}

#[derive(Debug, Clone)]
pub enum SessionEvent {
    /// Every new reading (recorder, trend, alarms, servers).
    Reading(Box<MeterReading>, SystemTime),
    /// The meter went away (unplugged, switched off).
    Lost,
}

pub type Notify = Arc<dyn Fn() + Send + Sync>;

struct Current {
    generation: u64,
    link: Link,
    caps: Capabilities,
}

struct Inner {
    state: RwLock<SessionState>,
    current: Mutex<Option<Current>>,
    generation: AtomicU64,
    events: broadcast::Sender<SessionEvent>,
    notify: RwLock<Option<Notify>>,
    demo_fw: Mutex<SharedDemo>,
    attempt: tokio::sync::Mutex<()>,
    watch: Mutex<Option<JoinHandle<()>>>,
    poll: Mutex<Option<JoinHandle<()>>>,
    poll_interval: Duration,
    rt: tokio::runtime::Handle,
}

impl Inner {
    fn update(&self, f: impl FnOnce(&mut SessionState)) {
        f(&mut self.state.write().unwrap());
        self.ping();
    }

    fn ping(&self) {
        let n = self.notify.read().unwrap().clone();
        if let Some(n) = n {
            n();
        }
    }

    fn is_current(&self, generation: u64) -> bool {
        self.current.lock().unwrap().as_ref().is_some_and(|c| c.generation == generation)
    }

    fn deliver(&self, r: MeterReading) {
        let now = SystemTime::now();
        self.update(|s| {
            let at = Instant::now();
            if let Some(last) = s.last_reading_at {
                let dt = at.duration_since(last).as_secs_f64();
                if dt > 0.0 {
                    s.rate = if s.rate == 0.0 { 1.0 / dt } else { s.rate * 0.8 + 0.2 / dt };
                }
            }
            s.last_reading_at = Some(at);
            s.reading = Some(r.clone());
            s.reading_time = Some(now);
        });
        let _ = self.events.send(SessionEvent::Reading(Box::new(r), now));
    }

    fn stream_line(&self, generation: u64, line: &str) {
        if !self.is_current(generation) {
            return;
        }
        if let Some(r) = MeterReading::parse_meas_all(line) {
            self.deliver(r);
        }
    }

    fn dropped(&self, generation: u64, lost: bool) {
        {
            let mut cur = self.current.lock().unwrap();
            if !cur.as_ref().is_some_and(|c| c.generation == generation) {
                return;
            }
            *cur = None;
        }
        if let Some(p) = self.poll.lock().unwrap().take() {
            p.abort();
        }
        self.update(|s| {
            s.idn = None;
            s.caps = Capabilities::default();
            s.screen.clear();
            s.reading = None;
            s.reading_time = None;
            s.system = None;
            s.streaming = false;
            s.rate = 0.0;
            s.last_reading_at = None;
            s.state = ConnState::Off;
        });
        if lost {
            let _ = self.events.send(SessionEvent::Lost);
        }
    }

    fn current_link(&self) -> Option<(Link, Capabilities)> {
        self.current.lock().unwrap().as_ref().map(|c| (c.link.clone(), c.caps))
    }
}

/// Cheap to clone; all clones share one connection.
#[derive(Clone)]
pub struct Session {
    inner: Arc<Inner>,
}

impl Session {
    pub fn new(rt: tokio::runtime::Handle, demo: bool) -> Self {
        Self::with_interval(rt, demo, Duration::from_millis(220))
    }

    pub fn with_interval(rt: tokio::runtime::Handle, demo: bool, poll_interval: Duration) -> Self {
        let (events, _) = broadcast::channel(1024);
        Session {
            inner: Arc::new(Inner {
                state: RwLock::new(SessionState { demo, ..Default::default() }),
                current: Mutex::new(None),
                generation: AtomicU64::new(0),
                events,
                notify: RwLock::new(None),
                demo_fw: Mutex::new(Arc::new(Mutex::new(DemoFirmware::default()))),
                attempt: tokio::sync::Mutex::new(()),
                watch: Mutex::new(None),
                poll: Mutex::new(None),
                poll_interval,
                rt,
            }),
        }
    }

    pub fn runtime(&self) -> &tokio::runtime::Handle {
        &self.inner.rt
    }

    /// Runs `fut` on the session's runtime (for the UI, which is not async).
    pub fn spawn<F>(&self, fut: F) -> JoinHandle<F::Output>
    where
        F: std::future::Future + Send + 'static,
        F::Output: Send + 'static,
    {
        self.inner.rt.spawn(fut)
    }

    /// Called after every state change (the UI repaints).
    pub fn set_notify(&self, f: Option<Notify>) {
        *self.inner.notify.write().unwrap() = f;
    }

    pub fn subscribe(&self) -> broadcast::Receiver<SessionEvent> {
        self.inner.events.subscribe()
    }

    pub fn state(&self) -> SessionState {
        self.inner.state.read().unwrap().clone()
    }

    /// Reads the state without cloning all of it.
    pub fn with_state<T>(&self, f: impl FnOnce(&SessionState) -> T) -> T {
        f(&self.inner.state.read().unwrap())
    }

    pub fn connected(&self) -> bool {
        self.with_state(SessionState::connected)
    }

    pub fn caps(&self) -> Capabilities {
        self.with_state(|s| s.caps)
    }

    pub fn snapshot(&self) -> DeviceSnapshot {
        self.with_state(SessionState::snapshot)
    }

    pub fn demo(&self) -> bool {
        self.with_state(|s| s.demo)
    }

    pub fn set_demo(&self, demo: bool) {
        if self.demo() == demo {
            return;
        }
        self.inner.update(|s| s.demo = demo);
        let me = self.clone();
        self.spawn(async move { me.reconnect().await });
    }

    /// The demo meter's firmware (DEMO:SIGNAL and tests).
    pub fn demo_device(&self) -> SharedDemo {
        self.inner.demo_fw.lock().unwrap().clone()
    }

    pub fn runner(&self) -> SessionRunner {
        SessionRunner { inner: Arc::downgrade(&self.inner) }
    }

    /// Keeps looking for the meter while disconnected.
    pub fn start_watching(&self) {
        let mut w = self.inner.watch.lock().unwrap();
        if w.is_some() {
            return;
        }
        let me = self.clone();
        *w = Some(self.spawn(async move {
            loop {
                if me.with_state(|s| s.state == ConnState::Off) {
                    me.connect().await;
                }
                tokio::time::sleep(Duration::from_millis(1500)).await;
            }
        }));
    }

    pub fn stop_watching(&self) {
        if let Some(w) = self.inner.watch.lock().unwrap().take() {
            w.abort();
        }
    }

    /// True when connected. Concurrent calls share one attempt.
    pub async fn connect(&self) -> bool {
        if self.connected() {
            return true;
        }
        let _g = self.inner.attempt.lock().await;
        if self.connected() {
            return true;
        }
        self.try_connect().await
    }

    async fn try_connect(&self) -> bool {
        let inner = &self.inner;
        let demo = self.demo();
        let (transport, path): (Arc<dyn Transport>, String) = if demo {
            (Arc::new(DemoTransport::new(self.demo_device())), "demo".into())
        } else {
            match find_openscope() {
                Some(info) => (Arc::new(SerialTransport::new(&info.path)), info.path),
                None => return false,
            }
        };
        inner.update(|s| {
            s.state = ConnState::Connecting;
            s.port_path = path;
        });
        let generation = inner.generation.fetch_add(1, Ordering::SeqCst) + 1;
        let link = Link::new(transport, LinkOptions::default());
        let weak: Weak<Inner> = Arc::downgrade(inner);
        let w2 = weak.clone();
        let opened = link.open(
            Some(Arc::new(move |line: String| {
                if let Some(i) = weak.upgrade() {
                    i.stream_line(generation, &line);
                }
            })),
            Some(Box::new(move || {
                if let Some(i) = w2.upgrade() {
                    // not from inside the link's lock: hop onto the runtime
                    let rt = i.rt.clone();
                    rt.spawn(async move { i.dropped(generation, true) });
                }
            })),
        );
        let idn = match opened {
            Ok(()) => match link.resync().await {
                Ok(line) => Idn::parse(&line).ok_or_else(|| Error::Protocol("not an OpenScope device".into())),
                Err(e) => Err(e),
            },
            Err(e) => Err(e),
        };
        let idn = match idn {
            Ok(idn) => idn,
            Err(e) => {
                link.close();
                inner.update(|s| {
                    s.state = ConnState::Off;
                    s.last_error = Some(e.to_string());
                });
                return false;
            }
        };
        let caps = Capabilities::new(Some(&idn));
        *inner.current.lock().unwrap() = Some(Current { generation, link: link.clone(), caps });
        let mut streaming = false;
        if caps.u8 {
            streaming = link.command(&cmd::stream(true)).await.map(|r| !is_error_reply(&r)).unwrap_or(false);
        }
        let mut system = None;
        if caps.raw_and_sys {
            if let Ok(line) = link.command(cmd::SYS).await {
                system = SystemInfo::parse(&line);
            }
        }
        inner.update(|s| {
            s.idn = Some(idn);
            s.caps = caps;
            s.streaming = streaming;
            if system.is_some() {
                s.system = system;
            }
            s.last_error = None;
            s.state = ConnState::On;
        });
        let me = self.clone();
        *inner.poll.lock().unwrap() = Some(self.spawn(async move { me.poll_loop(generation, link).await }));
        true
    }

    pub async fn disconnect(&self) {
        let cur = self.inner.current.lock().unwrap().as_ref().map(|c| (c.generation, c.link.clone()));
        if let Some((generation, link)) = cur {
            self.inner.dropped(generation, false);
            link.close();
        }
    }

    pub async fn reconnect(&self) {
        self.disconnect().await;
        *self.inner.demo_fw.lock().unwrap() = Arc::new(Mutex::new(DemoFirmware::default()));
        self.connect().await;
    }

    fn set_screen(&self, s: &str) {
        if !is_error_reply(s) && self.with_state(|st| st.screen != s) {
            let s = s.to_string();
            self.inner.update(|st| st.screen = s);
        }
    }

    async fn poll_loop(&self, generation: u64, link: Link) {
        let inner = &self.inner;
        let mut i: u64 = 0;
        while inner.is_current(generation) {
            let started = Instant::now();
            let (streaming, caps) = self.with_state(|s| (s.streaming, s.caps));
            let step: Result<()> = async {
                if streaming {
                    // Readings arrive by themselves; the screen (and, off the
                    // multimeter, the "not on DMM" state) and SYS? are polled.
                    let s = link.command(cmd::SCREEN).await?;
                    self.set_screen(&s);
                    // The firmware streams a reading only when it changes: off the
                    // multimeter, and when a steady value has been quiet for a
                    // second, ask for it.
                    let (screen, quiet) = self.with_state(|s| {
                        let quiet = s.reading_time.is_none_or(|t| t.elapsed().map_or(true, |d| d.as_secs_f64() > 1.0));
                        (s.screen.clone(), quiet)
                    });
                    if screen != "DMM" || quiet {
                        if let Some(r) = MeterReading::parse_meas_all(&link.command(cmd::MEAS_ALL).await?) {
                            inner.deliver(r);
                        }
                    }
                    if i.is_multiple_of(20) {
                        if let Some(sys) = SystemInfo::parse(&link.command(cmd::SYS).await?) {
                            inner.update(|s| s.system = Some(sys));
                        }
                    }
                    return Ok(());
                }
                if i.is_multiple_of(8) {
                    let s = link.command(cmd::SCREEN).await?;
                    self.set_screen(&s);
                }
                if i.is_multiple_of(40) && caps.raw_and_sys {
                    if let Some(sys) = SystemInfo::parse(&link.command(cmd::SYS).await?) {
                        inner.update(|s| s.system = Some(sys));
                    }
                }
                if caps.meas_all {
                    if let Some(r) = MeterReading::parse_meas_all(&link.command(cmd::MEAS_ALL).await?) {
                        inner.deliver(r);
                    }
                } else if let Some(r) = self.read_legacy(&link).await? {
                    inner.deliver(r);
                }
                Ok(())
            }
            .await;
            if step.is_err() && link.is_closed() {
                break;
            }
            // timeouts: the link resynchronises itself
            i += 1;
            let period = if streaming { Duration::from_millis(500) } else { inner.poll_interval };
            tokio::time::sleep(period.saturating_sub(started.elapsed())).await;
        }
    }

    /// Firmware before u3: MEAS? + MEAS:STAT?.
    async fn read_legacy(&self, link: &Link) -> Result<Option<MeterReading>> {
        let Some(mut m) = parse_meas(&link.command(cmd::MEAS).await?) else { return Ok(None) };
        m.stats = parse_stats(&link.command(cmd::STATS).await?);
        if m.mode.is_empty() {
            m.mode = link.command(cmd::MODE).await?;
        }
        m.dmm = self.with_state(|s| s.screen == "DMM");
        Ok(Some(m))
    }

    // ---- commands ----

    pub async fn send(&self, text: &str) -> Result<String> {
        let reply = self.runner().command(text).await?;
        if let Some(rest) = text.strip_prefix("SCREEN ") {
            if let Some(s) = rest.split(' ').next_back() {
                let s = s.to_string();
                self.inner.update(|st| st.screen = s);
            }
        }
        Ok(reply)
    }

    pub async fn block(&self, text: &str) -> Result<Vec<u8>> {
        self.runner().block(text).await
    }

    /// The device screen; compressed transfer on u8+.
    pub async fn screenshot(&self) -> Result<RgbaImage> {
        if self.caps().u8 {
            decode_rle565(&self.block(cmd::SCREENSHOT_RLE).await?)
        } else {
            decode_bmp(&self.block(cmd::SCREENSHOT).await?)
        }
    }

    pub async fn wave(&self) -> Result<(WaveCapture, Vec<u8>)> {
        let data = self.block(cmd::WAVE).await?;
        let w = WaveCapture::parse_csv(&String::from_utf8_lossy(&data))
            .ok_or_else(|| Error::Protocol("bad waveform data".into()))?;
        Ok((w, data))
    }

    pub async fn bode(&self) -> Result<(Vec<BodePoint>, Vec<u8>)> {
        let data = self.block(cmd::BODE).await?;
        Ok((BodePoint::parse_csv(&String::from_utf8_lossy(&data)).unwrap_or_default(), data))
    }

    pub async fn gen(&self) -> Result<Option<GenState>> {
        Ok(GenState::parse(&self.send(cmd::GEN).await?))
    }

    pub async fn device_log(&self, action: LogAction) -> Result<Option<LogState>> {
        match action {
            LogAction::Start(s) => {
                self.send(&cmd::log_start(s)).await?;
            }
            LogAction::Stop => {
                self.send(cmd::LOG_STOP).await?;
            }
            LogAction::Status => {}
        }
        Ok(LogState::parse(&self.send(cmd::LOG).await?))
    }

    /// Arbitrary waveform upload (u9): 0..255 samples; `save` also stores it as
    /// ARB_nn.CSV on the meter's drive. Returns the saved name or "".
    pub async fn upload_arb(
        &self,
        bytes: &[u8],
        save: bool,
        progress: Option<&(dyn Fn(f64) + Send + Sync)>,
    ) -> Result<String> {
        if !self.caps().u9 {
            return Err(Error::Protocol("firmware u9 or newer needed".into()));
        }
        let lines = cmd::arb_upload(bytes)?;
        for (k, line) in lines.iter().enumerate() {
            self.send(line).await?;
            if let Some(p) = progress {
                p((k + 1) as f64 / lines.len() as f64);
            }
        }
        if !save {
            return Ok(String::new());
        }
        let reply = self.send(cmd::ARB_SAVE).await?;
        Ok(match reply.strip_prefix("OK") {
            Some(rest) => rest.trim().to_string(),
            None => reply,
        })
    }

    pub async fn arb(&self) -> Result<Option<ArbState>> {
        Ok(ArbState::parse(&self.send(cmd::ARB).await?))
    }

    pub async fn enter_bootloader(&self) -> Result<String> {
        if !self.caps().bootloader {
            return Err(Error::Protocol("unsupported on this hardware".into()));
        }
        let reply = self.send(cmd::BOOTLOADER).await?;
        self.disconnect().await;
        Ok(reply)
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LogAction {
    Status,
    Start(i64),
    Stop,
}

/// Command access to whichever meter the session is connected to (servers,
/// scripts). Holds the session weakly.
#[derive(Clone)]
pub struct SessionRunner {
    inner: Weak<Inner>,
}

impl SessionRunner {
    fn link(&self) -> Result<(Link, Capabilities)> {
        self.inner.upgrade().and_then(|i| i.current_link()).ok_or(Error::NotConnected)
    }

    pub fn capabilities(&self) -> Capabilities {
        self.link().map(|(_, c)| c).unwrap_or_default()
    }
}

#[async_trait]
impl CommandRunner for SessionRunner {
    /// Sends a command; returns the reply, fails with the ERR text.
    async fn command(&self, text: &str) -> Result<String> {
        let (link, _) = self.link()?;
        let reply = link.command(text).await?;
        if is_error_reply(&reply) {
            return Err(Error::Device(reply[3..].trim().to_string()));
        }
        Ok(reply)
    }

    async fn block(&self, text: &str) -> Result<Vec<u8>> {
        let (link, _) = self.link()?;
        match link.block(text).await {
            Err(e @ Error::TextInsteadOfBlock(_)) => Err(Error::Device(e.to_string())),
            other => other,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test(flavor = "multi_thread")]
    async fn session_with_demo_meter() {
        let session = Session::new(tokio::runtime::Handle::current(), true);
        assert!(session.connect().await);
        let st = session.state();
        assert_eq!(st.state, ConnState::On);
        assert!(st.caps.u9);
        assert!(st.streaming);
        let mut events = session.subscribe();
        let got = tokio::time::timeout(Duration::from_secs(3), async {
            loop {
                if let Ok(SessionEvent::Reading(r, _)) = events.recv().await {
                    if r.mode == "DCV" {
                        return r;
                    }
                }
            }
        })
        .await
        .expect("streamed reading");
        assert_eq!(got.unit, "V");
        assert_eq!(session.state().reading.unwrap().unit, "V");
        session.send(&cmd::set_screen("SCOPE")).await.unwrap();
        let (w, _) = session.wave().await.unwrap();
        assert_eq!(w.ch1.len(), 2048);
        assert_eq!(session.screenshot().await.unwrap().width, 320);
        assert_eq!(session.gen().await.unwrap().unwrap().wave, "SINE");
        let samples: Vec<u8> = (0..64u8).map(|i| i * 4).collect();
        assert_eq!(session.upload_arb(&samples, true, None).await.unwrap(), "ARB_01.CSV");
        assert_eq!(session.send("BOGUS").await, Err(Error::Device("unknown command, try HELP".into())));
        session.disconnect().await;
        assert_eq!(session.state().state, ConnState::Off);
    }
}
