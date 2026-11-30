// Request/response link over a byte transport (the meter's USB serial port or
// the demo meter). One command at a time; replies are matched by order, so
// after a timeout the link resynchronises with *IDN? before the next command
// (a late reply would otherwise be taken as the answer to the following one).
use super::frame::FrameDecoder;
use super::Transport;
use crate::error::{Error, Result};
use crate::protocol::commands as cmd;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use tokio::sync::oneshot;

#[derive(Debug, Clone, Copy)]
pub struct LinkOptions {
    pub line_timeout: Duration,
    pub block_idle: Duration,
    pub quiet: Duration,
}

impl Default for LinkOptions {
    fn default() -> Self {
        LinkOptions {
            line_timeout: Duration::from_millis(2500),
            block_idle: Duration::from_millis(4000),
            quiet: Duration::from_millis(150),
        }
    }
}

enum Reply {
    Line(String),
    Block(Vec<u8>),
}

struct Waiter {
    id: u64,
    binary: bool,
    what: String,
    progress: Instant,
    tx: oneshot::Sender<Result<Reply>>,
}

pub type StreamHandler = Arc<dyn Fn(String) + Send + Sync>;
pub type CloseHandler = Box<dyn FnOnce() + Send>;

struct Core {
    decoder: FrameDecoder,
    waiter: Option<Waiter>,
    next_id: u64,
    /// Whatever an earlier session left in the pipe.
    needs_resync: bool,
    last_rx: Instant,
    on_stream: Option<StreamHandler>,
    on_close: Option<CloseHandler>,
}

impl Core {
    fn finish(&mut self, result: Result<Reply>) {
        if let Some(w) = self.waiter.take() {
            let _ = w.tx.send(result);
        }
    }

    /// Feeds the waiter; returns stream lines to hand out (outside the lock).
    fn pump(&mut self) -> Vec<String> {
        let mut stream = Vec::new();
        // Stream lines arrive only between replies, so they are always at the
        // front of the buffer, also while a block is awaited.
        while self.decoder.first() == Some(b'=') {
            match self.decoder.take_line() {
                Some(line) => stream.push(line[1..].to_string()),
                None => return stream,
            }
        }
        let Some(binary) = self.waiter.as_ref().map(|w| w.binary) else { return stream };
        if binary {
            match self.decoder.take_block() {
                Some(Ok(data)) => self.finish(Ok(Reply::Block(data))),
                Some(Err(e)) => self.finish(Err(e)),
                None => {
                    if !self.decoder.is_empty() {
                        if let Some(w) = self.waiter.as_mut() {
                            w.progress = Instant::now();
                        }
                    }
                }
            }
        } else if let Some(line) = self.decoder.take_line() {
            self.finish(Ok(Reply::Line(line)));
        }
        stream
    }
}

struct Inner {
    transport: Arc<dyn Transport>,
    options: LinkOptions,
    core: Mutex<Core>,
    /// FIFO: one command in flight.
    gate: tokio::sync::Mutex<()>,
    closed: AtomicBool,
    debug: bool,
}

impl Inner {
    fn received(&self, data: &[u8]) {
        if self.debug {
            eprintln!("RX {}: {:?}", data.len(), String::from_utf8_lossy(&data[..data.len().min(120)]));
        }
        let (stream, handler) = {
            let mut c = self.core.lock().unwrap();
            c.last_rx = Instant::now();
            c.decoder.push(data);
            let s = c.pump();
            (s, c.on_stream.clone())
        };
        if let Some(h) = handler {
            for line in stream {
                h(line);
            }
        }
    }

    fn shutdown(&self) {
        if self.closed.swap(true, Ordering::SeqCst) {
            return;
        }
        let cb = {
            let mut c = self.core.lock().unwrap();
            c.finish(Err(Error::Closed));
            c.on_close.take()
        };
        if let Some(cb) = cb {
            cb();
        }
    }
}

/// Cheap to clone; all clones talk to the same transport.
#[derive(Clone)]
pub struct Link {
    inner: Arc<Inner>,
}

impl Link {
    pub fn new(transport: Arc<dyn Transport>, options: LinkOptions) -> Self {
        Link {
            inner: Arc::new(Inner {
                transport,
                options,
                core: Mutex::new(Core {
                    decoder: FrameDecoder::new(),
                    waiter: None,
                    next_id: 0,
                    needs_resync: true,
                    last_rx: Instant::now(),
                    on_stream: None,
                    on_close: None,
                }),
                gate: tokio::sync::Mutex::new(()),
                closed: AtomicBool::new(false),
                debug: std::env::var_os("OPENSCOPE_DEBUG").is_some(),
            }),
        }
    }

    /// Two handles to the same link.
    pub fn same(&self, other: &Link) -> bool {
        Arc::ptr_eq(&self.inner, &other.inner)
    }

    pub fn is_closed(&self) -> bool {
        self.inner.closed.load(Ordering::SeqCst)
    }

    /// Starts reading (needs a tokio runtime). `stream` gets MEAS:STREAM lines
    /// (without the "="), `closed` is called once when the transport goes away.
    pub fn open(&self, stream: Option<StreamHandler>, closed: Option<CloseHandler>) -> Result<()> {
        {
            let mut c = self.inner.core.lock().unwrap();
            c.on_stream = stream;
            c.on_close = closed;
        }
        let (tx, mut rx) = tokio::sync::mpsc::unbounded_channel::<Vec<u8>>();
        self.inner.transport.start(tx)?;
        let weak = Arc::downgrade(&self.inner);
        tokio::spawn(async move {
            while let Some(data) = rx.recv().await {
                match weak.upgrade() {
                    Some(inner) => inner.received(&data),
                    None => return,
                }
            }
            if let Some(inner) = weak.upgrade() {
                inner.shutdown();
            }
        });
        Ok(())
    }

    pub fn set_stream_handler(&self, handler: Option<StreamHandler>) {
        self.inner.core.lock().unwrap().on_stream = handler;
    }

    /// Sends `text` (unless None) and waits for the next line or block.
    async fn exchange(&self, text: Option<&str>, binary: bool) -> Result<Reply> {
        if self.is_closed() {
            return Err(Error::Closed);
        }
        let inner = &self.inner;
        let (tx, mut rx) = oneshot::channel();
        let id;
        let stream = {
            let mut c = inner.core.lock().unwrap();
            c.next_id += 1;
            id = c.next_id;
            c.waiter = Some(Waiter {
                id,
                binary,
                what: text.unwrap_or("reply").to_string(),
                progress: Instant::now(),
                tx,
            });
            let mut failed = false;
            if let Some(text) = text {
                if inner.debug {
                    eprintln!("TX {text}");
                }
                if let Err(e) = inner.transport.write(format!("{text}\n").as_bytes()) {
                    c.needs_resync = true;
                    c.finish(Err(e));
                    failed = true;
                }
            }
            if failed {
                Vec::new()
            } else {
                c.pump()
            }
        };
        if !stream.is_empty() {
            let h = inner.core.lock().unwrap().on_stream.clone();
            if let Some(h) = h {
                stream.into_iter().for_each(|l| h(l));
            }
        }
        // watchdog: a line must come within line_timeout, a block must keep
        // making progress
        loop {
            let wait = {
                let mut c = inner.core.lock().unwrap();
                match &c.waiter {
                    Some(w) if w.id == id => {
                        let limit = if w.binary { inner.options.block_idle } else { inner.options.line_timeout };
                        let idle = w.progress.elapsed();
                        if idle >= limit {
                            let what = w.what.clone();
                            c.needs_resync = true;
                            c.finish(Err(Error::Timeout(what)));
                            None
                        } else {
                            Some(limit - idle)
                        }
                    }
                    _ => None,
                }
            };
            let Some(wait) = wait else { break };
            tokio::select! {
                r = &mut rx => return r.unwrap_or(Err(Error::Closed)),
                _ = tokio::time::sleep(wait) => {}
            }
        }
        rx.await.unwrap_or(Err(Error::Closed))
    }

    /// Drops stale bytes until the line has been quiet, then waits for a fresh
    /// *IDN? reply so the next answer belongs to the next command.
    pub async fn resync(&self) -> Result<String> {
        let _g = self.inner.gate.lock().await;
        self.resync_locked().await
    }

    async fn resync_locked(&self) -> Result<String> {
        let inner = &self.inner;
        let deadline = Instant::now() + Duration::from_secs(3);
        inner.core.lock().unwrap().decoder.clear();
        loop {
            let quiet_for = inner.core.lock().unwrap().last_rx.elapsed();
            if Instant::now() >= deadline || quiet_for >= inner.options.quiet {
                break;
            }
            tokio::time::sleep(inner.options.quiet / 3).await;
            inner.core.lock().unwrap().decoder.clear();
        }
        inner.core.lock().unwrap().decoder.clear();
        let Reply::Line(mut line) = self.exchange(Some(cmd::IDN), false).await? else {
            return Err(Error::NoResponse);
        };
        while !line.starts_with("OpenScope,") {
            if Instant::now() >= deadline {
                return Err(Error::NoResponse);
            }
            let Reply::Line(next) = self.exchange(None, false).await? else { return Err(Error::NoResponse) };
            line = next;
        }
        inner.core.lock().unwrap().needs_resync = false;
        Ok(line)
    }

    async fn prepare(&self) -> Result<tokio::sync::MutexGuard<'_, ()>> {
        let g = self.inner.gate.lock().await;
        if self.is_closed() {
            return Err(Error::Closed);
        }
        let needs = self.inner.core.lock().unwrap().needs_resync;
        if needs {
            self.resync_locked().await?;
        }
        Ok(g)
    }

    /// One command; the reply line ("ERR ..." lines come back as text).
    pub async fn command(&self, text: &str) -> Result<String> {
        cmd::check(text)?;
        let _g = self.prepare().await?;
        match self.exchange(Some(text), false).await? {
            Reply::Line(l) => Ok(l),
            Reply::Block(_) => Err(Error::NoResponse),
        }
    }

    /// One command answered by a "#<n><len>" block.
    pub async fn block(&self, text: &str) -> Result<Vec<u8>> {
        cmd::check(text)?;
        let _g = self.prepare().await?;
        match self.exchange(Some(text), true).await? {
            Reply::Block(b) => Ok(b),
            Reply::Line(_) => Err(Error::NoResponse),
        }
    }

    pub fn close(&self) {
        let was_open = !self.inner.closed.swap(true, Ordering::SeqCst);
        {
            let mut c = self.inner.core.lock().unwrap();
            c.finish(Err(Error::Closed));
            c.on_close = None;
        }
        if was_open {
            self.inner.transport.close();
        }
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use crate::transport::DataSender;
    use std::sync::Mutex as StdMutex;

    type ReplyFn = Box<dyn Fn(&str) -> Vec<Vec<u8>> + Send + Sync>;

    /// A scripted transport: replies come from `reply`, writes are recorded.
    #[derive(Default)]
    pub struct FakeTransport {
        pub written: StdMutex<Vec<String>>,
        pub reply: StdMutex<Option<ReplyFn>>,
        tx: StdMutex<Option<DataSender>>,
    }

    impl FakeTransport {
        pub fn with(reply: impl Fn(&str) -> Vec<Vec<u8>> + Send + Sync + 'static) -> Arc<Self> {
            let t = FakeTransport::default();
            *t.reply.lock().unwrap() = Some(Box::new(reply));
            Arc::new(t)
        }
        pub fn push(&self, data: &[u8]) {
            if let Some(tx) = self.tx.lock().unwrap().as_ref() {
                let _ = tx.send(data.to_vec());
            }
        }
        pub fn drop_link(&self) {
            self.tx.lock().unwrap().take();
        }
        pub fn written(&self) -> Vec<String> {
            self.written.lock().unwrap().clone()
        }
    }

    impl Transport for FakeTransport {
        fn start(&self, data: DataSender) -> Result<()> {
            *self.tx.lock().unwrap() = Some(data);
            Ok(())
        }
        fn write(&self, data: &[u8]) -> Result<()> {
            let text = String::from_utf8_lossy(data).trim_end_matches(['\n', '\r']).to_string();
            self.written.lock().unwrap().push(text.clone());
            let chunks = self.reply.lock().unwrap().as_ref().map(|f| f(&text)).unwrap_or_default();
            for c in chunks {
                self.push(&c);
            }
            Ok(())
        }
        fn close(&self) {}
    }

    const IDN: &[u8] = b"OpenScope,F2C23T,HW4.0,v2026.10.1-u10\n";

    #[tokio::test]
    async fn replies_stream_and_blocks() {
        let t = FakeTransport::with(|c| match c {
            "*IDN?" => vec![IDN.to_vec()],
            "SYS?" => vec![b"=1;V;DCV;;;;;;0;DMM\nLOAD=1".to_vec(), b" PEAK=2\n".to_vec()],
            "WAVE?" => vec![b"=2;V;DCV;;;;;;0;DMM\n#13ab".to_vec(), b"c\n".to_vec()],
            "BODE?" => vec![b"ERR no Bode results\n".to_vec()],
            _ => vec![b"ERR unknown command, try HELP\n".to_vec()],
        });
        let streamed = Arc::new(StdMutex::new(Vec::<String>::new()));
        let s2 = streamed.clone();
        let link = Link::new(t.clone(), LinkOptions::default());
        link.open(
            Some(Arc::new(move |line| {
                let mut v = s2.lock().unwrap();
                let n = v.len();
                v.push(format!("{n}:{line}"));
            })),
            None,
        )
        .unwrap();
        assert_eq!(link.command("SYS?").await.unwrap(), "LOAD=1 PEAK=2");
        assert_eq!(t.written()[0], "*IDN?"); // resync before the first command
        assert_eq!(link.block("WAVE?").await.unwrap(), b"abc");
        assert_eq!(link.block("BODE?").await, Err(Error::TextInsteadOfBlock("ERR no Bode results".into())));
        assert_eq!(*streamed.lock().unwrap(), vec!["0:1;V;DCV;;;;;;0;DMM", "1:2;V;DCV;;;;;;0;DMM"]);
    }

    #[tokio::test]
    async fn timeout_then_resync() {
        let late = Arc::new(AtomicBool::new(false));
        let l2 = late.clone();
        let t = FakeTransport::with(move |c| match c {
            "*IDN?" => vec![IDN.to_vec()],
            "SLOW?" => {
                l2.store(true, Ordering::SeqCst);
                vec![]
            }
            "SCREEN?" => vec![b"DMM\n".to_vec()],
            _ => vec![],
        });
        let opts = LinkOptions {
            line_timeout: Duration::from_millis(120),
            quiet: Duration::from_millis(30),
            ..Default::default()
        };
        let link = Link::new(t.clone(), opts);
        link.open(None, None).unwrap();
        assert!(matches!(link.command("SLOW?").await, Err(Error::Timeout(_))));
        assert!(late.load(Ordering::SeqCst));
        t.push(b"1.234\n"); // the late answer must not be taken for the next reply
        tokio::time::sleep(Duration::from_millis(80)).await;
        assert_eq!(link.command("SCREEN?").await.unwrap(), "DMM");
        assert_eq!(t.written().iter().filter(|w| *w == "*IDN?").count(), 2);
    }

    #[tokio::test]
    async fn closed_fails_pending_command() {
        let t = FakeTransport::with(|c| if c == "*IDN?" { vec![IDN.to_vec()] } else { vec![] });
        let link = Link::new(t.clone(), LinkOptions::default());
        let closed = Arc::new(AtomicBool::new(false));
        let c2 = closed.clone();
        link.open(None, Some(Box::new(move || c2.store(true, Ordering::SeqCst)))).unwrap();
        link.resync().await.unwrap();
        let l2 = link.clone();
        let pending = tokio::spawn(async move { l2.command("SYS?").await });
        tokio::time::sleep(Duration::from_millis(30)).await;
        t.drop_link();
        assert_eq!(pending.await.unwrap(), Err(Error::Closed));
        tokio::time::sleep(Duration::from_millis(20)).await;
        assert!(closed.load(Ordering::SeqCst));
    }
}
