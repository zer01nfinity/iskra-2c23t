// ScpiServer against a real listener on an ephemeral port (ServersSCPITests).
#[path = "servers_util.rs"]
mod util;

use openscope_core::servers::scpi::{error_entry, ieee_block, is_block_query, one_line, take_lines};
use openscope_core::servers::{ScpiServer, SerialGate};
use std::time::Duration;
use util::*;

#[tokio::test(flavor = "multi_thread")]
async fn queries_set_commands_errors_blocks() {
    let runner = FakeRunner::new(5, |c| match c {
        "*IDN?" => text("OpenScope,F2C23T,HW4.0,v2026.10.1-u9"),
        "MEAS?" => text("12.345 V DCV"),
        "WAVE?" => Reply::Bytes(vec![65, 10, 66]),
        "MEAS:MODE XYZ" => Reply::Fail("unknown mode".into()),
        "BODE?" => Reply::Fail("no Bode sweep yet".into()),
        "MULTI?" => text("a\r\nb"),
        _ => text("OK"),
    });
    let scpi = ScpiServer::with_runner(runner.clone());
    let (host, port) = scpi.start(0, false).await.unwrap();
    assert_eq!(host, "127.0.0.1");
    assert!(scpi.is_running());

    let a = TestClient::connect(port).await;
    a.send("*IDN?\nMEAS:MODE DCV\nMEAS?;SYST:ERR?\r\n").await;
    assert_eq!(a.lines(3).await, ["OpenScope,F2C23T,HW4.0,v2026.10.1-u9", "12.345 V DCV", "0,\"No error\""]);
    a.reset();
    a.send("MEAS:MODE XYZ\nSYST:ERR?\nSYST:ERR?\nBODE?\n*OPC?\n").await;
    assert_eq!(a.lines(4).await, ["-200,\"unknown mode\"", "0,\"No error\"", "ERR no Bode sweep yet", "1"]);
    a.reset();
    a.send("WAVE?\n").await;
    let blk = a.wait_for(2.0, |d| d.len() >= 7).await;
    assert_eq!(blk, b"#13A\nB\n");
    a.reset();
    a.send("MULTI?\n").await;
    assert_eq!(a.lines(1).await, ["a b"]);
    a.reset();
    a.send("*CLS\nBOOTLOADER CONFIRM\nSYST:ERR?\n").await;
    let boot = a.lines(1).await;
    assert!(boot[0].starts_with("-221,"), "{}", boot[0]);
    assert!(!runner.commands().iter().any(|c| c.starts_with("BOOTLOADER")));
    a.reset();
    a.send("bootloader?\n").await;
    assert_eq!(a.lines(1).await, ["ERR not allowed"]);

    // two clients share one device: never two commands at once
    let b = TestClient::connect(port).await;
    a.reset();
    a.send("MEAS?\nMEAS?\n").await;
    b.send("*IDN?\nMEAS?\n").await;
    a.lines(2).await;
    b.lines(2).await;
    assert_eq!(runner.max_in_flight(), 1);
    let seen = runner.seen();
    assert_eq!(seen.iter().find(|s| s.0 == "WAVE?").map(|s| s.1), Some(true));
    assert_eq!(seen.iter().find(|s| s.0 == "MEAS?").map(|s| s.1), Some(false));
    assert_eq!(scpi.client_count(), 2);
    a.close().await;
    b.close().await;
    wait_until(2.0, "clients gone", || scpi.client_count() == 0).await;
    scpi.stop();
    assert!(!scpi.is_running());
}

#[tokio::test(flavor = "multi_thread")]
async fn long_lines_client_limit_blocks() {
    let runner = FakeRunner::ok();
    let scpi = ScpiServer::new(runner.clone(), 1, SerialGate::new());
    let (_, port) = scpi.start(0, false).await.unwrap();
    let a = TestClient::connect(port).await;
    a.send(&format!("MEAS:{}?\n", "X".repeat(120))).await;
    assert_eq!(a.lines(1).await, ["ERR bad command"]);
    let b = TestClient::connect(port).await;
    let refused = b.lines(1).await;
    assert!(refused[0].contains("too many clients"));
    b.wait_closed().await;
    // control characters and an endless line without a line end
    a.reset();
    a.send("*CLS\nMEAS:MODE\u{01}DCV\n").await;
    tokio::time::sleep(Duration::from_millis(50)).await;
    a.send(&"Y".repeat(5000)).await;
    tokio::time::sleep(Duration::from_millis(100)).await; // the overflow is seen before the line end arrives
    a.send("\nSYST:ERR?\nSYST:ERR?\nSYST:ERR?\n").await;
    assert_eq!(
        a.lines(3).await,
        ["-112,\"command too long or not printable\"", "-112,\"line too long\"", "0,\"No error\""]
    );
    assert!(runner.commands().is_empty());
    a.close().await;
    assert_eq!(&ieee_block(&[0u8; 12])[..4], b"#212");
    assert_eq!(ieee_block(&[]), b"#10\n");
    scpi.stop();
}

#[tokio::test(flavor = "multi_thread")]
async fn error_queue_is_bounded_and_input_end_flushes_replies() {
    let runner = FakeRunner::new(20, |c| if c == "MEAS?" { text("1 V DCV") } else { Reply::Fail(format!("e\"{c}")) });
    let scpi = ScpiServer::with_runner(runner);
    let (_, port) = scpi.start(0, false).await.unwrap();
    let a = TestClient::connect(port).await;
    let many: Vec<String> = (0..25).map(|i| format!("S{i}")).collect();
    a.send(&(many.join(";") + "\nSYST:ERR?\n")).await;
    // the oldest 5 were dropped
    let first = a.wait_for(3.0, |d| d.contains(&b'\n')).await;
    assert_eq!(String::from_utf8_lossy(&first).split('\n').next().unwrap(), "-200,\"e'S5\"");
    a.reset();
    // half-close after a slow query: the reply still comes, then the server closes
    a.send("MEAS?\n").await;
    a.finish().await;
    assert_eq!(a.lines(1).await, ["1 V DCV"]);
    a.wait_closed().await;
    scpi.stop();
}

#[test]
fn helpers() {
    assert!(is_block_query("wave?"));
    assert!(is_block_query("SCREENSHOT:RLE?"));
    assert!(!is_block_query("WAVE? 1"));
    assert!(!is_block_query("MEAS?"));
    let mut buf = b"A\r\nB;C\nrest".to_vec();
    assert_eq!(take_lines(&mut buf), ["A", "", "B;C"]);
    assert_eq!(buf, b"rest");
    assert_eq!(one_line("a\r\nb\n\nc\rd"), "a b c d");
    assert_eq!(error_entry(-200, "say \"hi\""), "-200,\"say 'hi'\"");
}

#[tokio::test(flavor = "multi_thread")]
async fn network_mode_and_stop_disconnects() {
    let scpi = ScpiServer::with_runner(FakeRunner::ok());
    let (host, port) = scpi.start(0, true).await.unwrap();
    assert_eq!(host, "0.0.0.0");
    let a = TestClient::connect(port).await;
    a.send("*OPC?\n").await;
    assert_eq!(a.lines(1).await, ["1"]);
    scpi.stop();
    a.wait_closed().await;
    assert_eq!(scpi.client_count(), 0);
}
