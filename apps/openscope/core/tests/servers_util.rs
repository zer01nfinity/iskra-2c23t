// Test doubles for the server tests: a socket client that collects what it
// receives, a scripted CommandRunner, and polling helpers. Included by the
// servers_* tests with #[path]; it has no tests of its own.
#![allow(dead_code)]
use async_trait::async_trait;
use openscope_core::protocol::commands::CommandRunner;
use openscope_core::{Error, Result};
use std::future::Future;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::tcp::OwnedWriteHalf;
use tokio::net::TcpStream;
use tokio::task::JoinHandle;

/// Polls `condition` every 5 ms until it holds; panics after `seconds`.
pub async fn wait_until(seconds: f64, what: &str, mut condition: impl FnMut() -> bool) {
    let end = Instant::now() + Duration::from_secs_f64(seconds);
    while !condition() {
        assert!(Instant::now() < end, "timeout waiting for {what}");
        tokio::time::sleep(Duration::from_millis(5)).await;
    }
}

/// `wait_until` for an async condition.
pub async fn wait_until_async<F: Future<Output = bool>>(seconds: f64, what: &str, mut condition: impl FnMut() -> F) {
    let end = Instant::now() + Duration::from_secs_f64(seconds);
    while !condition().await {
        assert!(Instant::now() < end, "timeout waiting for {what}");
        tokio::time::sleep(Duration::from_millis(5)).await;
    }
}

/// A TCP client on 127.0.0.1 that collects every byte it receives.
pub struct TestClient {
    buffer: Arc<Mutex<Vec<u8>>>,
    closed: Arc<AtomicBool>,
    writer: tokio::sync::Mutex<Option<OwnedWriteHalf>>,
    reader: JoinHandle<()>,
}

impl TestClient {
    pub async fn connect(port: u16) -> TestClient {
        let stream = TcpStream::connect(("127.0.0.1", port)).await.expect("connect");
        stream.set_nodelay(true).unwrap();
        let (mut rd, wr) = stream.into_split();
        let buffer = Arc::new(Mutex::new(Vec::new()));
        let closed = Arc::new(AtomicBool::new(false));
        let (b, c) = (buffer.clone(), closed.clone());
        let reader = tokio::spawn(async move {
            let mut chunk = vec![0u8; 1 << 16];
            loop {
                match rd.read(&mut chunk).await {
                    Ok(0) | Err(_) => break,
                    Ok(n) => b.lock().unwrap().extend_from_slice(&chunk[..n]),
                }
            }
            c.store(true, Ordering::SeqCst);
        });
        TestClient { buffer, closed, writer: tokio::sync::Mutex::new(Some(wr)), reader }
    }

    pub fn data(&self) -> Vec<u8> {
        self.buffer.lock().unwrap().clone()
    }

    pub fn text(&self) -> String {
        String::from_utf8_lossy(&self.data()).into_owned()
    }

    pub fn closed(&self) -> bool {
        self.closed.load(Ordering::SeqCst)
    }

    pub fn reset(&self) {
        self.buffer.lock().unwrap().clear();
    }

    pub async fn send(&self, s: &str) {
        self.send_bytes(s.as_bytes()).await;
    }

    pub async fn send_bytes(&self, d: &[u8]) {
        if let Some(w) = self.writer.lock().await.as_mut() {
            let _ = w.write_all(d).await;
        }
    }

    /// Half-close: no more input from this side.
    pub async fn finish(&self) {
        if let Some(w) = self.writer.lock().await.as_mut() {
            let _ = w.shutdown().await;
        }
    }

    pub async fn wait_for(&self, seconds: f64, predicate: impl Fn(&[u8]) -> bool) -> Vec<u8> {
        let end = Instant::now() + Duration::from_secs_f64(seconds);
        loop {
            let d = self.data();
            if predicate(&d) {
                return d;
            }
            assert!(Instant::now() < end, "timeout, got {:?}", String::from_utf8_lossy(&d));
            tokio::time::sleep(Duration::from_millis(5)).await;
        }
    }

    /// The first `n` complete lines.
    pub async fn lines(&self, n: usize) -> Vec<String> {
        let d = self.wait_for(2.0, |d| String::from_utf8_lossy(d).split('\n').count() > n).await;
        String::from_utf8_lossy(&d).split('\n').take(n).map(String::from).collect()
    }

    pub async fn wait_closed(&self) {
        wait_until(2.0, "close", || self.closed()).await;
    }

    pub async fn close(&self) {
        self.reader.abort();
        self.writer.lock().await.take();
    }
}

/// What a `FakeRunner` answers.
pub enum Reply {
    Text(String),
    Bytes(Vec<u8>),
    Fail(String),
}

pub fn text(s: &str) -> Reply {
    Reply::Text(s.into())
}

type Script = Box<dyn Fn(&str) -> Reply + Send + Sync>;

/// A CommandRunner scripted by a closure; records the commands and the
/// largest number running at once.
pub struct FakeRunner {
    seen: Mutex<Vec<(String, bool)>>,
    in_flight: Mutex<(usize, usize)>,
    delay: Duration,
    script: Script,
}

impl FakeRunner {
    pub fn new(delay_ms: u64, script: impl Fn(&str) -> Reply + Send + Sync + 'static) -> Arc<Self> {
        Arc::new(FakeRunner {
            seen: Mutex::default(),
            in_flight: Mutex::default(),
            delay: Duration::from_millis(delay_ms),
            script: Box::new(script),
        })
    }

    /// Answers "OK" to everything.
    pub fn ok() -> Arc<Self> {
        Self::new(0, |_| text("OK"))
    }

    pub fn seen(&self) -> Vec<(String, bool)> {
        self.seen.lock().unwrap().clone()
    }

    pub fn commands(&self) -> Vec<String> {
        self.seen().into_iter().map(|(c, _)| c).collect()
    }

    pub fn max_in_flight(&self) -> usize {
        self.in_flight.lock().unwrap().1
    }

    async fn run(&self, text: &str, binary: bool) -> Reply {
        self.seen.lock().unwrap().push((text.into(), binary));
        {
            let mut f = self.in_flight.lock().unwrap();
            f.0 += 1;
            f.1 = f.1.max(f.0);
        }
        if !self.delay.is_zero() {
            tokio::time::sleep(self.delay).await;
        }
        self.in_flight.lock().unwrap().0 -= 1;
        (self.script)(text)
    }
}

#[async_trait]
impl CommandRunner for FakeRunner {
    async fn command(&self, text: &str) -> Result<String> {
        match self.run(text, false).await {
            Reply::Text(s) => Ok(s),
            Reply::Bytes(d) => Ok(String::from_utf8_lossy(&d).into_owned()),
            Reply::Fail(e) => Err(Error::Device(e)),
        }
    }

    async fn block(&self, text: &str) -> Result<Vec<u8>> {
        match self.run(text, true).await {
            Reply::Text(s) => Ok(s.into_bytes()),
            Reply::Bytes(d) => Ok(d),
            Reply::Fail(e) => Err(Error::Device(e)),
        }
    }
}
