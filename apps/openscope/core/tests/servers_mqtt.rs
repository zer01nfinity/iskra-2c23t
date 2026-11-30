// MqttPublisher: byte-exact packet tests and a fake broker (ServersMQTTTests).
#[path = "servers_util.rs"]
mod util;

use openscope_core::protocol::replies::MeterReading;
use openscope_core::servers::mqtt::{packet, Will};
use openscope_core::servers::{MqttConfig, MqttError, MqttPublisher, MqttState, ReadingPayload};
use openscope_core::snapshot::DeviceSnapshot;
use std::sync::{Arc, Mutex};
use std::time::{Duration, UNIX_EPOCH};
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::{TcpListener, TcpStream};
use tokio::task::JoinHandle;
use util::*;

#[derive(Debug, Clone, PartialEq, Eq)]
struct Connect {
    flags: u8,
    client_id: String,
    keepalive: u16,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct Publish {
    topic: String,
    payload: String,
    retain: bool,
}

fn publish(topic: &str, payload: &str, retain: bool) -> Publish {
    Publish { topic: topic.into(), payload: payload.into(), retain }
}

#[derive(Default)]
struct Log {
    connects: Vec<Connect>,
    publishes: Vec<Publish>,
    pings: usize,
    disconnected: bool,
}

/// A tiny broker: accepts CONNECT (or refuses with `code`), records PUBLISHes.
struct FakeBroker {
    port: u16,
    log: Arc<Mutex<Log>>,
    sockets: Arc<Mutex<Vec<JoinHandle<()>>>>,
    listener: JoinHandle<()>,
}

impl FakeBroker {
    async fn new(code: u8) -> FakeBroker {
        let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
        let port = listener.local_addr().unwrap().port();
        let log = Arc::new(Mutex::new(Log::default()));
        let sockets = Arc::new(Mutex::new(Vec::new()));
        let (l, s) = (log.clone(), sockets.clone());
        let listener = tokio::spawn(async move {
            while let Ok((stream, _)) = listener.accept().await {
                let task = tokio::spawn(Self::serve(stream, l.clone(), code));
                s.lock().unwrap().push(task);
            }
        });
        FakeBroker { port, log, sockets, listener }
    }

    async fn serve(mut stream: TcpStream, log: Arc<Mutex<Log>>, code: u8) {
        let mut buf = Vec::new();
        let mut chunk = vec![0u8; 65536];
        loop {
            let n = match stream.read(&mut chunk).await {
                Ok(0) | Err(_) => return,
                Ok(n) => n,
            };
            buf.extend_from_slice(&chunk[..n]);
            let parsed = packet::parse(&buf);
            buf = parsed.rest;
            for p in parsed.packets {
                let b = &p.body;
                match p.kind {
                    1 => {
                        let id_len = (b[10] as usize) << 8 | b[11] as usize;
                        log.lock().unwrap().connects.push(Connect {
                            flags: b[7],
                            client_id: String::from_utf8_lossy(&b[12..12 + id_len]).into(),
                            keepalive: (b[8] as u16) << 8 | b[9] as u16,
                        });
                        let _ = stream.write_all(&[0x20, 0x02, 0x00, code]).await;
                    }
                    3 => {
                        let tl = (b[0] as usize) << 8 | b[1] as usize;
                        log.lock().unwrap().publishes.push(Publish {
                            topic: String::from_utf8_lossy(&b[2..2 + tl]).into(),
                            payload: String::from_utf8_lossy(&b[2 + tl..]).into(),
                            retain: p.flags & 1 == 1,
                        });
                    }
                    12 => {
                        log.lock().unwrap().pings += 1;
                        let _ = stream.write_all(&[0xD0, 0x00]).await;
                    }
                    14 => log.lock().unwrap().disconnected = true,
                    _ => {}
                }
            }
        }
    }

    fn connects(&self) -> Vec<Connect> {
        self.log.lock().unwrap().connects.clone()
    }

    fn publishes(&self) -> Vec<Publish> {
        self.log.lock().unwrap().publishes.clone()
    }

    fn disconnected(&self) -> bool {
        self.log.lock().unwrap().disconnected
    }

    /// Drops the first connection, like a broker restart.
    fn drop_first(&self) {
        if let Some(t) = self.sockets.lock().unwrap().first() {
            t.abort();
        }
    }

    fn close(&self) {
        self.listener.abort();
        for t in self.sockets.lock().unwrap().iter() {
            t.abort();
        }
    }
}

fn config(port: u16) -> MqttConfig {
    MqttConfig { port: Some(port), ..MqttConfig::new("127.0.0.1") }
}

#[test]
fn packets() {
    assert_eq!(packet::remaining_length(0).unwrap(), [0]);
    assert_eq!(packet::remaining_length(127).unwrap(), [127]);
    assert_eq!(packet::remaining_length(128).unwrap(), [0x80, 0x01]);
    assert_eq!(packet::remaining_length(16383).unwrap(), [0xFF, 0x7F]);
    assert_eq!(packet::remaining_length(2_097_152).unwrap(), [0x80, 0x80, 0x80, 0x01]);
    assert_eq!(packet::remaining_length(268_435_455).unwrap(), [0xFF, 0xFF, 0xFF, 0x7F]);
    assert!(packet::remaining_length(268_435_456).is_err());

    let will = Will { topic: "t/online".into(), payload: "false".into(), retain: true };
    let c = packet::connect("ab", "u", "p", 30, Some(&will), true).unwrap();
    // fixed header, "MQTT", level 4, flags: user+pass+will retain+will+clean
    assert_eq!(c[0], 0x10);
    assert_eq!(c[2..10], [0, 4, 77, 81, 84, 84, 4, 0xC0 | 0x20 | 0x04 | 0x02]);
    assert_eq!(c[10..12], [0, 30]);
    let mut payload: Vec<u8> = vec![0, 2, 97, 98, 0, 8];
    payload.extend(b"t/online");
    payload.extend([0, 5]);
    payload.extend(b"false");
    payload.extend([0, 1, 117, 0, 1, 112]);
    assert_eq!(c[12..], payload[..]);
    assert_eq!(c[1] as usize, c.len() - 2);
    // no user name: neither user nor password flag
    let anon = packet::connect("x", "", "p", 30, None, true).unwrap();
    assert_eq!(anon[9], 0x02);
    assert_eq!(anon, [0x10, 13, 0, 4, 77, 81, 84, 84, 4, 0x02, 0, 30, 0, 1, 120]);

    let p = packet::publish("a/b", "hi", true).unwrap();
    assert_eq!(p, [0x31, 7, 0, 3, 97, 47, 98, 104, 105]);
    assert_eq!(packet::publish("a", "", false).unwrap(), [0x30, 3, 0, 1, 97]);
    assert_eq!(packet::publish("a/#", "x", false), Err(MqttError::BadTopic));
    assert!(packet::publish("a/+/b", "x", false).is_err());
    assert!(packet::publish("", "x", false).is_err());
    assert!(packet::connect(&"x".repeat(70000), "", "", 30, None, true).is_err());
    assert_eq!(packet::PING, [0xC0, 0]);
    assert_eq!(packet::DISCONNECT, [0xE0, 0]);

    let mut stream = p.clone();
    stream.extend([0x20, 0x02, 0, 0, 0x30]);
    let parsed = packet::parse(&stream);
    assert_eq!(parsed.packets.iter().map(|p| p.kind).collect::<Vec<_>>(), [3, 2]);
    assert_eq!(parsed.packets[0].flags, 1);
    assert_eq!(parsed.rest, [0x30]);
    assert!(!parsed.malformed);
    // a long PUBLISH split anywhere comes back whole
    let long = packet::publish("t", &"z".repeat(300), false).unwrap();
    for cut in [1, 2, 3, 100, long.len() - 1] {
        let a = packet::parse(&long[..cut]);
        assert!(a.packets.is_empty());
        let mut joined = a.rest.clone();
        joined.extend_from_slice(&long[cut..]);
        let b = packet::parse(&joined);
        assert_eq!(b.packets.first().map(|p| p.body.len()), Some(303));
        assert!(b.rest.is_empty());
    }
    assert!(packet::parse(&[0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0x01]).malformed);
    assert_eq!(packet::connack_error(4), "bad user name or password");
    assert_eq!(packet::connack_error(9), "refused (9)");
}

#[tokio::test(flavor = "multi_thread")]
async fn connect_publish_reconnect_stop() {
    let broker = FakeBroker::new(0).await;
    let m = MqttPublisher::with_retry(
        tokio::runtime::Handle::current(),
        Duration::from_millis(200),
        Duration::from_secs(60),
    );
    let log = Arc::new(Mutex::new(Vec::<MqttState>::new()));
    let l = log.clone();
    m.set_on_change(Some(Arc::new(move |s| l.lock().unwrap().push(s.state))));
    assert!(m.start(&MqttConfig { prefix: "a/#".into(), ..MqttConfig::new("127.0.0.1") }).is_err());
    assert!(m.start(&MqttConfig::new(" ")).is_err());
    assert!(!m.status_update(&serde_json::json!({"connected": true}))); // before the broker: kept for later
    m.start(&MqttConfig {
        prefix: "lab/meter/".into(),
        client_id: Some("test1".into()),
        keepalive: 1,
        ..config(broker.port)
    })
    .unwrap();
    assert_eq!(m.status().broker, format!("127.0.0.1:{}", broker.port));
    wait_until(3.0, "on", || m.status().state == MqttState::On).await;
    assert_eq!(broker.connects()[0].client_id, "test1");
    assert_eq!(broker.connects()[0].flags & 0x24, 0x24); // will + will retain
    assert_eq!(broker.connects()[0].keepalive, 5); // clamped
    assert!(m.reading_at(&MeterReading::new("1.5", "V", "DCV"), UNIX_EPOCH));
    wait_until(3.0, "3 publishes", || broker.publishes().len() >= 3).await;
    let p = broker.publishes();
    assert_eq!(p[0], publish("lab/meter/online", "true", true));
    assert_eq!(p[1], publish("lab/meter/status", r#"{"connected":true}"#, true));
    assert_eq!(p[2].topic, "lab/meter/reading");
    assert!(!p[2].retain);
    let r: ReadingPayload = serde_json::from_str(&p[2].payload).unwrap();
    assert_eq!(r.v, Some(1.5));
    assert_eq!(r.base, "V");
    assert_eq!(m.status().sent, 1);

    // the broker drops the connection: the publisher comes back by itself
    broker.drop_first();
    wait_until(3.0, "waiting", || m.status().state == MqttState::Waiting).await;
    assert!(!m.reading_at(&MeterReading::new("2", "V", "DCV"), UNIX_EPOCH));
    wait_until(4.0, "reconnect", || m.status().state == MqttState::On && broker.connects().len() == 2).await;
    // the status is sent again on reconnect
    wait_until(3.0, "status again", || {
        broker.publishes().iter().filter(|p| p.topic == "lab/meter/status").count() == 2
    })
    .await;
    assert!(m.device_status(&DeviceSnapshot { connected: true, screen: "DMM".into(), ..Default::default() }));
    wait_until(3.0, "device status", || broker.publishes().last().is_some_and(|p| p.payload.contains("batteryPct")))
        .await;
    assert_eq!(
        broker.publishes().last().unwrap().payload,
        r#"{"batteryPct":null,"charging":null,"connected":true,"hw":null,"screen":"DMM","version":null}"#
    );
    m.stop();
    wait_until(3.0, "DISCONNECT", || broker.disconnected()).await;
    assert_eq!(broker.publishes().last(), Some(&publish("lab/meter/online", "false", true)));
    assert_eq!(m.status().state, MqttState::Off);
    assert_eq!(m.status().broker, "");
    wait_until(2.0, "off reported", || log.lock().unwrap().last() == Some(&MqttState::Off)).await;
    let states = log.lock().unwrap().clone();
    assert_eq!(states[..4], [MqttState::Connecting, MqttState::On, MqttState::Waiting, MqttState::Connecting]);
    broker.close();
}

#[tokio::test(flavor = "multi_thread")]
async fn refused_login_is_reported_and_retried() {
    let broker = FakeBroker::new(4).await;
    let m = MqttPublisher::with_retry(
        tokio::runtime::Handle::current(),
        Duration::from_millis(100),
        Duration::from_secs(60),
    );
    m.start(&MqttConfig { username: "x".into(), password: "y".into(), ..config(broker.port) }).unwrap();
    wait_until(3.0, "waiting", || m.status().state == MqttState::Waiting).await;
    assert_eq!(m.status().error, "bad user name or password");
    assert_eq!(broker.connects()[0].flags & 0xC0, 0xC0);
    assert!(broker.connects()[0].client_id.starts_with("openscope-"));
    wait_until(3.0, "retry", || broker.connects().len() >= 2).await;
    m.stop();
    broker.close();
}

#[tokio::test(flavor = "multi_thread")]
async fn no_broker_is_waiting_with_error() {
    // a port nobody listens on: bind and release one
    let port = TcpListener::bind("127.0.0.1:0").await.unwrap().local_addr().unwrap().port();
    tokio::time::sleep(Duration::from_millis(50)).await;
    let m =
        MqttPublisher::with_retry(tokio::runtime::Handle::current(), Duration::from_secs(5), Duration::from_secs(60));
    m.start(&config(port)).unwrap();
    wait_until(3.0, "waiting", || m.status().state == MqttState::Waiting).await;
    assert!(!m.status().error.is_empty());
    m.stop();
    assert_eq!(m.status().state, MqttState::Off);
    // TLS picks the TLS port
    let t = m.start(&MqttConfig { tls: true, ..MqttConfig::new("127.0.0.1") }).unwrap();
    assert_eq!(t.broker, "127.0.0.1:8883");
    assert_eq!(t.state, MqttState::Connecting);
    m.stop();
}

#[tokio::test(flavor = "multi_thread")]
async fn tls_handshake_failure_is_reported() {
    // a plain TCP peer that hangs up: the TLS handshake fails, the publisher waits
    let listener = TcpListener::bind("127.0.0.1:0").await.unwrap();
    let port = listener.local_addr().unwrap().port();
    let server = tokio::spawn(async move {
        while let Ok((s, _)) = listener.accept().await {
            drop(s);
        }
    });
    let m =
        MqttPublisher::with_retry(tokio::runtime::Handle::current(), Duration::from_secs(5), Duration::from_secs(60));
    m.start(&MqttConfig { tls: true, ..config(port) }).unwrap();
    wait_until(3.0, "waiting", || m.status().state == MqttState::Waiting).await;
    assert!(!m.status().error.is_empty());
    m.stop();
    server.abort();
}
