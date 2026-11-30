// Ported from the Swift AnalysisScopeTests (originally apps/desktop/test/
// features.test.mjs and analysis.test.mjs): measurements, spectrum, mask,
// power, V-I, references, PWL / CSV -> ARB.
use openscope_core::analysis::mask::{MaskTester, WaveMask};
use openscope_core::analysis::power::PowerAnalysis;
use openscope_core::analysis::pwl::{self, PwlError, PwlPoint};
use openscope_core::analysis::references::{RefError, RefSlot, RefStore};
use openscope_core::analysis::spectrum::{fft_in_place, Spectrum};
use openscope_core::analysis::vi_curve::{nice_range, ViKind, ViSummary, XyPairs};
use openscope_core::analysis::wave_measurements::WaveMeasurements;
use openscope_core::protocol::commands;
use openscope_core::protocol::replies::WaveCapture;
use std::f64::consts::PI;
use std::time::{Duration, SystemTime};

fn close(a: f64, b: f64, eps: f64) -> bool {
    (a - b).abs() <= eps
}

/// A 2 kHz sine of 1 V amplitude on CH1 and a 1 kHz 0..3.3 V square on
/// CH2, 2048 samples at 1 µs (what the demo capture holds).
fn demo_capture() -> WaveCapture {
    let sample_ns = 1000.0;
    let (mut ch1, mut ch2) = (Vec::new(), Vec::new());
    for k in 0..2048 {
        let t = k as f64 * sample_ns * 1e-9;
        ch1.push(1000.0 * (2.0 * PI * 2000.0 * t).sin());
        ch2.push(if (t * 1000.0) % 1.0 < 0.5 { 3300.0 } else { 0.0 });
    }
    WaveCapture { sample_ns, vdiv_mv: [500.0, 1000.0], ch1, ch2 }
}

#[test]
fn measurements_spectrum_pwl() {
    let w = demo_capture();
    let m = WaveMeasurements::new(&w.ch1, w.sample_ns).unwrap();
    assert!(close(m.vpp, 2000.0, 40.0));
    assert!(close(m.rms, 707.0, 15.0));
    assert!(close(m.freq_hz.unwrap(), 2000.0, 20.0));
    assert!(close(m.mean, 0.0, 10.0)); // 4.1 periods: not quite zero
    let sq = WaveMeasurements::new(&w.ch2, w.sample_ns).unwrap();
    assert!(close(sq.freq_hz.unwrap(), 1000.0, 10.0));
    assert!(close(sq.duty.unwrap(), 50.0, 3.0));
    let sp = Spectrum::new(&w.ch1, w.sample_ns).unwrap();
    assert_eq!(sp.db.len(), 1024);
    assert!((sp.peak.hz - 2000.0).abs() <= 2.0 * sp.bin_hz, "peak {}", sp.peak.hz);
    assert!(close(sp.peak.db, 0.0, 1.5)); // 1 V amplitude
    assert_eq!(Spectrum::new(&[1.0; 15], 1.0), None);
    let text = pwl::to_pwl(&w.ch1[0..3], 20.0, 1);
    let lines: Vec<&str> = text.split('\n').collect();
    assert_eq!(lines[0], "* OpenScope F2C23T capture, 3 samples, 20 ns/sample");
    assert_eq!(lines[1], format!("0.000000e+0 {:.4}", w.ch1[0] / 1000.0));
    assert!(lines[2].starts_with("2.000000e-8 "), "{}", lines[2]);
    assert_eq!(WaveMeasurements::new(&[], 1.0), None);
    assert_eq!(WaveMeasurements::new(&[5.0, 5.0, 5.0], 1.0).unwrap().freq_hz, None);
    assert_eq!(pwl::to_pwl(&[0.0, 1.0, 2.0, 3.0], 1.0, 2).split('\n').count(), 4);
}

#[test]
fn fft_of_an_impulse_is_flat() {
    let mut re = [0.0; 8];
    let mut im = [0.0; 8];
    re[0] = 1.0;
    fft_in_place(&mut re, &mut im);
    for k in 0..8 {
        assert!(close(re[k], 1.0, 1e-12));
        assert!(close(im[k], 0.0, 1e-12));
    }
}

#[test]
fn pass_fail_mask() {
    let reference: Vec<f64> = (0..200).map(|i| 1000.0 * (i as f64 / 10.0).sin()).collect();
    let mask = WaveMask::learn(&reference, 50.0, 1);
    assert!(mask.check(&reference.iter().map(|v| v + 30.0).collect::<Vec<_>>()).pass());
    let mut glitch = reference.clone();
    glitch[120] += 400.0;
    let r = mask.check(&glitch);
    assert!(!r.pass());
    assert_eq!(r.first, Some(120));
    assert_eq!(r.violations, 1);
    let mut t = MaskTester::new();
    assert_eq!(t.check(&reference), None);
    t.learn(&reference, 50.0, 2);
    t.check(&reference);
    t.check(&glitch);
    assert_eq!(t.passed(), 1);
    assert_eq!(t.failed(), 1);
    assert!(!t.last().unwrap().pass());
    t.reset();
    assert_eq!(t.mask(), None);
}

#[test]
fn power_resistive_and_reactive_loads() {
    let n = 2000;
    let sample_ns = 10000.0;
    let f = 250.0;
    let (mut v, mut i, mut j) = (Vec::new(), Vec::new(), Vec::new());
    for k in 0..n {
        let ph = 2.0 * PI * f * k as f64 * sample_ns * 1e-9;
        v.push(1000.0 * ph.sin()); // 1 V peak at the input
        i.push(500.0 * ph.sin()); // 0.5 V on CH2
        j.push(500.0 * (ph - PI / 3.0).sin()); // 60° lag
    }
    let r = PowerAnalysis::new(&v, &i, sample_ns, 10.0, 2.0).unwrap();
    // 10 V peak, 1 A peak: P = 10·1/2 = 5 W, PF 1
    assert!(close(r.p_avg, 5.0, 0.02));
    assert!(close(r.v_rms, 10.0 / 2f64.sqrt(), 0.02));
    assert!(close(r.pf.unwrap(), 1.0, 0.001));
    assert!(close(r.freq_hz.unwrap(), f, 1.0));
    assert!(close(r.energy_j, 5.0 * 0.02, 0.001));
    assert!(close(r.duration_s, 0.02, 1e-12));
    assert_eq!(r.periods, 3); // the crossing at sample 0 is not armed
    assert_eq!(r.p.len(), n);
    let q = PowerAnalysis::new(&v, &j, sample_ns, 10.0, 2.0).unwrap();
    assert!(close(q.pf.unwrap(), 0.5, 0.01));
    assert!(close(q.reactive, 5.0 * (PI / 3.0).sin(), 0.05));
    assert_eq!(PowerAnalysis::new(&[0.0], &[0.0], 1.0, 1.0, 1.0), None);
    // DC: no periods, averaged over the whole capture, no power factor without current
    let dc = PowerAnalysis::new(&[1000.0, 1000.0], &[0.0, 0.0], 1.0, 1.0, 1.0).unwrap();
    assert_eq!(dc.periods, 0);
    assert_eq!(dc.freq_hz, None);
    assert_eq!(dc.pf, None);
}

#[test]
fn vi_resistor_diode_range() {
    let n = 400;
    let (mut v, mut ir, mut id) = (Vec::new(), Vec::new(), Vec::new());
    for k in 0..n {
        let x = 3000.0 * (2.0 * PI * k as f64 / n as f64).sin(); // mV at CH1
        v.push(x);
        ir.push(x / 1000.0 / 1000.0 * 100.0 * 1000.0); // 1 kΩ, 100 Ω shunt -> CH2 mV
        id.push(if x > 600.0 { (x - 600.0) * 0.5 } else { 0.0 });
    }
    let r = XyPairs::from_channels(&v, &ir, Some(100.0));
    let s = ViSummary::new(&r.x, &r.y).unwrap();
    assert!(close(s.ohms, 1000.0, 1.0));
    assert!(s.linear);
    assert_eq!(ViKind::of(Some(&s)), ViKind::Resistor);
    let d = XyPairs::from_channels(&v, &id, Some(100.0));
    let sd = ViSummary::new(&d.x, &d.y).unwrap();
    assert_eq!(ViKind::of(Some(&sd)), ViKind::Diode);
    let knee = sd.knee_fwd.unwrap();
    assert!(knee > 0.6 && knee < 0.9, "{knee}");
    assert_eq!(sd.knee_rev, None);
    let volts: Vec<f64> = v.iter().map(|x| x / 1000.0).collect();
    assert_eq!(ViKind::of(ViSummary::new(&volts, &vec![0.0; n]).as_ref()), ViKind::Open);
    assert_eq!(ViKind::of(None), ViKind::Open);
    assert_eq!(ViSummary::new(&[], &[]), None);
    // a zener conducts both ways past its knees
    let z: Vec<f64> = v
        .iter()
        .map(|&x| {
            if x > 600.0 {
                (x - 600.0) * 0.5
            } else if x < -2000.0 {
                (x + 2000.0) * 0.5
            } else {
                0.0
            }
        })
        .collect();
    let zi: Vec<f64> = z.iter().map(|x| x / 1000.0 / 100.0).collect();
    assert_eq!(ViKind::of(ViSummary::new(&volts, &zi).as_ref()), ViKind::Zener);
    assert_eq!(nice_range(&[0.3, -0.71]), 1.0);
    assert!(close(nice_range(&[0.0042]), 0.005, 1e-15));
    assert_eq!(nice_range(&[]), 1.0);
    assert_eq!(XyPairs::from_channels(&[1000.0, 2000.0], &[500.0], None).y, vec![0.5]);
}

#[test]
fn reference_waveforms_json_round_trip_validation() {
    let mut refs = RefStore::new();
    assert!(!refs.any());
    let wave =
        WaveCapture { sample_ns: 20.0, vdiv_mv: [500.0, 1000.0], ch1: vec![1.0, 2.0, 3.0], ch2: vec![4.0, 5.0, 6.0] };
    refs.save(RefSlot::A, &wave, "golden", SystemTime::now());
    assert!(refs.any());
    let json = refs.json_string();
    assert!(json.contains("\"format\":\"openscope-ref\""), "{json}");
    assert!(json.contains("\"version\":1"), "{json}");
    let mut other = RefStore::new();
    assert_eq!(other.load_json(json.as_bytes()), Ok(vec![RefSlot::A]));
    assert_eq!(other.get(RefSlot::A).unwrap().ch2, vec![4.0, 5.0, 6.0]);
    assert_eq!(other.get(RefSlot::A).unwrap().label, "golden");
    assert_eq!(other.get(RefSlot::A).unwrap().vdiv_mv, vec![500.0, 1000.0]);
    let e = other.load_json(b"{\"format\":\"x\"}").unwrap_err();
    assert_eq!(e, RefError::NotReferenceFile);
    assert_eq!(e.to_string(), "not an OpenScope reference file");
    assert_eq!(other.load_json(b"not json"), Err(RefError::NotReferenceFile));
    let bad = r#"{"format":"openscope-ref","refs":{"B":{"ch1":[1,"x"],"ch2":[1,2],"sampleNs":1}}}"#;
    let e = other.load_json(bad.as_bytes()).unwrap_err();
    assert_eq!(e, RefError::BadReference(RefSlot::B));
    assert_eq!(e.to_string(), "bad reference B");
    let short = r#"{"format":"openscope-ref","refs":{"A":{"ch1":[1],"ch2":[1],"sampleNs":1}}}"#;
    assert!(other.load_json(short.as_bytes()).is_err());
    // a file from the desktop app: no vdiv, a long label, a null slot
    let desktop = format!(
        r#"{{"format":"openscope-ref","version":1,"refs":{{"A":null,"B":{{"ch1":[0,1.5],"ch2":[2,3],"sampleNs":40,"label":"{}"}}}}}}"#,
        "x".repeat(50)
    );
    let mut third = RefStore::new();
    assert_eq!(third.load_json(desktop.as_bytes()), Ok(vec![RefSlot::B]));
    assert_eq!(third.get(RefSlot::B).unwrap().vdiv_mv, vec![0.0, 0.0]);
    assert_eq!(third.get(RefSlot::B).unwrap().label.chars().count(), 40);
    other.clear(Some(RefSlot::A));
    assert!(!other.any());
    // the default label is the UTC time of day
    let mut timed = RefStore::new();
    let wave = WaveCapture { sample_ns: 1.0, vdiv_mv: [0.0, 0.0], ch1: vec![1.0, 2.0], ch2: vec![3.0, 4.0] };
    timed.save(RefSlot::B, &wave, "", SystemTime::UNIX_EPOCH + Duration::from_secs_f64(1_793_190_896.789));
    assert_eq!(timed.get(RefSlot::B).unwrap().label, "12:34:56");
    timed.clear(None);
    assert!(!timed.any());
}

// ---- PWL / CSV -> ARB ----

#[test]
fn spice_numbers() {
    assert!(close(pwl::parse_spice_number("2.5u").unwrap(), 2.5e-6, 1e-20));
    assert_eq!(pwl::parse_spice_number("1m"), Some(1e-3));
    assert_eq!(pwl::parse_spice_number("1M"), Some(1e-3)); // SPICE: M is milli
    assert_eq!(pwl::parse_spice_number("1meg"), Some(1e6));
    assert_eq!(pwl::parse_spice_number("1MEG"), Some(1e6));
    assert_eq!(pwl::parse_spice_number("10k"), Some(1e4));
    assert_eq!(pwl::parse_spice_number("3.3V"), Some(3.3));
    assert_eq!(pwl::parse_spice_number("1e-3s"), Some(1e-3));
    assert_eq!(pwl::parse_spice_number("-.5"), Some(-0.5));
    assert_eq!(pwl::parse_spice_number("+2."), Some(2.0));
    assert_eq!(pwl::parse_spice_number(" 1µ "), Some(1e-6));
    assert_eq!(pwl::parse_spice_number("abc"), None);
    assert_eq!(pwl::parse_spice_number(""), None);
}

#[test]
fn pwl_import_files_inline_continuations_relative_times() {
    let file = "* LTspice\n0 0\n1m 1\n2m 0 ; comment\n";
    assert_eq!(
        pwl::from_pwl(file),
        Ok(vec![PwlPoint::new(0.0, 0.0), PwlPoint::new(1e-3, 1.0), PwlPoint::new(2e-3, 0.0)])
    );
    let inline = "V1 in 0 PWL(0 0 1u 3.3\n+ 2u 3.3 +1u 0)";
    let p = pwl::from_pwl(inline).unwrap();
    assert_eq!(p.len(), 4);
    assert!(close(p[3].t, 3e-6, 1e-15));
    assert_eq!(pwl::from_pwl("time voltage\r\n0 1\r\n1 2"), Ok(vec![PwlPoint::new(0.0, 1.0), PwlPoint::new(1.0, 2.0)]));
    assert_eq!(pwl::from_pwl("0 0\n2 1\n1 0").unwrap_err().to_string(), "PWL time must not go backwards");
    assert_eq!(pwl::from_pwl("0 0"), Err(PwlError::TooFewPoints));
    assert_eq!(pwl::from_pwl("0 0\n1 x").unwrap_err().to_string(), "bad PWL point near \"1 x\"");
    // round trip with the exporter
    let back = pwl::from_pwl(&pwl::to_pwl(&[0.0, 1000.0, -500.0], 1000.0, 1)).unwrap();
    assert_eq!(back.iter().map(|p| p.v).collect::<Vec<_>>(), vec![0.0, 1.0, -0.5]);
    assert!(close(back[2].t, 2e-6, 1e-12));
}

#[test]
fn csv_import_columns_headers_decimal_comma() {
    let vs = |r: Vec<PwlPoint>| r.iter().map(|p| p.v).collect::<Vec<_>>();
    assert_eq!(vs(pwl::from_csv("value\n1\n2\n3").unwrap()), vec![1.0, 2.0, 3.0]);
    assert!(pwl::from_csv("1\n2").unwrap()[0].uniform);
    assert_eq!(pwl::from_csv("t;v\n0;1,5\n0,001;2,5"), Ok(vec![PwlPoint::new(0.0, 1.5), PwlPoint::new(0.001, 2.5)]));
    assert_eq!(
        pwl::from_csv("# c\ntime,volts\n0,0\n1m,1\n"),
        Ok(vec![PwlPoint::new(0.0, 0.0), PwlPoint::new(1e-3, 1.0)])
    );
    assert_eq!(vs(pwl::from_csv("\u{FEFF}t\tv\r\n0\t1\r\n1\t2").unwrap()), vec![1.0, 2.0]);
    assert_eq!(pwl::from_csv("1\nx").unwrap_err().to_string(), "bad CSV row: x");
    assert_eq!(pwl::from_csv("0,1\n1"), Err(PwlError::BadCsvRow("1".into())));
    assert_eq!(pwl::from_csv("0,1\n-1,2"), Err(PwlError::CsvBackwards));
    assert_eq!(pwl::from_csv("header\n1"), Err(PwlError::TooFewRows));
}

#[test]
fn resampling_and_arb_bytes() {
    // triangle 0..1..0 -> 8 points, no endpoint duplicate
    let tri = pwl::resample(&[PwlPoint::new(0.0, 0.0), PwlPoint::new(1.0, 1.0), PwlPoint::new(2.0, 0.0)], 8);
    assert_eq!(tri, vec![0.0, 0.25, 0.5, 0.75, 1.0, 0.75, 0.5, 0.25]);
    // uniform samples wrap around
    assert_eq!(pwl::resample(&pwl::from_csv("0\n1").unwrap(), 4), vec![0.0, 0.5, 1.0, 0.5]);
    let line = [PwlPoint::new(0.0, 1.0), PwlPoint::new(1.0, 2.0)];
    assert_eq!(pwl::resample(&line, 99999).len(), 2048);
    assert_eq!(pwl::resample(&line, 0).len(), 2);
    assert_eq!(pwl::resample(&[PwlPoint::new(1.0, 7.0), PwlPoint::new(1.0, 8.0)], 3), vec![7.0, 7.0, 7.0]);
    assert_eq!(pwl::resample(&[], 8), Vec::<f64>::new());
    let a = pwl::to_arb_bytes(&[-1.0, 0.0, 1.0]);
    assert_eq!(a.bytes, vec![0, 128, 255]);
    assert_eq!(a.vpp, 2.0);
    assert_eq!(a.min, -1.0);
    assert_eq!(a.max, 1.0);
    assert_eq!(pwl::to_arb_bytes(&[5.0, 5.0]).bytes, vec![128, 128]);
    assert_eq!(pwl::period_of(&[PwlPoint::new(0.0, 0.0), PwlPoint::new(0.02, 1.0)]), Some(0.02));
    assert_eq!(pwl::period_of(&pwl::from_csv("1\n2").unwrap()), None);
    // the bytes fit the ARB upload
    let lines = commands::arb_upload(&pwl::to_arb_bytes(&tri).bytes).unwrap();
    assert_eq!(lines.first().unwrap(), "ARB:LOAD 8");
}
