// Server plumbing: the FIFO gate and the reading JSON (ServersSupportTests).
#[path = "servers_util.rs"]
mod util;

use openscope_core::protocol::commands::CommandRunner;
use openscope_core::protocol::replies::{MeterFlags, MeterReading};
use openscope_core::servers::support::json_string;
use openscope_core::servers::{ReadingPayload, SerialGate};
use std::time::{Duration, SystemTime, UNIX_EPOCH};
use util::*;

#[tokio::test(flavor = "multi_thread", worker_threads = 4)]
async fn serial_gate_runs_one_at_a_time_in_order() {
    let gate = SerialGate::new();
    let runner = FakeRunner::new(2, |_| text("OK"));
    let tasks: Vec<_> = (0..20)
        .map(|i| {
            let (gate, runner) = (gate.clone(), runner.clone());
            tokio::spawn(async move { gate.run(runner.command(&format!("C{i}"))).await.unwrap() })
        })
        .collect();
    for t in tasks {
        t.await.unwrap();
    }
    assert_eq!(runner.max_in_flight(), 1);
    assert_eq!(runner.commands().len(), 20);
}

#[test]
fn reading_payload_json() {
    let mut r = MeterReading::new("4.683", "KOHM", "RES");
    r.flags = MeterFlags { hold: true, ..Default::default() };
    let p = ReadingPayload::new(&r, UNIX_EPOCH + Duration::from_millis(1500));
    assert_eq!(p.t, 1500);
    assert_eq!(p.base, "Ω");
    assert!((p.v.unwrap_or(0.0) - 4683.0).abs() < 1e-9);
    let open = ReadingPayload::new(&MeterReading::new("OL", "OHM", "RES"), SystemTime::UNIX_EPOCH);
    let json = json_string(&open);
    assert!(json.contains("\"v\":null"), "{json}");
    assert_eq!(
        json,
        r#"{"base":"Ω","dmm":true,"flags":{"hazard":0,"hold":false,"lock":false,"rel":false},"mode":"RES","t":0,"unit":"OHM","v":null,"value":"OL"}"#
    );
    // round trip
    assert_eq!(serde_json::from_str::<ReadingPayload>(&json_string(&p)).unwrap(), p);
}

#[tokio::test(flavor = "multi_thread")]
async fn servers_reach_the_demo_meter_through_a_session() {
    use openscope_core::servers::{forward_readings, DeviceAccess, LocalApiServer};
    use openscope_core::session::Session;
    let session = Session::new(tokio::runtime::Handle::current(), true);
    assert!(session.connect().await);
    let api = std::sync::Arc::new(LocalApiServer::new(DeviceAccess::from_session(&session)));
    let ep = api.start(0, true).await.unwrap();
    let sink = api.clone();
    let forward = forward_readings(session.subscribe(), move |r, t| sink.broadcast_reading(r, t));
    let ev = TestClient::connect(ep.port).await;
    ev.send("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").await;
    ev.wait_for(3.0, |d| String::from_utf8_lossy(d).contains("event: reading\ndata: {")).await;
    let c = TestClient::connect(ep.port).await;
    let body = r#"{"command":"*IDN?"}"#;
    c.send(&format!(
        "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {}\r\n\
         Content-Type: application/json\r\nContent-Length: {}\r\n\r\n{body}",
        ep.token,
        body.len()
    ))
    .await;
    c.wait_closed().await;
    assert!(c.text().contains(r#"{"reply":"OpenScope,"#), "{}", c.text());
    forward.abort();
    api.stop();
    session.disconnect().await;
}
