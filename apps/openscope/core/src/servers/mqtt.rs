// Minimal MQTT 3.1.1 publisher: CONNECT with a last will, PUBLISH at QoS 0,
// PINGREQ keep-alive, DISCONNECT, and reconnect with back-off. Topics:
//   <prefix>/online   "true" / "false" (retained; "false" is the last will)
//   <prefix>/reading  every multimeter reading as JSON
//   <prefix>/status   connection, device and battery as JSON (retained)
//
// A port of the Swift client onto tokio rather than rumqttc: the states the
// settings view shows (connecting / on / waiting with the broker's reason),
// the back-off, "offline" before a clean DISCONNECT and the retained status
// resent on every reconnect are ours; QoS 0 publishing needs nothing more.
// TLS (port 8883) is rustls with the ring backend and the system's roots.
use super::support::{io_error_text, json_string, ReadingPayload};
use crate::protocol::replies::MeterReading;
use crate::snapshot::DeviceSnapshot;
use serde::Serialize;
use std::sync::{Arc, Mutex, Weak};
use std::time::{Duration, Instant, SystemTime};
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};
use tokio::net::TcpStream;
use tokio::runtime::Handle;
use tokio::sync::mpsc;
use tokio::task::JoinHandle;

#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum MqttError {
    #[error("string too long")]
    StringTooLong,
    #[error("packet too large")]
    PacketTooLarge,
    #[error("bad topic")]
    BadTopic,
    #[error("{0}")]
    BadConfig(String),
}

/// One MQTT control packet split off a byte stream.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MqttFrame {
    /// Packet type (1 CONNECT, 2 CONNACK, 3 PUBLISH, 12 PINGREQ, 13 PINGRESP, 14 DISCONNECT).
    pub kind: u8,
    pub flags: u8,
    pub body: Vec<u8>,
}

/// What `packet::parse` split off a buffer.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Parsed {
    pub packets: Vec<MqttFrame>,
    /// The bytes of an incomplete packet.
    pub rest: Vec<u8>,
    /// A length field with 5 continuation bytes.
    pub malformed: bool,
}

/// The last will: published by the broker when the connection drops.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Will {
    pub topic: String,
    pub payload: String,
    pub retain: bool,
}

/// Pure MQTT 3.1.1 packet encoders and the stream splitter.
pub mod packet {
    use super::{MqttError, MqttFrame, Parsed, Will};

    /// Largest remaining length the 4-byte encoding can carry.
    pub const MAX_REMAINING_LENGTH: usize = 268_435_455;
    pub const PING: [u8; 2] = [0xC0, 0x00];
    pub const DISCONNECT: [u8; 2] = [0xE0, 0x00];

    /// The variable-length "remaining length" field.
    pub fn remaining_length(n: usize) -> Result<Vec<u8>, MqttError> {
        if n > MAX_REMAINING_LENGTH {
            return Err(MqttError::PacketTooLarge);
        }
        let mut n = n;
        let mut out = Vec::new();
        loop {
            let mut b = (n % 128) as u8;
            n /= 128;
            if n > 0 {
                b |= 0x80;
            }
            out.push(b);
            if n == 0 {
                return Ok(out);
            }
        }
    }

    /// A UTF-8 string with its 16-bit big-endian length.
    fn string(s: &str) -> Result<Vec<u8>, MqttError> {
        let b = s.as_bytes();
        if b.len() > 0xFFFF {
            return Err(MqttError::StringTooLong);
        }
        let mut out = vec![(b.len() >> 8) as u8, (b.len() & 0xFF) as u8];
        out.extend_from_slice(b);
        Ok(out)
    }

    fn packet(kind: u8, flags: u8, body: &[u8]) -> Result<Vec<u8>, MqttError> {
        let mut out = vec![(kind << 4) | (flags & 0x0F)];
        out.extend(remaining_length(body.len())?);
        out.extend_from_slice(body);
        Ok(out)
    }

    /// CONNECT. The password is sent only together with a user name.
    pub fn connect(
        client_id: &str,
        username: &str,
        password: &str,
        keepalive: u16,
        will: Option<&Will>,
        clean: bool,
    ) -> Result<Vec<u8>, MqttError> {
        let mut flags: u8 = if clean { 0x02 } else { 0 };
        let mut payload = string(client_id)?;
        if let Some(will) = will {
            flags |= 0x04 | if will.retain { 0x20 } else { 0 };
            payload.extend(string(&will.topic)?);
            payload.extend(string(&will.payload)?);
        }
        if !username.is_empty() {
            flags |= 0x80;
            payload.extend(string(username)?);
            if !password.is_empty() {
                flags |= 0x40;
                payload.extend(string(password)?);
            }
        }
        let mut body = string("MQTT")?;
        body.extend([4, flags, (keepalive >> 8) as u8, (keepalive & 0xFF) as u8]);
        body.extend(payload);
        packet(1, 0, &body)
    }

    /// PUBLISH at QoS 0. Topics with wildcards (# +) are refused.
    pub fn publish(topic: &str, payload: &str, retain: bool) -> Result<Vec<u8>, MqttError> {
        if topic.is_empty() || topic.contains(['#', '+']) {
            return Err(MqttError::BadTopic);
        }
        let mut body = string(topic)?;
        body.extend_from_slice(payload.as_bytes());
        packet(3, u8::from(retain), &body)
    }

    /// Splits `buffer` into complete packets.
    pub fn parse(buf: &[u8]) -> Parsed {
        let mut packets = Vec::new();
        let mut pos = 0;
        let mut malformed = false;
        while buf.len() - pos >= 2 {
            let (mut mult, mut len, mut k, mut i, mut ok) = (1usize, 0usize, pos + 1, 0, false);
            while i < 4 && k < buf.len() {
                len += (buf[k] & 0x7F) as usize * mult;
                mult *= 128;
                let more = buf[k] & 0x80 != 0;
                k += 1;
                i += 1;
                if !more {
                    ok = true;
                    break;
                }
            }
            if !ok {
                if i == 4 {
                    malformed = true;
                }
                break;
            }
            if buf.len() < k + len {
                break;
            }
            packets.push(MqttFrame { kind: buf[pos] >> 4, flags: buf[pos] & 0x0F, body: buf[k..k + len].to_vec() });
            pos = k + len;
        }
        Parsed { packets, rest: buf[pos..].to_vec(), malformed }
    }

    const CONNACK_ERRORS: [&str; 6] = [
        "",
        "unacceptable protocol version",
        "client id rejected",
        "server unavailable",
        "bad user name or password",
        "not authorised",
    ];

    /// Text for a CONNACK return code.
    pub fn connack_error(code: u8) -> String {
        match CONNACK_ERRORS.get(code as usize) {
            Some(s) => s.to_string(),
            None => format!("refused ({code})"),
        }
    }
}

/// Broker settings for `MqttPublisher::start`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MqttConfig {
    pub host: String,
    /// None or 0: 1883, or 8883 with TLS.
    pub port: Option<u16>,
    pub tls: bool,
    /// Topic prefix; trailing slashes are removed. Empty means "openscope".
    pub prefix: String,
    pub username: String,
    pub password: String,
    /// None: a random "openscope-xxxxxxxx".
    pub client_id: Option<String>,
    /// Seconds, clamped to 5..=600.
    pub keepalive: i64,
    /// Retain the reading messages.
    pub retain: bool,
}

impl MqttConfig {
    /// Port by TLS, prefix "openscope", no login, keep-alive 30 s.
    pub fn new(host: &str) -> Self {
        MqttConfig {
            host: host.into(),
            port: None,
            tls: false,
            prefix: "openscope".into(),
            username: String::new(),
            password: String::new(),
            client_id: None,
            keepalive: 30,
            retain: false,
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum MqttState {
    #[default]
    Off,
    Connecting,
    On,
    /// Disconnected, retrying after a delay; `MqttStatus::error` says why.
    Waiting,
}

/// What the publisher is doing, for the settings view.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct MqttStatus {
    pub state: MqttState,
    /// Last error ("bad user name or password", "connection refused", ...).
    pub error: String,
    /// PUBLISH packets sent through `publish`.
    pub sent: usize,
    /// "host:port", empty when off.
    pub broker: String,
}

/// `<prefix>/status` payload: connection, device and battery (nulls kept).
#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MqttDeviceStatus {
    pub connected: bool,
    pub version: Option<String>,
    pub hw: Option<String>,
    pub screen: String,
    pub battery_pct: Option<i64>,
    pub charging: Option<bool>,
}

impl MqttDeviceStatus {
    pub fn new(s: &DeviceSnapshot) -> Self {
        MqttDeviceStatus {
            connected: s.connected,
            version: s.idn.as_ref().map(|i| i.version.clone()),
            hw: s.idn.as_ref().map(|i| i.hw.clone()),
            screen: s.screen.clone(),
            battery_pct: s.system.as_ref().map(|s| s.battery_pct),
            charging: s.system.as_ref().map(|s| s.charging),
        }
    }
}

/// Called (in order, on a runtime task) on every state change.
pub type MqttChange = Arc<dyn Fn(MqttStatus) + Send + Sync>;

/// Received bytes kept while waiting for the rest of a packet.
const MAX_RECEIVE_BUFFER: usize = 65536;

#[derive(Clone)]
struct Settings {
    host: String,
    port: u16,
    tls: bool,
    prefix: String,
    username: String,
    password: String,
    client_id: String,
    keepalive: u64,
    retain: bool,
}

impl Settings {
    fn topic(&self, name: &str) -> String {
        format!("{}/{name}", self.prefix)
    }
}

enum Out {
    Packet(Vec<u8>),
    /// Flush, close the connection and end.
    Close,
}

struct Conn {
    id: u64,
    tx: mpsc::UnboundedSender<Out>,
    task: JoinHandle<()>,
}

struct State {
    settings: Option<Settings>,
    conn: Option<Conn>,
    next_id: u64,
    state: MqttState,
    error: String,
    sent: usize,
    retry: Duration,
    retry_task: Option<JoinHandle<()>>,
    last_status: Option<String>,
}

struct Inner {
    rt: Handle,
    retry_initial: Duration,
    retry_max: Duration,
    st: Mutex<State>,
    on_change: Mutex<Option<MqttChange>>,
    changes: mpsc::UnboundedSender<MqttStatus>,
}

/// The MQTT publisher (port of the Swift `MQTTPublisher`). Thread-safe; all
/// methods can be called from any thread.
pub struct MqttPublisher {
    inner: Arc<Inner>,
}

impl Drop for MqttPublisher {
    fn drop(&mut self) {
        self.stop();
    }
}

impl MqttPublisher {
    /// Reconnects after 1 s, doubling up to 60 s. Tasks run on `rt`.
    pub fn new(rt: Handle) -> Self {
        Self::with_retry(rt, Duration::from_secs(1), Duration::from_secs(60))
    }

    /// `retry_initial`: first reconnect delay; doubles up to `retry_max`.
    pub fn with_retry(rt: Handle, retry_initial: Duration, retry_max: Duration) -> Self {
        let (changes, mut rx) = mpsc::unbounded_channel::<MqttStatus>();
        let inner = Arc::new(Inner {
            rt: rt.clone(),
            retry_initial,
            retry_max,
            st: Mutex::new(State {
                settings: None,
                conn: None,
                next_id: 0,
                state: MqttState::Off,
                error: String::new(),
                sent: 0,
                retry: retry_initial,
                retry_task: None,
                last_status: None,
            }),
            on_change: Mutex::new(None),
            changes,
        });
        let weak = Arc::downgrade(&inner);
        rt.spawn(async move {
            while let Some(s) = rx.recv().await {
                let Some(inner) = weak.upgrade() else { return };
                let f = inner.on_change.lock().unwrap().clone();
                if let Some(f) = f {
                    f(s);
                }
            }
        });
        MqttPublisher { inner }
    }

    /// Called on every state change, in order, from a runtime task; it may
    /// call back into the publisher.
    pub fn set_on_change(&self, f: Option<MqttChange>) {
        *self.inner.on_change.lock().unwrap() = f;
    }

    /// The current state.
    pub fn status(&self) -> MqttStatus {
        status_of(&self.inner.st.lock().unwrap())
    }

    /// Connects to the broker (stopping any earlier connection) and keeps
    /// reconnecting until `stop()`. Fails for a missing host or a prefix with
    /// wildcards.
    pub fn start(&self, config: &MqttConfig) -> Result<MqttStatus, MqttError> {
        let mut st = self.inner.st.lock().unwrap();
        self.inner.stop_locked(&mut st);
        let mut prefix = if config.prefix.is_empty() { "openscope" } else { config.prefix.as_str() };
        prefix = prefix.trim_end_matches('/');
        let host = config.host.trim_matches(|c: char| c == ' ' || c == '\t');
        if host.is_empty() || prefix.is_empty() || prefix.contains(['#', '+']) {
            return Err(MqttError::BadConfig("host and a topic prefix without # or + are required".into()));
        }
        let port = match config.port {
            Some(p) if p != 0 => p,
            _ if config.tls => 8883,
            _ => 1883,
        };
        st.settings = Some(Settings {
            host: host.into(),
            port,
            tls: config.tls,
            prefix: prefix.into(),
            username: config.username.clone(),
            password: config.password.clone(),
            client_id: config.client_id.clone().filter(|c| !c.is_empty()).unwrap_or_else(random_client_id),
            keepalive: config.keepalive.clamp(5, 600) as u64,
            retain: config.retain,
        });
        st.retry = self.inner.retry_initial;
        self.inner.open(&mut st);
        Ok(status_of(&st))
    }

    /// Says "offline", disconnects cleanly and stops reconnecting.
    pub fn stop(&self) {
        self.inner.stop_locked(&mut self.inner.st.lock().unwrap());
    }

    /// Publishes `payload` to `<prefix>/<name>` (`retain`: None uses the
    /// configured setting); false when not connected.
    pub fn publish(&self, name: &str, payload: &str, retain: Option<bool>) -> bool {
        publish_locked(&mut self.inner.st.lock().unwrap(), name, payload, retain)
    }

    /// Publishes a reading to `<prefix>/reading` (retained when configured).
    pub fn reading(&self, payload: &ReadingPayload) -> bool {
        self.publish("reading", &json_string(payload), None)
    }

    /// Publishes `reading`, measured at `time`.
    pub fn reading_at(&self, reading: &MeterReading, time: SystemTime) -> bool {
        self.reading(&ReadingPayload::new(reading, time))
    }

    /// Publishes the retained `<prefix>/status`. The last one is kept and sent
    /// again on every (re)connect, also when it was set while offline.
    pub fn status_update<T: Serialize + ?Sized>(&self, value: &T) -> bool {
        let text = json_string(value);
        let mut st = self.inner.st.lock().unwrap();
        st.last_status = Some(text.clone());
        publish_locked(&mut st, "status", &text, Some(true))
    }

    /// Publishes the status of `snapshot` (see `MqttDeviceStatus`).
    pub fn device_status(&self, snapshot: &DeviceSnapshot) -> bool {
        self.status_update(&MqttDeviceStatus::new(snapshot))
    }
}

fn random_client_id() -> String {
    format!("openscope-{:08x}", rand::random::<u32>())
}

fn status_of(st: &State) -> MqttStatus {
    MqttStatus {
        state: st.state,
        error: st.error.clone(),
        sent: st.sent,
        broker: st.settings.as_ref().map(|s| format!("{}:{}", s.host, s.port)).unwrap_or_default(),
    }
}

fn publish_locked(st: &mut State, name: &str, payload: &str, retain: Option<bool>) -> bool {
    if st.state != MqttState::On {
        return false;
    }
    let (Some(conn), Some(s)) = (&st.conn, &st.settings) else { return false };
    let Ok(p) = packet::publish(&s.topic(name), payload, retain.unwrap_or(s.retain)) else { return false };
    if conn.tx.send(Out::Packet(p)).is_err() {
        return false;
    }
    st.sent += 1;
    true
}

impl Inner {
    fn set_state(&self, st: &mut State, state: MqttState, error: Option<&str>) {
        st.state = state;
        if let Some(e) = error {
            st.error = e.into();
        }
        let _ = self.changes.send(status_of(st));
    }

    fn stop_locked(&self, st: &mut State) {
        if let Some(t) = st.retry_task.take() {
            t.abort();
        }
        if let Some(conn) = st.conn.take() {
            if st.state == MqttState::On {
                if let Some(s) = &st.settings {
                    // a clean DISCONNECT suppresses the will, so say "offline" first
                    if let Ok(off) = packet::publish(&s.topic("online"), "false", true) {
                        let _ = conn.tx.send(Out::Packet(off));
                    }
                }
            }
            let _ = conn.tx.send(Out::Packet(packet::DISCONNECT.to_vec()));
            let _ = conn.tx.send(Out::Close);
            let task = conn.task;
            self.rt.spawn(async move {
                tokio::time::sleep(Duration::from_secs(1)).await;
                task.abort(); // still connecting, or the broker does not read
            });
        }
        st.settings = None;
        if st.state != MqttState::Off {
            self.set_state(st, MqttState::Off, Some(""));
        }
    }

    fn open(self: &Arc<Self>, st: &mut State) {
        let Some(s) = st.settings.clone() else { return };
        self.set_state(st, MqttState::Connecting, Some(""));
        st.next_id += 1;
        let id = st.next_id;
        let (tx, rx) = mpsc::unbounded_channel();
        let task = self.rt.spawn(run_connection(Arc::downgrade(self), id, s, rx));
        st.conn = Some(Conn { id, tx, task });
    }

    /// The connection `id` ended with `message`: wait, then reconnect.
    fn fail(self: &Arc<Self>, id: u64, message: &str) {
        let mut st = self.st.lock().unwrap();
        if st.conn.as_ref().map(|c| c.id) != Some(id) {
            return;
        }
        st.error = message.into();
        st.conn = None;
        if st.settings.is_none() {
            self.set_state(&mut st, MqttState::Off, Some(""));
            return;
        }
        let e = if st.error.is_empty() { "connection closed".to_string() } else { st.error.clone() };
        self.set_state(&mut st, MqttState::Waiting, Some(&e));
        if let Some(t) = st.retry_task.take() {
            t.abort();
        }
        let delay = st.retry;
        let weak = Arc::downgrade(self);
        st.retry_task = Some(self.rt.spawn(async move {
            tokio::time::sleep(delay).await;
            let Some(inner) = weak.upgrade() else { return };
            let mut st = inner.st.lock().unwrap();
            st.retry_task = None;
            if st.settings.is_some() && st.conn.is_none() {
                inner.open(&mut st);
            }
        }));
        st.retry = (st.retry * 2).min(self.retry_max);
    }

    /// CONNACK accepted on connection `id`: online, and the last status again.
    fn connected(&self, id: u64) {
        let mut st = self.st.lock().unwrap();
        if st.conn.as_ref().map(|c| c.id) != Some(id) {
            return;
        }
        st.retry = self.retry_initial;
        self.set_state(&mut st, MqttState::On, Some(""));
        let (Some(conn), Some(s)) = (&st.conn, &st.settings) else { return };
        if let Ok(p) = packet::publish(&s.topic("online"), "true", true) {
            let _ = conn.tx.send(Out::Packet(p));
        }
        if let Some(last) = &st.last_status {
            if let Ok(p) = packet::publish(&s.topic("status"), last, true) {
                let _ = conn.tx.send(Out::Packet(p));
            }
        }
    }

    fn is_on(&self, id: u64) -> bool {
        let st = self.st.lock().unwrap();
        st.state == MqttState::On && st.conn.as_ref().map(|c| c.id) == Some(id)
    }
}

trait Io: AsyncRead + AsyncWrite + Unpin + Send {}
impl<T: AsyncRead + AsyncWrite + Unpin + Send> Io for T {}

async fn dial(s: &Settings) -> Result<Box<dyn Io>, String> {
    let tcp = TcpStream::connect((s.host.as_str(), s.port)).await.map_err(|e| io_error_text(&e))?;
    let _ = tcp.set_nodelay(true);
    if !s.tls {
        return Ok(Box::new(tcp));
    }
    tls::wrap(&s.host, tcp).await
}

#[cfg(feature = "tls")]
mod tls {
    use super::Io;
    use std::sync::{Arc, OnceLock};
    use tokio::net::TcpStream;
    use tokio_rustls::rustls::{self, pki_types::ServerName, ClientConfig, RootCertStore};
    use tokio_rustls::TlsConnector;

    /// The system's trust store; Mozilla's roots when it has none.
    fn config() -> Result<Arc<ClientConfig>, String> {
        static CONFIG: OnceLock<Result<Arc<ClientConfig>, String>> = OnceLock::new();
        CONFIG
            .get_or_init(|| {
                let mut roots = RootCertStore::empty();
                roots.add_parsable_certificates(rustls_native_certs::load_native_certs().certs);
                if roots.is_empty() {
                    roots.extend(webpki_roots::TLS_SERVER_ROOTS.iter().cloned());
                }
                let provider = Arc::new(rustls::crypto::ring::default_provider());
                let config = ClientConfig::builder_with_provider(provider)
                    .with_safe_default_protocol_versions()
                    .map_err(|e| format!("TLS: {e}"))?
                    .with_root_certificates(roots)
                    .with_no_client_auth();
                Ok(Arc::new(config))
            })
            .clone()
    }

    pub(super) async fn wrap(host: &str, tcp: TcpStream) -> Result<Box<dyn Io>, String> {
        let name = ServerName::try_from(host.to_string()).map_err(|e| format!("TLS: {e}"))?;
        let stream = TlsConnector::from(config()?).connect(name, tcp).await.map_err(|e| match e.get_ref() {
            Some(inner) => format!("TLS: {inner}"),
            None => format!("TLS: {e}"),
        })?;
        Ok(Box::new(stream))
    }
}

#[cfg(not(feature = "tls"))]
mod tls {
    use super::Io;
    use tokio::net::TcpStream;

    pub(super) async fn wrap(_host: &str, _tcp: TcpStream) -> Result<Box<dyn Io>, String> {
        Err("TLS support not built in".into())
    }
}

/// One connection attempt: dial, CONNECT, then read the broker, write queued
/// packets and keep the connection alive until it fails or `Out::Close`.
async fn run_connection(inner: Weak<Inner>, id: u64, s: Settings, mut rx: mpsc::UnboundedReceiver<Out>) {
    let fail = |message: &str| {
        if let Some(i) = inner.upgrade() {
            i.fail(id, message);
        }
    };
    let keepalive = Duration::from_secs(s.keepalive);
    // Ticks every keepalive/2 from the start: PINGREQ once per keepalive while
    // connected, and gives up when the broker has been silent for 1.5
    // keepalives (no CONNACK or PINGRESP), also while still dialling.
    let tick = keepalive / 2;
    let mut ticker = tokio::time::interval_at(tokio::time::Instant::now() + tick, tick);
    let mut last_rx = Instant::now();
    let mut last_ping = Instant::now();
    let dialled = tokio::select! {
        r = dial(&s) => r,
        _ = tokio::time::sleep(keepalive.mul_f64(1.5)) => Err("broker timeout".into()),
    };
    let mut stream = match dialled {
        Ok(stream) => stream,
        Err(e) => return fail(&e),
    };
    let will = Will { topic: s.topic("online"), payload: "false".into(), retain: true };
    let connect = match packet::connect(&s.client_id, &s.username, &s.password, s.keepalive as u16, Some(&will), true) {
        Ok(p) => p,
        Err(e) => return fail(&e.to_string()),
    };
    if let Err(e) = stream.write_all(&connect).await {
        return fail(&io_error_text(&e));
    }
    let mut buf = Vec::new();
    let mut chunk = vec![0u8; 65536];
    loop {
        tokio::select! {
            r = stream.read(&mut chunk) => {
                let n = match r {
                    Ok(0) => return fail("connection closed"),
                    Ok(n) => n,
                    Err(e) => return fail(&io_error_text(&e)),
                };
                last_rx = Instant::now();
                buf.extend_from_slice(&chunk[..n]);
                let parsed = packet::parse(&buf);
                buf = parsed.rest;
                if parsed.malformed || buf.len() > MAX_RECEIVE_BUFFER {
                    return fail("bad packet from the broker");
                }
                for p in parsed.packets.iter().filter(|p| p.kind == 2) {
                    if p.body.len() < 2 {
                        return fail("bad CONNACK");
                    }
                    if p.body[1] != 0 {
                        return fail(&packet::connack_error(p.body[1]));
                    }
                    let Some(i) = inner.upgrade() else { return };
                    i.connected(id);
                    last_ping = Instant::now();
                }
            }
            out = rx.recv() => match out {
                Some(Out::Packet(p)) => {
                    if let Err(e) = stream.write_all(&p).await {
                        return fail(&io_error_text(&e));
                    }
                }
                Some(Out::Close) | None => {
                    let _ = stream.flush().await;
                    let _ = stream.shutdown().await;
                    return;
                }
            },
            _ = ticker.tick() => {
                let now = Instant::now();
                if now.duration_since(last_rx) > keepalive.mul_f64(1.5) {
                    return fail("broker timeout");
                }
                let on = inner.upgrade().is_some_and(|i| i.is_on(id));
                if on && now.duration_since(last_ping) + Duration::from_millis(50) >= keepalive {
                    last_ping = now;
                    if let Err(e) = stream.write_all(&packet::PING).await {
                        return fail(&io_error_text(&e));
                    }
                }
            }
        }
    }
}
