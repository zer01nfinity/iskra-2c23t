// Ported from the Swift AnalysisDecoderTests (originally apps/desktop/test/
// analysis.test.mjs): UART, I²C and SPI decoders.
use openscope_core::analysis::bus_decoder::*;
use openscope_core::analysis::js_format;
use std::collections::HashSet;

fn bytes_of(s: &str) -> Vec<i64> {
    s.bytes().map(i64::from).collect()
}

/// The same pseudo-random noise as the JS tests (same double arithmetic).
fn noisy(a: &[f64], amp: f64, seed: f64) -> Vec<f64> {
    let mut x = seed;
    a.iter()
        .map(|v| {
            x = (x * 1_103_515_245.0 + 12345.0) % 2_147_483_648.0;
            v + (x / 2_147_483_648.0 - 0.5) * 2.0 * amp
        })
        .collect()
}

fn values(frames: &[DecodedFrame]) -> Vec<i64> {
    frames.iter().filter_map(|f| f.value).collect()
}

#[test]
fn digitize_threshold_hysteresis_flat_line() {
    let lv = digitize(&[0.0, 3300.0, 1700.0, 1600.0, 0.0, 1700.0, 3000.0], None).unwrap();
    assert_eq!(lv, vec![0, 1, 1, 1, 0, 0, 1]); // 1600 / 1700 are inside the band: no change
    assert_eq!(digitize(&[1200.0; 50], None), None);
    assert_eq!(digitize(&[], None), None);
    assert_eq!(digitize(&[10.0, 20.0, 30.0], Some(15.0)), Some(vec![0, 1, 1]));
    assert_eq!(edges(&[0, 1, 1, 0]), vec![LogicEdge { i: 1, rise: true }, LogicEdge { i: 3, rise: false }]);
}

#[test]
fn uart_bytes_auto_baud_noise_inversion_parity_framing() {
    let text = "Hi\r\n";
    let w = synth_uart(text.as_bytes(), &UartSynth::new(115_200.0, 1000.0, 2048));
    let r = decode_uart(&noisy(&w, 60.0, 1.0), 1000.0, &UartOptions::default());
    assert_eq!(r.baud, Some(115_200));
    assert_eq!(values(&r.frames), bytes_of(text));
    assert!(r.frames.iter().all(|f| f.error.is_none()));
    assert_eq!(frames_text(&r.frames), "Hi\\r\\n");
    assert_eq!(auto_baud(&digitize(&w, None).unwrap(), 1000.0), Some(115_200));
    assert!(r.frames[0].start < r.frames[0].end);
    assert!((r.frames[0].start_seconds(1000.0) - r.frames[0].start as f64 * 1e-6).abs() <= 1e-15);
    // idle-low line, decoded with `invert`
    let inv: Vec<f64> = w.iter().map(|v| 3300.0 - v).collect();
    let opts = UartOptions { baud: 115_200, invert: true, ..Default::default() };
    assert_eq!(values(&decode_uart(&inv, 1000.0, &opts).frames), bytes_of(text));
    // a frame cut by the end of the capture is not reported
    let cut = synth_uart(b"AB", &UartSynth::new(115_200.0, 1000.0, 120));
    assert_eq!(values(&decode_uart(&cut, 1000.0, &UartOptions::baud(115_200)).frames), vec![0x41]);
    // framing error: the stop bit held low
    let mut bad = synth_uart(&[0x55], &UartSynth::new(9600.0, 2000.0, 2048));
    let bit = 1e9 / 9600.0 / 2000.0;
    let (a, b) = (js_format::round(2.0 * bit + 9.0 * bit) as usize, js_format::round(2.0 * bit + 10.0 * bit) as usize);
    bad[a..b].fill(0.0);
    assert_eq!(
        decode_uart(&bad, 2000.0, &UartOptions::baud(9600)).frames.first().unwrap().error,
        Some(FrameError::Framing)
    );
    // even parity: 0x55 has four ones -> parity bit 0
    let mut par = vec![3300.0; 2048];
    let bits = [0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1]; // start, 0x55 LSB first, parity 1 (wrong for even), stop
    for (k, b) in bits.iter().enumerate() {
        for x in &mut par[20 + k * 20..40 + k * 20] {
            *x = if *b != 0 { 3300.0 } else { 0.0 };
        }
    }
    let even = UartOptions { baud: 50000, parity: Parity::Even, ..Default::default() };
    let pr = decode_uart(&par, 1000.0, &even);
    assert_eq!(pr.frames.first().unwrap().value, Some(0x55));
    assert_eq!(pr.frames.first().unwrap().error, Some(FrameError::Parity));
    let odd = UartOptions { baud: 50000, parity: Parity::Odd, ..Default::default() };
    assert_eq!(decode_uart(&par, 1000.0, &odd).frames.first().unwrap().error, None);
    assert_eq!(frame_label(&pr.frames[0]), "0x55 'U' ✗");
    assert_eq!(decode_uart(&[0.0; 100], 1000.0, &UartOptions::default()).frames, vec![]);
    assert_eq!(decode_uart(&[0.0; 100], 1000.0, &UartOptions::default()).baud, None);
    assert_eq!(decode_uart(&w, 0.0, &UartOptions::baud(9600)).frames, vec![]);
}

#[test]
fn i2c_start_address_rw_data_ack_nack_stop() {
    let synth = I2cSynth { nack: HashSet::from([1]), ..I2cSynth::new(0x48, &[0x01, 0xA5], 1200) };
    let (scl, sda) = synth_i2c(&synth);
    let frames = decode_i2c(&noisy(&scl, 40.0, 1.0), &noisy(&sda, 40.0, 7.0), None);
    let kinds: Vec<FrameKind> = frames.iter().map(|f| f.kind).collect();
    assert_eq!(kinds, vec![FrameKind::Start, FrameKind::Addr, FrameKind::Data, FrameKind::Data, FrameKind::Stop]);
    assert_eq!(frames[1].value, Some(0x48));
    assert_eq!(frames[1].rw, Some(Direction::Write));
    assert_eq!(frames[1].ack, Some(true));
    assert_eq!([frames[2].value, frames[3].value], [Some(0x01), Some(0xA5)]);
    assert_eq!(frames[3].ack, Some(false));
    assert_eq!(frame_label(&frames[1]), "@48W");
    assert_eq!(frames[3].label(), "0xA5!");
    assert_eq!(frames[0].label(), "S");
    assert_eq!(frames[4].label(), "P");
    let (rd_scl, rd_sda) = synth_i2c(&I2cSynth { rw: 1, ..I2cSynth::new(0x3C, &[0x41], 800) });
    let f2 = decode_i2c(&rd_scl, &rd_sda, None);
    assert_eq!(f2[1].rw, Some(Direction::Read));
    assert_eq!(f2[2].label(), "0x41 'A'");
    assert_eq!(decode_i2c(&[3300.0; 10], &sda, None), vec![]);
}

#[test]
fn spi_all_four_modes_gaps_between_bytes() {
    let bytes = [0x9F, 0x00, 0xFF, 0x5A, 0x81];
    for mode in 0..4 {
        let synth = SpiSynth { gap: 3.0, ..SpiSynth::new(mode >> 1, mode & 1, 2048) };
        let (clk, mosi) = synth_spi(&bytes, &synth);
        let r = decode_spi(&noisy(&clk, 30.0, 1.0), &noisy(&mosi, 30.0, 3.0), &SpiOptions::mode(mode, false));
        assert_eq!(values(&r.frames), bytes.iter().map(|b| *b as i64).collect::<Vec<_>>(), "mode {mode}");
        assert_eq!(r.period_samples, Some(16), "mode {mode}");
    }
    // the wrong clock phase samples on the other edge: shifted bits
    let (clk, mosi) = synth_spi(&[0x9F, 0x5A], &SpiSynth::new(0, 0, 1024));
    let wrong = SpiOptions { cpol: 0, cpha: 1, ..Default::default() };
    assert_ne!(values(&decode_spi(&clk, &mosi, &wrong).frames), vec![0x9F, 0x5A]);
    // LSB first reverses the bits
    let lsb = SpiOptions { lsb_first: true, ..Default::default() };
    assert_eq!(values(&decode_spi(&clk, &mosi, &lsb).frames), vec![0xF9, 0x5A]);
    assert_eq!(decode_spi(&[0.0, 0.0], &[0.0, 0.0], &SpiOptions::default()).frames, vec![]);
}

#[test]
fn decoded_frames_as_csv_and_text() {
    let frames = [
        DecodedFrame::new(FrameKind::Data, Some(0x41), 10, 20),
        DecodedFrame {
            ack: Some(true),
            rw: Some(Direction::Write),
            ..DecodedFrame::new(FrameKind::Addr, Some(0x48), 30, 40)
        },
    ];
    assert_eq!(
        frames_csv(&frames, 1000.0),
        "index,time_us,kind,value_hex,char,ack,rw,error\n0,10.000,data,0x41,A,,,\n1,30.000,addr,0x48,H,ACK,W,\n"
    );
    let mut mixed: Vec<DecodedFrame> =
        [0x41, 0x0A, 0x0D, 0x01, 0x2C].iter().map(|v| DecodedFrame::new(FrameKind::Data, Some(*v), 0, 0)).collect();
    mixed.push(DecodedFrame::new(FrameKind::Stop, None, 0, 0));
    assert_eq!(frames_text(&mixed), "A\\n\\r\\x01,");
    assert!(frames_csv(&mixed[4..5], 1.0).ends_with(",data,0x2C,,,,\n"));
    assert_eq!(DecodedFrame::new(FrameKind::Restart, None, 0, 0).label(), "Sr");
    let addr = DecodedFrame {
        ack: Some(false),
        rw: Some(Direction::Read),
        ..DecodedFrame::new(FrameKind::Addr, Some(0x50), 0, 0)
    };
    assert_eq!(addr.label(), "@50R!");
}
