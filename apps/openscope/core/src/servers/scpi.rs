// SCPI-style raw socket server (port 5025, like bench instruments), so
// PyVISA, LabVIEW, MATLAB or a plain `nc` can drive the meter:
//
//   import pyvisa
//   m = pyvisa.ResourceManager('@py').open_resource('TCPIP::127.0.0.1::5025::SOCKET',
//                                                   read_termination='\n', write_termination='\n')
//   print(m.query('*IDN?'), m.query('MEAS?'))
//   m.write('MEAS:MODE DCV')
//   wave = m.query_binary_values('WAVE?', datatype='B', container=bytes)
//
// Each line is one device command (several may be joined with ";").
// Following SCPI, only queries (a "?" in the command) are answered; the
// meter's "OK" to other commands is swallowed and its errors go to the error
// queue (SYST:ERR?). Block replies (WAVE?, BODE?, SCREENSHOT?) come back as
// IEEE 488.2 definite-length blocks "#<n><len><data>\n", like the USB port.
// Local commands: *CLS, *OPC?, SYST:ERR?. One command runs at a time for all
// clients; listens on 127.0.0.1 unless the user allows the network.
use super::support::{bind, close_gracefully, reap, SerialGate, ServerError};
use crate::error::Error;
use crate::protocol::commands::{CommandRunner, MAX_LINE};
use crate::protocol::replies::is_error_reply;
use regex::Regex;
use std::collections::HashMap;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, OnceLock};
use std::time::Duration;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::tcp::{OwnedReadHalf, OwnedWriteHalf};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::mpsc;
use tokio::task::{AbortHandle, JoinHandle};

pub const DEFAULT_PORT: u16 = 5025;
/// Entries kept in each client's error queue (oldest dropped).
pub const MAX_ERRORS: usize = 20;
/// Bytes buffered without a line end before the buffer is dropped.
pub const MAX_BUFFER: usize = 4096;
/// Commands queued per client before new ones are refused.
pub const MAX_PENDING: usize = 256;

/// What the settings view shows.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct ScpiStatus {
    pub running: bool,
    /// "127.0.0.1" or "0.0.0.0"; empty when stopped.
    pub host: String,
    pub port: u16,
    pub clients: usize,
}

struct Running {
    accept: JoinHandle<()>,
    host: String,
    port: u16,
    clients: HashMap<u64, AbortHandle>,
}

#[derive(Default)]
struct State {
    running: Option<Running>,
    retired: Vec<JoinHandle<()>>,
}

struct Inner {
    runner: Arc<dyn CommandRunner>,
    max_clients: usize,
    gate: SerialGate,
    state: Mutex<State>,
}

static NEXT_CLIENT: AtomicU64 = AtomicU64::new(1);

/// The SCPI socket server (port of the Swift `SCPIServer`). Each client's
/// commands run in order; a shared `SerialGate` keeps one command in flight
/// on the meter. `start` must run inside a tokio runtime.
pub struct ScpiServer {
    inner: Arc<Inner>,
}

impl Drop for ScpiServer {
    fn drop(&mut self) {
        self.stop();
    }
}

impl ScpiServer {
    /// `max_clients`: connections served at once (at least 1); more get
    /// "ERR too many clients". Share `gate` with other users of the meter to
    /// keep a single command in flight overall.
    pub fn new(runner: Arc<dyn CommandRunner>, max_clients: usize, gate: SerialGate) -> Self {
        ScpiServer { inner: Arc::new(Inner { runner, max_clients: max_clients.max(1), gate, state: Mutex::default() }) }
    }

    /// Eight clients, a gate of its own.
    pub fn with_runner(runner: Arc<dyn CommandRunner>) -> Self {
        Self::new(runner, 8, SerialGate::new())
    }

    /// True while the listener is up.
    pub fn is_running(&self) -> bool {
        self.inner.state.lock().unwrap().running.is_some()
    }

    /// Clients connected now.
    pub fn client_count(&self) -> usize {
        self.inner.state.lock().unwrap().running.as_ref().map_or(0, |r| r.clients.len())
    }

    pub fn status(&self) -> ScpiStatus {
        match &self.inner.state.lock().unwrap().running {
            Some(r) => ScpiStatus { running: true, host: r.host.clone(), port: r.port, clients: r.clients.len() },
            None => ScpiStatus::default(),
        }
    }

    /// Starts (or restarts) on `port` (0: any free port): 127.0.0.1 only, or
    /// every interface when `network` is set. Returns the bound host and port.
    pub async fn start(&self, port: u16, network: bool) -> Result<(String, u16), ServerError> {
        let retired = {
            let mut st = self.inner.state.lock().unwrap();
            stop_locked(&mut st);
            std::mem::take(&mut st.retired)
        };
        reap(retired).await;
        let host = if network { "0.0.0.0" } else { "127.0.0.1" };
        let (listener, bound) = bind(host, port).await?;
        let mut st = self.inner.state.lock().unwrap();
        stop_locked(&mut st);
        let accept = tokio::spawn(accept_loop(Arc::downgrade(&self.inner), listener));
        st.running = Some(Running { accept, host: host.into(), port: bound, clients: HashMap::new() });
        Ok((host.into(), bound))
    }

    /// Stops listening and disconnects every client.
    pub fn stop(&self) {
        stop_locked(&mut self.inner.state.lock().unwrap());
    }
}

fn stop_locked(st: &mut State) {
    if let Some(run) = st.running.take() {
        run.accept.abort();
        for c in run.clients.values() {
            c.abort();
        }
        st.retired.push(run.accept);
    }
}

// ---- pure helpers ----

/// IEEE 488.2 definite-length block: "#<digits of len><len><data>\n".
pub fn ieee_block(bytes: &[u8]) -> Vec<u8> {
    let len = bytes.len().to_string();
    let mut out = format!("#{}{}", len.len(), len).into_bytes();
    out.extend_from_slice(bytes);
    out.push(b'\n');
    out
}

/// Queries whose reply is a block of bytes.
pub fn is_block_query(command: &str) -> bool {
    static RE: OnceLock<Regex> = OnceLock::new();
    RE.get_or_init(|| Regex::new(r"(?i)^(WAVE|BODE|SCREENSHOT|SCREENSHOT:RLE)\?$").unwrap()).is_match(command)
}

/// An error queue entry: `<code>,"<text>"` with double quotes made single.
pub fn error_entry(code: i32, text: &str) -> String {
    format!("{code},\"{}\"", text.replace('"', "'"))
}

/// Splits complete lines (ended by CR or LF) off the front of `buffer`;
/// bytes are Latin-1.
pub fn take_lines(buffer: &mut Vec<u8>) -> Vec<String> {
    let mut lines = Vec::new();
    while let Some(nl) = buffer.iter().position(|&b| b == b'\n' || b == b'\r') {
        lines.push(buffer[..nl].iter().map(|&b| b as char).collect());
        buffer.drain(..=nl);
    }
    lines
}

/// Runs of CR and LF become one space.
pub fn one_line(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    let mut in_break = false;
    for c in s.chars() {
        if c == '\r' || c == '\n' {
            if !in_break {
                out.push(' ');
            }
            in_break = true;
        } else {
            out.push(c);
            in_break = false;
        }
    }
    out
}

fn push(errors: &mut Vec<String>, code: i32, text: &str) {
    errors.push(error_entry(code, text));
    if errors.len() > MAX_ERRORS {
        let extra = errors.len() - MAX_ERRORS;
        errors.drain(..extra);
    }
}

/// Runs one command of one client; returns what to send back.
pub async fn run(command: &str, errors: &mut Vec<String>, runner: &dyn CommandRunner, gate: &SerialGate) -> Vec<u8> {
    let c = command.trim_matches(|ch: char| ch == ' ' || ch == '\t');
    if c.is_empty() {
        return Vec::new();
    }
    let upper = c.to_uppercase();
    let query = c.contains('?');
    let line = |s: &str| format!("{s}\n").into_bytes();
    match upper.as_str() {
        "*CLS" => {
            errors.clear();
            return Vec::new();
        }
        "*OPC?" => {
            gate.run(async {}).await; // everything queued before has finished
            return line("1");
        }
        "SYST:ERR?" | "SYSTEM:ERROR?" | "SYST:ERR:NEXT?" => {
            return if errors.is_empty() { line("0,\"No error\"") } else { line(&errors.remove(0)) };
        }
        _ => {}
    }
    if upper.starts_with("BOOTLOADER") {
        push(errors, -221, "BOOTLOADER is not allowed over the network");
        return if query { line("ERR not allowed") } else { Vec::new() };
    }
    if c.chars().count() > MAX_LINE || c.chars().any(|ch| (ch as u32) < 0x20) {
        push(errors, -112, "command too long or not printable");
        return if query { line("ERR bad command") } else { Vec::new() };
    }
    let result = if is_block_query(c) {
        gate.run(runner.block(c)).await.map(|data| ieee_block(&data))
    } else {
        match gate.run(runner.command(c)).await {
            Ok(reply) if is_error_reply(&reply) => Err(Error::Device(reply[3..].trim().to_string())),
            Ok(reply) => Ok(line(&one_line(&reply))),
            Err(e) => Err(e),
        }
    };
    match result {
        Ok(out) if query => out,
        Ok(_) => Vec::new(),
        Err(e) => {
            let text = e.to_string();
            push(errors, -200, &text);
            if query {
                line(&format!("ERR {text}"))
            } else {
                Vec::new()
            }
        }
    }
}

// ---- clients ----

enum Item {
    Command(String),
    Error(i32, &'static str),
}

async fn accept_loop(inner: std::sync::Weak<Inner>, listener: TcpListener) {
    loop {
        let stream = match listener.accept().await {
            Ok((s, _)) => s,
            Err(_) => {
                tokio::time::sleep(Duration::from_millis(10)).await;
                continue;
            }
        };
        let Some(inner) = inner.upgrade() else { return };
        let _ = stream.set_nodelay(true);
        let mut st = inner.state.lock().unwrap();
        let Some(run) = st.running.as_mut() else { return };
        if run.clients.len() >= inner.max_clients {
            tokio::spawn(async move {
                let mut stream = stream;
                let _ = stream.write_all(b"ERR too many clients\n").await;
                close_gracefully(stream).await;
            });
            continue;
        }
        let id = NEXT_CLIENT.fetch_add(1, Ordering::Relaxed);
        let task = tokio::spawn(client(inner.clone(), id, stream)).abort_handle();
        run.clients.insert(id, task);
    }
}

/// Removes the client from the table when its task ends or is aborted.
struct Registered(Arc<Inner>, u64);

impl Drop for Registered {
    fn drop(&mut self) {
        if let Ok(mut st) = self.0.state.lock() {
            if let Some(run) = st.running.as_mut() {
                run.clients.remove(&self.1);
            }
        }
    }
}

async fn client(inner: Arc<Inner>, id: u64, stream: TcpStream) {
    let _registered = Registered(inner.clone(), id);
    let (rd, wr) = stream.into_split();
    let (tx, rx) = mpsc::channel(MAX_PENDING);
    tokio::join!(read_input(rd, tx), work(rx, wr, inner.runner.clone(), inner.gate.clone()));
}

/// Splits the input into commands; ends (and so ends the queue) with the input.
async fn read_input(mut rd: OwnedReadHalf, tx: mpsc::Sender<Item>) {
    let mut buffer = Vec::new();
    let mut chunk = vec![0u8; 65536];
    let mut overflowed = false;
    let mut enqueue = |item: Item| {
        if overflowed {
            // report the dropped commands once the queue has room again
            if tx.try_send(Item::Error(-350, "too many queued commands")).is_err() {
                return;
            }
            overflowed = false;
        }
        if tx.try_send(item).is_err() {
            overflowed = true;
        }
    };
    loop {
        let n = match rd.read(&mut chunk).await {
            Ok(0) | Err(_) => return,
            Ok(n) => n,
        };
        buffer.extend_from_slice(&chunk[..n]);
        for line in take_lines(&mut buffer) {
            for part in line.split(';') {
                enqueue(Item::Command(part.to_string()));
            }
        }
        if buffer.len() > MAX_BUFFER {
            buffer.clear();
            enqueue(Item::Error(-112, "line too long"));
        }
    }
}

/// Runs the queued commands in order; after the last one, closes the output.
async fn work(mut rx: mpsc::Receiver<Item>, mut wr: OwnedWriteHalf, runner: Arc<dyn CommandRunner>, gate: SerialGate) {
    let mut errors = Vec::new();
    let mut write_ok = true;
    while let Some(item) = rx.recv().await {
        match item {
            Item::Error(code, text) => push(&mut errors, code, text),
            Item::Command(text) => {
                let out = run(&text, &mut errors, runner.as_ref(), &gate).await;
                if write_ok && !out.is_empty() {
                    write_ok = wr.write_all(&out).await.is_ok();
                }
            }
        }
    }
    let _ = wr.shutdown().await;
}
