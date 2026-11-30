// Local HTTP API for dashboards and home automation (Grafana, Home Assistant,
// Node-RED, scripts). Listens on 127.0.0.1 only and is off until the user
// enables it. Reading endpoints are open to local programs; sending commands
// needs "allow control" and the per-session token.
//
//   GET  /              one line listing the endpoints
//   GET  /api/reading   latest multimeter reading (JSON)
//   GET  /api/state     reading, device, system status, screen (JSON)
//   GET  /api/events    Server-Sent Events: one "reading" event per reading
//   GET  /metrics       Prometheus text format
//   POST /api/command   {"command": "MEAS:MODE DCV"} with "Authorization: Bearer <token>"
//
// Hand-written on tokio sockets (with http.rs) rather than axum/hyper: the
// limits, the Host check before anything else, 100 Continue, the refusal of
// chunked bodies and every status line and error body stay exactly as in the
// Swift app, which tools and scripts rely on.
use super::http::{parse, HttpRequest, HttpResponse, ParseResult};
use super::support::{
    bind, close_gracefully, json_string, reading_response, reap, state_payload, DeviceAccess, ReadingPayload,
    ServerError,
};
use crate::protocol::commands::MAX_LINE;
use crate::protocol::replies::MeterReading;
use crate::snapshot::DeviceSnapshot;
use regex::Regex;
use std::collections::HashMap;
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::{Duration, SystemTime};
use subtle::ConstantTimeEq;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::mpsc;
use tokio::task::{AbortHandle, JoinHandle};

/// Default port of the API.
pub const DEFAULT_PORT: u16 = 8765;
/// Largest accepted request body (POST /api/command).
pub const MAX_BODY: usize = 4096;
/// Largest accepted request line plus headers.
pub const MAX_HEADER: usize = 16384;
/// Connections open at once (SSE streams included); more are refused.
pub const MAX_CONNECTIONS: usize = 64;
/// A request must arrive completely within this time.
pub const REQUEST_TIMEOUT: Duration = Duration::from_secs(10);
/// An SSE client this far behind (unsent bytes) is dropped.
const MAX_SSE_BACKLOG: usize = 256 * 1024;

/// Where a started API listens.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ApiEndpoint {
    /// "http://127.0.0.1:<port>"
    pub url: String,
    pub port: u16,
    /// The bearer token for POST /api/command (new on every start).
    pub token: String,
}

/// What the settings view shows.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct ApiStatus {
    pub running: bool,
    /// 0 when stopped.
    pub port: u16,
    pub allow_control: bool,
    /// Empty when stopped.
    pub token: String,
    /// Open connections, SSE streams included.
    pub clients: usize,
    pub event_clients: usize,
}

struct SseClient {
    tx: mpsc::UnboundedSender<Arc<[u8]>>,
    /// Bytes queued and not yet written.
    backlog: Arc<AtomicUsize>,
}

struct Conn {
    task: AbortHandle,
    sse: Option<SseClient>,
}

struct Running {
    accept: JoinHandle<()>,
    port: u16,
    allow_control: bool,
    token: String,
    conns: HashMap<u64, Conn>,
}

#[derive(Default)]
struct State {
    running: Option<Running>,
    /// Accept loops stopped but maybe not yet dropped (their sockets).
    retired: Vec<JoinHandle<()>>,
}

struct Inner {
    device: DeviceAccess,
    state: Mutex<State>,
}

static NEXT_CONN: AtomicU64 = AtomicU64::new(1);

/// The local HTTP API (port of the Swift `LocalAPIServer`). Thread-safe;
/// `start` must run inside a tokio runtime, the rest can be called anywhere.
pub struct LocalApiServer {
    inner: Arc<Inner>,
}

impl Drop for LocalApiServer {
    fn drop(&mut self) {
        self.stop();
    }
}

impl LocalApiServer {
    /// `device.snapshot` is called for every request; `device.runner` runs
    /// POST /api/command lines on the meter.
    pub fn new(device: DeviceAccess) -> Self {
        LocalApiServer { inner: Arc::new(Inner { device, state: Mutex::new(State::default()) }) }
    }

    /// True while the listener is up.
    pub fn is_running(&self) -> bool {
        self.inner.state.lock().unwrap().running.is_some()
    }

    pub fn status(&self) -> ApiStatus {
        let st = self.inner.state.lock().unwrap();
        match &st.running {
            Some(r) => ApiStatus {
                running: true,
                port: r.port,
                allow_control: r.allow_control,
                token: r.token.clone(),
                clients: r.conns.len(),
                event_clients: r.conns.values().filter(|c| c.sse.is_some()).count(),
            },
            None => ApiStatus::default(),
        }
    }

    /// Number of open SSE streams.
    pub fn event_client_count(&self) -> usize {
        self.status().event_clients
    }

    /// Starts (or restarts) the server on 127.0.0.1:`port` (0: any free port)
    /// with a new random token.
    pub async fn start(&self, port: u16, allow_control: bool) -> Result<ApiEndpoint, ServerError> {
        let retired = {
            let mut st = self.inner.state.lock().unwrap();
            stop_locked(&mut st);
            std::mem::take(&mut st.retired)
        };
        reap(retired).await;
        let (listener, bound) = bind("127.0.0.1", port).await?;
        let token = make_token();
        let mut st = self.inner.state.lock().unwrap();
        stop_locked(&mut st); // a concurrent start lost the race
        let accept = tokio::spawn(accept_loop(Arc::downgrade(&self.inner), listener));
        st.running = Some(Running { accept, port: bound, allow_control, token: token.clone(), conns: HashMap::new() });
        Ok(ApiEndpoint { url: format!("http://127.0.0.1:{bound}"), port: bound, token })
    }

    /// Stops the listener and closes every connection (SSE streams included).
    pub fn stop(&self) {
        stop_locked(&mut self.inner.state.lock().unwrap());
    }

    /// Sends one `reading` event to every SSE client.
    pub fn broadcast(&self, reading: &ReadingPayload) {
        let event: Arc<[u8]> = format!("event: reading\ndata: {}\n\n", json_string(reading)).into_bytes().into();
        let mut st = self.inner.state.lock().unwrap();
        let Some(run) = st.running.as_mut() else { return };
        run.conns.retain(|_, c| {
            let Some(sse) = &c.sse else { return true };
            if sse.backlog.load(Ordering::SeqCst) > MAX_SSE_BACKLOG {
                c.task.abort();
                return false;
            }
            sse.backlog.fetch_add(event.len(), Ordering::SeqCst);
            let _ = sse.tx.send(event.clone());
            true
        });
    }

    /// Sends `reading`, measured at `time`, to every SSE client.
    pub fn broadcast_reading(&self, reading: &MeterReading, time: SystemTime) {
        self.broadcast(&ReadingPayload::new(reading, time));
    }
}

fn stop_locked(st: &mut State) {
    if let Some(run) = st.running.take() {
        run.accept.abort();
        for c in run.conns.values() {
            c.task.abort();
        }
        st.retired.push(run.accept);
    }
}

// ---- pure helpers ----

/// 16 random bytes from the OS-seeded CSPRNG, as hex.
pub fn make_token() -> String {
    rand::random::<[u8; 16]>().iter().map(|b| format!("{b:02x}")).collect()
}

/// DNS-rebinding guard: a web page that points its own name at 127.0.0.1
/// still sends its name in Host, so only loopback names are accepted.
pub fn is_local_host(host: Option<&str>) -> bool {
    static RE: OnceLock<Regex> = OnceLock::new();
    let re = RE.get_or_init(|| Regex::new(r"(?i)^(localhost|127\.0\.0\.1|\[::1\])(:\d+)?$").unwrap());
    host.is_some_and(|h| re.is_match(h))
}

/// Byte-wise comparison whose time does not depend on where they differ.
pub fn constant_time_equal(a: &str, b: &str) -> bool {
    a.len() == b.len() && bool::from(a.as_bytes().ct_eq(b.as_bytes()))
}

/// Prometheus label value: backslash and quote escaped, newlines as spaces.
pub fn prom_label(s: &str) -> String {
    s.replace('\\', "\\\\").replace('"', "\\\"").replace('\n', " ")
}

/// A sample value as JavaScript prints numbers: "80", "3.95", "12.345".
pub fn prom_number(v: f64) -> String {
    if v.is_nan() {
        return "NaN".into();
    }
    if v.is_infinite() {
        return if v > 0.0 { "+Inf" } else { "-Inf" }.into();
    }
    if v == v.round() && v.abs() < 1e15 {
        return format!("{}", v as i64);
    }
    let a = v.abs();
    if a < 1e-4 || a >= 1e16 {
        // Swift's description: "1e-05", "1.5e+20"
        let e = format!("{v:e}");
        let (mantissa, exp) = e.split_once('e').unwrap_or((&e, "0"));
        let exp: i32 = exp.parse().unwrap_or(0);
        return format!("{mantissa}e{}{:02}", if exp < 0 { '-' } else { '+' }, exp.abs());
    }
    format!("{v}")
}

/// The /metrics page (Prometheus text format 0.0.4).
pub fn metrics(s: &DeviceSnapshot) -> String {
    let mut lines = vec![
        "# HELP openscope_connected 1 when the meter is connected.".to_string(),
        "# TYPE openscope_connected gauge".into(),
        format!("openscope_connected {}", u8::from(s.connected)),
    ];
    if let Some(r) = &s.reading {
        if let Some(v) = r.base_value().filter(|v| v.is_finite()) {
            lines.push("# HELP openscope_reading Multimeter reading in base units (V, A, Ohm, F, degC).".into());
            lines.push("# TYPE openscope_reading gauge".into());
            lines.push(format!(
                "openscope_reading{{unit=\"{}\",mode=\"{}\"}} {}",
                prom_label(&r.base_unit()),
                prom_label(&r.mode),
                prom_number(v)
            ));
        }
    }
    if let Some(sys) = &s.system {
        lines.push("# TYPE openscope_battery_percent gauge".into());
        lines.push(format!("openscope_battery_percent {}", sys.battery_pct));
        lines.push("# TYPE openscope_battery_volts gauge".into());
        lines.push(format!("openscope_battery_volts {}", prom_number(sys.battery_mv as f64 / 1000.0)));
        lines.push("# TYPE openscope_cpu_load_percent gauge".into());
        lines.push(format!("openscope_cpu_load_percent {}", prom_number(sys.load_pct)));
    }
    lines.join("\n") + "\n"
}

// ---- requests ----

/// The reply to one request (everything except the SSE stream).
async fn respond(device: &DeviceAccess, req: &HttpRequest, allow_control: bool, token: &str) -> HttpResponse {
    if !is_local_host(req.header("host")) {
        return HttpResponse::error(403, "forbidden host");
    }
    match (req.method.as_str(), req.path.as_str()) {
        ("GET", "/api/reading") => HttpResponse::json(200, &reading_response(&(device.snapshot)())),
        ("GET", "/api/state") => HttpResponse::json(200, &state_payload(&(device.snapshot)())),
        ("GET", "/metrics") => HttpResponse::text(200, &metrics(&(device.snapshot)()), "text/plain; version=0.0.4"),
        ("POST", "/api/command") => command(device, req, allow_control, token).await,
        ("GET", "/") => HttpResponse::text(
            200,
            "OpenScope API: /api/reading /api/state /api/events /metrics POST /api/command\n",
            "text/plain; charset=utf-8",
        ),
        _ => HttpResponse::error(404, "not found"),
    }
}

#[derive(serde::Deserialize)]
struct CommandBody {
    #[serde(default)]
    command: Option<String>,
}

async fn command(device: &DeviceAccess, req: &HttpRequest, allow_control: bool, token: &str) -> HttpResponse {
    static BEARER: OnceLock<Regex> = OnceLock::new();
    static JSON_TYPE: OnceLock<Regex> = OnceLock::new();
    static BOOT: OnceLock<Regex> = OnceLock::new();
    if !allow_control {
        return HttpResponse::error(403, "control is disabled in the app");
    }
    let auth = req.header("authorization").unwrap_or("");
    let given = BEARER.get_or_init(|| Regex::new(r"(?i)^Bearer\s+").unwrap()).replace(auth, "");
    if token.is_empty() || !constant_time_equal(&given, token) {
        return HttpResponse::error(401, "bad token");
    }
    let json_type = JSON_TYPE.get_or_init(|| Regex::new(r"(?i)^application/json").unwrap());
    if !json_type.is_match(req.header("content-type").unwrap_or("")) {
        return HttpResponse::error(415, "JSON expected");
    }
    let Ok(body) = serde_json::from_slice::<CommandBody>(&req.body) else {
        return HttpResponse::error(400, "bad JSON");
    };
    let command = match body.command {
        Some(c) if !c.trim().is_empty() && !c.contains(['\r', '\n']) && c.len() <= MAX_LINE => c,
        _ => return HttpResponse::error(400, "command must be one protocol line"),
    };
    if BOOT.get_or_init(|| Regex::new(r"^\s*(?i)BOOTLOADER").unwrap()).is_match(&command) {
        return HttpResponse::error(403, "not over the API");
    }
    match device.runner.command(&command).await {
        Ok(reply) => HttpResponse::json(200, &serde_json::json!({ "reply": reply })),
        Err(e) => HttpResponse::error(502, &e.to_string()),
    }
}

// ---- connections ----

async fn accept_loop(inner: std::sync::Weak<Inner>, listener: TcpListener) {
    loop {
        let stream = match listener.accept().await {
            Ok((s, _)) => s,
            Err(_) => {
                // per-connection failures (aborted handshakes, fd limits): go on
                tokio::time::sleep(Duration::from_millis(10)).await;
                continue;
            }
        };
        let Some(inner) = inner.upgrade() else { return };
        let _ = stream.set_nodelay(true);
        let mut st = inner.state.lock().unwrap();
        let Some(run) = st.running.as_mut() else { return };
        if run.conns.len() >= MAX_CONNECTIONS {
            continue; // dropped: closed
        }
        let id = NEXT_CONN.fetch_add(1, Ordering::Relaxed);
        let task = tokio::spawn(serve(inner.clone(), id, stream)).abort_handle();
        run.conns.insert(id, Conn { task, sse: None });
    }
}

/// Removes the connection from the table when its task ends or is aborted.
struct Registered(Arc<Inner>, u64);

impl Drop for Registered {
    fn drop(&mut self) {
        if let Ok(mut st) = self.0.state.lock() {
            if let Some(run) = st.running.as_mut() {
                run.conns.remove(&self.1);
            }
        }
    }
}

async fn serve(inner: Arc<Inner>, id: u64, mut stream: TcpStream) {
    let _registered = Registered(inner.clone(), id);
    let deadline = tokio::time::Instant::now() + REQUEST_TIMEOUT;
    let mut buffer = Vec::new();
    let mut chunk = vec![0u8; 16384];
    let mut sent_continue = false;
    let req = loop {
        let (n, done) = match tokio::time::timeout_at(deadline, stream.read(&mut chunk)).await {
            Err(_) => {
                let _ = stream.write_all(&HttpResponse::error(408, "request timeout").serialized()).await;
                close_gracefully(stream).await;
                return;
            }
            Ok(Ok(0)) | Ok(Err(_)) => (0, true),
            Ok(Ok(n)) => (n, false),
        };
        buffer.extend_from_slice(&chunk[..n]);
        match parse(&buffer, MAX_HEADER, MAX_BODY) {
            ParseResult::Failure { status, message } => {
                let _ = stream.write_all(&HttpResponse::error(status, &message).serialized()).await;
                close_gracefully(stream).await;
                return;
            }
            ParseResult::Incomplete { expect_continue } => {
                if done {
                    return;
                }
                if expect_continue && !sent_continue {
                    sent_continue = true;
                    let _ = stream.write_all(b"HTTP/1.1 100 Continue\r\n\r\n").await;
                }
            }
            ParseResult::Complete(req) => break req,
        }
    };
    if req.method == "GET" && req.path == "/api/events" && is_local_host(req.header("host")) {
        return events(&inner, id, stream).await;
    }
    let (allow, token) = {
        let st = inner.state.lock().unwrap();
        match &st.running {
            Some(r) => (r.allow_control, r.token.clone()),
            None => return,
        }
    };
    let response = respond(&inner.device, &req, allow, &token).await;
    let _ = stream.write_all(&response.serialized()).await;
    close_gracefully(stream).await;
}

/// An SSE stream: events from `broadcast` until the client goes away.
async fn events(inner: &Arc<Inner>, id: u64, mut stream: TcpStream) {
    let (tx, mut rx) = mpsc::unbounded_channel::<Arc<[u8]>>();
    let backlog = Arc::new(AtomicUsize::new(0));
    {
        let mut st = inner.state.lock().unwrap();
        let Some(conn) = st.running.as_mut().and_then(|r| r.conns.get_mut(&id)) else { return };
        conn.sse = Some(SseClient { tx, backlog: backlog.clone() });
    }
    let head = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n\
                X-Content-Type-Options: nosniff\r\nConnection: keep-alive\r\n\r\n: openscope\n\n";
    if stream.write_all(head.as_bytes()).await.is_err() {
        return;
    }
    let (mut rd, mut wr) = stream.split();
    let mut sink = [0u8; 4096];
    loop {
        tokio::select! {
            r = rd.read(&mut sink) => match r {
                Ok(0) | Err(_) => return, // the client went away
                Ok(_) => {}               // whatever it sends is ignored
            },
            ev = rx.recv() => match ev {
                Some(bytes) => {
                    if wr.write_all(&bytes).await.is_err() {
                        return;
                    }
                    backlog.fetch_sub(bytes.len(), Ordering::SeqCst);
                }
                None => return,
            },
        }
    }
}
