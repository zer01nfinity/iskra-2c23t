// LocalApiServer against a real listener on an ephemeral port (ServersAPITests).
#[path = "servers_util.rs"]
mod util;

use openscope_core::protocol::replies::{Idn, MeterReading, SystemInfo};
use openscope_core::servers::api::{self, constant_time_equal, is_local_host, make_token, prom_number};
use openscope_core::servers::http::{parse, path_of, ParseResult};
use openscope_core::servers::{DeviceAccess, LocalApiServer, ServerError};
use openscope_core::snapshot::DeviceSnapshot;
use serde_json::Value;
use std::collections::HashMap;
use std::sync::Arc;
use std::time::{Duration, UNIX_EPOCH};
use util::*;

fn snapshot() -> DeviceSnapshot {
    DeviceSnapshot {
        connected: true,
        demo: false,
        idn: Idn::parse("OpenScope,F2C23T,HW4.0,v2026.10.1-u10"),
        reading: Some(MeterReading::new("12.345", "V", "DCV")),
        reading_time: Some(UNIX_EPOCH + Duration::from_secs(1)),
        system: Some(SystemInfo { load_pct: 30.0, battery_mv: 3950, battery_pct: 80, ..Default::default() }),
        screen: "DMM".into(),
    }
}

fn server(runner: Arc<FakeRunner>, snap: DeviceSnapshot) -> LocalApiServer {
    LocalApiServer::new(DeviceAccess::new(runner, move || snap.clone()))
}

/// A raw request; returns (status, headers, body) after the server closes.
async fn raw(port: u16, request: &str) -> (u16, HashMap<String, String>, String) {
    let c = TestClient::connect(port).await;
    c.send(request).await;
    c.wait_closed().await;
    let text = c.text();
    let status = text.split(' ').nth(1).and_then(|s| s.parse().ok()).unwrap_or(0);
    let (head, body) = text.split_once("\r\n\r\n").unwrap_or((&text, ""));
    let headers = head
        .split("\r\n")
        .skip(1)
        .filter_map(|l| l.split_once(": "))
        .map(|(k, v)| (k.to_lowercase(), v.to_string()))
        .collect();
    (status, headers, body.to_string())
}

async fn get(port: u16, path: &str) -> (u16, HashMap<String, String>, String) {
    raw(port, &format!("GET /{path} HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n\r\n")).await
}

async fn post(port: u16, body: &str, token: Option<&str>, kind: &str) -> (u16, String) {
    let auth = token.map(|t| format!("Authorization: Bearer {t}\r\n")).unwrap_or_default();
    let req = format!(
        "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n{auth}Content-Type: {kind}\r\nContent-Length: {}\r\n\r\n{body}",
        body.len()
    );
    let (status, _, body) = raw(port, &req).await;
    (status, body)
}

const JSON: &str = "application/json";

#[tokio::test(flavor = "multi_thread")]
async fn readings_metrics_events_host_check() {
    let api = server(FakeRunner::ok(), snapshot());
    let ep = api.start(0, false).await.unwrap();
    assert!(api.is_running());
    assert!(ep.url.starts_with("http://127.0.0.1:"));
    let port = ep.port;

    let (status, headers, body) = get(port, "api/reading").await;
    assert_eq!(status, 200);
    assert_eq!(headers["cache-control"], "no-store");
    assert_eq!(headers["x-content-type-options"], "nosniff");
    let obj: Value = serde_json::from_str(&body).unwrap();
    assert_eq!(obj["connected"], true);
    assert_eq!(obj["reading"]["v"].as_f64(), Some(12.345));
    assert_eq!(obj["reading"]["t"].as_i64(), Some(1000));

    let state: Value = serde_json::from_str(&get(port, "api/state").await.2).unwrap();
    assert_eq!(state["screen"], "DMM");
    assert_eq!(state["idn"]["hw"], "HW4.0");
    assert_eq!(state["system"]["batteryPct"].as_i64(), Some(80));

    let (m_status, m_headers, m) = get(port, "metrics").await;
    assert_eq!(m_status, 200);
    assert_eq!(m_headers["content-type"], "text/plain; version=0.0.4");
    assert!(m.contains("openscope_reading{unit=\"V\",mode=\"DCV\"} 12.345"), "{m}");
    assert!(m.contains("openscope_battery_percent 80"), "{m}");

    // a page served from another name that resolves to 127.0.0.1
    let (evil, _, evil_body) = raw(port, "GET /api/state HTTP/1.1\r\nHost: evil.example:80\r\n\r\n").await;
    assert_eq!(evil, 403);
    assert_eq!(evil_body, r#"{"error":"forbidden host"}"#);
    assert_eq!(raw(port, "GET /api/state HTTP/1.1\r\n\r\n").await.0, 403);
    assert_eq!(raw(port, "GET /api/events HTTP/1.1\r\nHost: evil.example\r\n\r\n").await.0, 403);
    let local = raw(port, &format!("GET /api/reading?x=1 HTTP/1.1\r\nHost: LOCALHOST:{port}\r\n\r\n")).await.0;
    assert_eq!(local, 200);
    assert_eq!(raw(port, "GET /nope HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").await.0, 404);

    // SSE
    let ev = TestClient::connect(port).await;
    ev.send("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: text/event-stream\r\n\r\n").await;
    let head = ev.wait_for(2.0, |d| String::from_utf8_lossy(d).contains(": openscope\n\n")).await;
    assert!(String::from_utf8_lossy(&head).starts_with("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream"));
    wait_until(2.0, "SSE client", || api.event_client_count() == 1).await;
    ev.reset();
    api.broadcast_reading(&MeterReading::new("1.5", "V", "DCV"), UNIX_EPOCH + Duration::from_secs(2));
    let event = ev.wait_for(2.0, |d| String::from_utf8_lossy(d).ends_with("\n\n")).await;
    let text = String::from_utf8_lossy(&event);
    assert!(text.starts_with("event: reading\ndata: {"), "{text}");
    assert!(text.contains(r#""v":1.5"#), "{text}");
    ev.close().await;
    wait_until(2.0, "SSE client gone", || api.event_client_count() == 0).await;

    // stop() ends open streams
    let ev2 = TestClient::connect(port).await;
    ev2.send("GET /api/events HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n").await;
    ev2.wait_for(2.0, |d| !d.is_empty()).await;
    api.stop();
    ev2.wait_closed().await;
    assert!(!api.is_running());
}

#[tokio::test(flavor = "multi_thread")]
async fn commands_need_control_and_token() {
    {
        let runner = FakeRunner::ok();
        let api = server(runner.clone(), snapshot());
        let ep = api.start(0, false).await.unwrap();
        let (status, body) = post(ep.port, r#"{"command":"KEY OK"}"#, Some(&ep.token), JSON).await;
        assert_eq!(status, 403);
        assert_eq!(body, r#"{"error":"control is disabled in the app"}"#);
        assert!(runner.commands().is_empty());
        api.stop();
    }
    let runner = FakeRunner::ok();
    let api = server(runner.clone(), snapshot());
    let ep = api.start(0, true).await.unwrap();
    let (port, token) = (ep.port, ep.token.as_str());
    assert_eq!(token.len(), 32);
    assert_eq!(api.status().token, token);
    assert_eq!(post(port, r#"{"command":"MEAS:MODE DCV"}"#, Some("wrong"), JSON).await.0, 401);
    assert_eq!(post(port, r#"{"command":"MEAS:MODE DCV"}"#, None, JSON).await.0, 401);
    assert_eq!(post(port, r#"{"command":"MEAS:MODE DCV"}"#, Some(token), "text/plain").await.0, 415);
    assert_eq!(post(port, r#"{"command":"A\nB"}"#, Some(token), JSON).await.0, 400);
    assert_eq!(post(port, r#"{"command":"   "}"#, Some(token), JSON).await.0, 400);
    let long = format!(r#"{{"command":"{}"}}"#, "X".repeat(96));
    assert_eq!(post(port, &long, Some(token), JSON).await.0, 400);
    assert_eq!(post(port, "{not json", Some(token), JSON).await.0, 400);
    assert_eq!(post(port, r#"{"command":"BOOTLOADER CONFIRM"}"#, Some(token), JSON).await.0, 403);
    assert_eq!(post(port, r#"{"command":" bootloader"}"#, Some(token), JSON).await.0, 403);
    let (ok, body) = post(port, r#"{"command":"MEAS:MODE DCV"}"#, Some(token), JSON).await;
    assert_eq!(ok, 200);
    assert_eq!(body, r#"{"reply":"OK"}"#);
    assert_eq!(runner.commands(), ["MEAS:MODE DCV"]);
    api.stop();
}

#[tokio::test(flavor = "multi_thread")]
async fn device_errors_are_502() {
    let runner = FakeRunner::new(0, |_| Reply::Fail("unknown mode".into()));
    let api = server(runner, DeviceSnapshot::default());
    let ep = api.start(0, true).await.unwrap();
    let (status, body) = post(ep.port, r#"{"command":"MEAS:MODE XYZ"}"#, Some(&ep.token), JSON).await;
    assert_eq!(status, 502);
    assert_eq!(body, r#"{"error":"unknown mode"}"#);
    api.stop();
}

#[tokio::test(flavor = "multi_thread")]
async fn malformed_and_oversized_requests() {
    let runner = FakeRunner::ok();
    let api = server(runner.clone(), snapshot());
    let ep = api.start(0, true).await.unwrap();
    let (port, token) = (ep.port, ep.token.as_str());
    assert_eq!(raw(port, "garbage\r\n\r\n").await.0, 400);
    assert_eq!(raw(port, "GET / HTTP/2.0\r\nHost: 127.0.0.1\r\n\r\n").await.0, 505);
    let big = "a".repeat(5000);
    let too_big = raw(
        port,
        &format!(
            "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {token}\r\n\
             Content-Type: application/json\r\nContent-Length: {}\r\n\r\n{big}",
            big.len()
        ),
    )
    .await;
    assert_eq!(too_big.0, 413);
    let chunked =
        raw(port, "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n").await;
    assert_eq!(chunked.0, 411);
    let huge = raw(port, &format!("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX: {}", "b".repeat(20000))).await;
    assert_eq!(huge.0, 431);
    assert_eq!(raw(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nBad Header: x\r\n\r\n").await.0, 400);
    // a body that arrives in pieces, after 100 Continue
    let c = TestClient::connect(port).await;
    let json = r#"{"command":"MEAS?"}"#;
    c.send(&format!(
        "POST /api/command HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer {token}\r\n\
         Content-Type: application/json\r\nExpect: 100-continue\r\nContent-Length: {}\r\n\r\n",
        json.len()
    ))
    .await;
    c.wait_for(2.0, |d| d.starts_with(b"HTTP/1.1 100 Continue\r\n\r\n")).await;
    c.send(&json[..5]).await;
    tokio::time::sleep(Duration::from_millis(20)).await;
    c.send(&json[5..]).await;
    c.wait_closed().await;
    assert!(c.text().contains("HTTP/1.1 200 OK"), "{}", c.text());
    assert_eq!(runner.commands(), ["MEAS?"]);
    assert!(api.is_running()); // still serving
    assert_eq!(get(port, "").await.0, 200);
    api.stop();
}

#[tokio::test(flavor = "multi_thread")]
async fn restart_gives_new_token_and_busy_port_fails() {
    let api = server(FakeRunner::ok(), DeviceSnapshot::default());
    let first = api.start(0, false).await.unwrap();
    let second = api.start(0, false).await.unwrap();
    assert_ne!(first.token, second.token);
    let other = server(FakeRunner::ok(), DeviceSnapshot::default());
    match other.start(second.port, false).await {
        Err(ServerError::ListenFailed(text)) => assert!(!text.is_empty()),
        other => panic!("port in use: {other:?}"),
    }
    assert!(!other.is_running());
    // a stop and a start on the same port right after it
    api.stop();
    let again = api.start(second.port, false).await.unwrap();
    assert_eq!(again.port, second.port);
    api.stop();
}

#[test]
fn metrics_without_reading() {
    assert_eq!(
        api::metrics(&DeviceSnapshot::default()),
        "# HELP openscope_connected 1 when the meter is connected.\n# TYPE openscope_connected gauge\nopenscope_connected 0\n"
    );
    let m = api::metrics(&snapshot());
    assert!(
        m.ends_with(
            "openscope_battery_volts 3.95\n# TYPE openscope_cpu_load_percent gauge\nopenscope_cpu_load_percent 30\n"
        ),
        "{m}"
    );
    // OPEN / OL: no reading sample
    let mut open = snapshot();
    open.reading = Some(MeterReading::new("OL", "OHM", "RES"));
    assert!(!api::metrics(&open).contains("openscope_reading{"));
    // label escaping
    let mut odd = snapshot();
    odd.reading = Some(MeterReading::new("1", "V", "A\"B\\C\nD"));
    assert!(api::metrics(&odd).contains(r#"mode="A\"B\\C D"} 1"#));
}

#[test]
fn pure_helpers() {
    for ok in ["localhost", "127.0.0.1", "[::1]", "LOCALHOST:8080", "127.0.0.1:1"] {
        assert!(is_local_host(Some(ok)), "{ok}");
    }
    for bad in [
        None,
        Some(""),
        Some("evil.example"),
        Some("127.0.0.1.evil.example"),
        Some("localhost:"),
        Some("localhost:80x"),
        Some("127.0.0.2"),
    ] {
        assert!(!is_local_host(bad), "{bad:?}");
    }
    assert!(constant_time_equal("abc", "abc"));
    assert!(!constant_time_equal("abc", "abd"));
    assert!(!constant_time_equal("abc", "abcd"));
    let t = make_token();
    assert_eq!(t.len(), 32);
    assert!(t.chars().all(|c| c.is_ascii_hexdigit()));
    assert_ne!(t, make_token());
    assert_eq!(prom_number(80.0), "80");
    assert_eq!(prom_number(-0.5), "-0.5");
    assert_eq!(prom_number(f64::INFINITY), "+Inf");
    assert_eq!(prom_number(1e-5), "1e-05");
    assert_eq!(prom_number(1.5e20), "1.5e+20");
}

#[test]
fn parser() {
    let complete = |s: &str| match parse(s.as_bytes(), 16384, 4096) {
        ParseResult::Complete(r) => r,
        other => panic!("{other:?}"),
    };
    let r = complete("GET /a/b?x=1 HTTP/1.1\r\nHost: localhost\r\nX-A:  v \r\n\r\n");
    assert_eq!(r.path, "/a/b");
    assert_eq!(r.header("x-a"), Some("v"));
    assert_eq!(r.header("HOST"), Some("localhost"));
    assert_eq!(
        parse(b"GET / HTTP/1.1\r\nHost: x\r\n", 16384, 4096),
        ParseResult::Incomplete { expect_continue: false }
    );
    assert_eq!(
        parse(b"POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nab", 16384, 4096),
        ParseResult::Incomplete { expect_continue: false }
    );
    assert_eq!(complete("POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nabcdEXTRA").body, b"abcd");
    assert_eq!(
        parse(b"POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n", 16384, 4096),
        ParseResult::Failure { status: 400, message: "bad Content-Length".into() }
    );
    assert_eq!(path_of("http://localhost:1/x/y?z"), "/x/y");
}
