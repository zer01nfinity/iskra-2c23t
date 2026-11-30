// Shared plumbing for the local servers (HTTP API, SCPI socket, MQTT client):
// listener start-up, a FIFO gate that keeps one meter command in flight, the
// way the servers reach the meter, the JSON shapes they publish, error texts.
use crate::protocol::commands::CommandRunner;
use crate::protocol::replies::{MeterFlags, MeterReading, MeterStats};
use crate::session::{Session, SessionEvent};
use crate::snapshot::DeviceSnapshot;
use serde::{Deserialize, Serialize};
use serde_json::{json, Value};
use std::future::Future;
use std::sync::Arc;
use std::time::{Duration, SystemTime};
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};
use tokio::net::TcpListener;
use tokio::sync::broadcast;
use tokio::task::JoinHandle;

/// Errors from starting or configuring a server.
#[derive(Debug, Clone, PartialEq, Eq, thiserror::Error)]
pub enum ServerError {
    /// The listener could not bind (port in use, no permission, ...).
    #[error("{0}")]
    ListenFailed(String),
    /// A configuration value is out of range.
    #[error("{0}")]
    BadConfig(String),
}

/// An OS error as a short lower-case sentence ("address already in use",
/// "connection refused"), without Rust's " (os error N)" suffix.
pub fn io_error_text(e: &std::io::Error) -> String {
    let s = e.to_string();
    let s = match s.rfind(" (os error ") {
        Some(i) if s.ends_with(')') => &s[..i],
        _ => s.as_str(),
    };
    s.trim_end_matches('.').to_lowercase()
}

/// Binds a TCP listener on `host:port` (port 0: any free port).
pub(crate) async fn bind(host: &str, port: u16) -> Result<(TcpListener, u16), ServerError> {
    let listener = TcpListener::bind((host, port)).await.map_err(|e| ServerError::ListenFailed(io_error_text(&e)))?;
    let bound = listener.local_addr().map_err(|e| ServerError::ListenFailed(io_error_text(&e)))?.port();
    Ok((listener, bound))
}

/// Waits for accept loops that `stop()` aborted, so their sockets are closed
/// before a restart binds the same port again.
pub(crate) async fn reap(retired: Vec<JoinHandle<()>>) {
    for h in retired {
        let _ = h.await;
    }
}

/// Sends FIN after everything written, then reads and drops what the peer
/// still sends (at most a second), so closing does not reset the connection
/// before the peer has read the reply.
pub(crate) async fn close_gracefully<S: AsyncRead + AsyncWrite + Unpin>(mut stream: S) {
    let _ = stream.flush().await;
    let _ = stream.shutdown().await;
    let _ = tokio::time::timeout(Duration::from_secs(1), async {
        let mut sink = [0u8; 4096];
        while let Ok(n) = stream.read(&mut sink).await {
            if n == 0 {
                break;
            }
        }
    })
    .await;
}

/// A FIFO async mutex: one meter command in flight for every client of every
/// server that shares it. Clones share the gate.
#[derive(Clone, Default)]
pub struct SerialGate(Arc<tokio::sync::Mutex<()>>);

impl SerialGate {
    pub fn new() -> Self {
        Self::default()
    }

    /// Runs `operation` after everything queued before it has finished.
    pub async fn run<F: Future>(&self, operation: F) -> F::Output {
        let _turn = self.0.lock().await; // tokio's Mutex is fair: first come, first served
        operation.await
    }
}

/// The current device state, called for every request: it must be cheap and
/// thread-safe (`Session::snapshot`, or a lock-protected copy).
pub type SnapshotFn = Arc<dyn Fn() -> DeviceSnapshot + Send + Sync>;

/// How the servers reach the meter: commands through `runner`, the state
/// through `snapshot`. Readings are pushed by the app (`forward_readings`).
#[derive(Clone)]
pub struct DeviceAccess {
    pub runner: Arc<dyn CommandRunner>,
    pub snapshot: SnapshotFn,
}

impl DeviceAccess {
    pub fn new(runner: Arc<dyn CommandRunner>, snapshot: impl Fn() -> DeviceSnapshot + Send + Sync + 'static) -> Self {
        DeviceAccess { runner, snapshot: Arc::new(snapshot) }
    }

    /// Commands and state of whatever meter `session` is connected to.
    pub fn from_session(session: &Session) -> Self {
        let s = session.clone();
        DeviceAccess::new(Arc::new(session.runner()), move || s.snapshot())
    }
}

/// Calls `sink` for every reading the session delivers (until the session
/// goes away or the task is aborted): wire it to `LocalApiServer::broadcast`
/// and `MqttPublisher::reading`.
pub fn forward_readings(
    mut events: broadcast::Receiver<SessionEvent>,
    sink: impl Fn(&MeterReading, SystemTime) + Send + 'static,
) -> JoinHandle<()> {
    tokio::spawn(async move {
        loop {
            match events.recv().await {
                Ok(SessionEvent::Reading(r, t)) => sink(&r, t),
                Ok(SessionEvent::Lost) | Err(broadcast::error::RecvError::Lagged(_)) => {}
                Err(broadcast::error::RecvError::Closed) => break,
            }
        }
    })
}

// ---- JSON shapes ----

/// Milliseconds since 1970, rounded.
pub(crate) fn millis(t: SystemTime) -> i64 {
    match t.duration_since(SystemTime::UNIX_EPOCH) {
        Ok(d) => (d.as_secs_f64() * 1000.0).round() as i64,
        Err(e) => -(e.duration().as_secs_f64() * 1000.0).round() as i64,
    }
}

/// One multimeter reading as the servers publish it (HTTP API, SSE, MQTT):
/// `{"t": ms, "value", "unit", "mode", "flags", "dmm", "v": base value or null, "base", "stats"?}`.
#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct ReadingPayload {
    /// Milliseconds since 1970.
    pub t: i64,
    pub value: String,
    pub unit: String,
    pub mode: String,
    pub flags: MeterFlags,
    pub dmm: bool,
    /// The value in base units (V, A, Ω, F, °C); None for OPEN / OL / text.
    pub v: Option<f64>,
    pub base: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub stats: Option<MeterStats>,
}

impl ReadingPayload {
    pub fn new(reading: &MeterReading, time: SystemTime) -> Self {
        ReadingPayload {
            t: millis(time),
            value: reading.value.clone(),
            unit: reading.unit.clone(),
            mode: reading.mode.clone(),
            flags: reading.flags.clone(),
            dmm: reading.dmm,
            v: reading.base_value().filter(|v| v.is_finite()),
            base: reading.base_unit(),
            stats: reading.stats.clone(),
        }
    }
}

fn snapshot_reading(s: &DeviceSnapshot) -> Option<ReadingPayload> {
    s.reading.as_ref().map(|r| ReadingPayload::new(r, s.reading_time.unwrap_or_else(SystemTime::now)))
}

/// `/api/state`: `{"connected", "demo", "idn", "reading", "screen", "system"}` (nulls kept).
pub fn state_payload(s: &DeviceSnapshot) -> Value {
    json!({
        "connected": s.connected,
        "demo": s.demo,
        "idn": s.idn,
        "reading": snapshot_reading(s),
        "screen": s.screen,
        "system": s.system,
    })
}

/// `/api/reading`: `{"connected", "reading"}`.
pub fn reading_response(s: &DeviceSnapshot) -> Value {
    json!({ "connected": s.connected, "reading": snapshot_reading(s) })
}

/// Whole doubles as integers ("80", not "80.0"), as the Swift and JavaScript
/// encoders print them.
fn whole_numbers(v: &mut Value) {
    match v {
        Value::Number(n) if n.is_f64() => {
            if let Some(f) = n.as_f64() {
                if f.fract() == 0.0 && f.abs() < 1e15 {
                    *v = Value::from(f as i64);
                }
            }
        }
        Value::Array(a) => a.iter_mut().for_each(whole_numbers),
        Value::Object(o) => o.values_mut().for_each(whole_numbers),
        _ => {}
    }
}

/// Compact JSON with sorted keys (stable output for tests and diffs).
pub fn json_string<T: Serialize + ?Sized>(value: &T) -> String {
    match serde_json::to_value(value) {
        Ok(mut v) => {
            whole_numbers(&mut v);
            // serde_json's map is a BTreeMap: keys come out sorted
            v.to_string()
        }
        Err(_) => "null".into(),
    }
}
