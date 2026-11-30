// Ported from the Swift AnalysisStatsTests (originally apps/desktop/test/
// analysis.test.mjs and features.test.mjs): statistics, battery test, servo,
// alarms.
use openscope_core::analysis::alarm::{parse_si, Alarm, AlarmConfig, AlarmState};
use openscope_core::analysis::battery_test::*;
use openscope_core::analysis::meter::MeterSample;
use openscope_core::analysis::servo::{self, ServoSettings};
use openscope_core::analysis::statistics::*;

fn close(a: f64, b: f64, eps: f64) -> bool {
    (a - b).abs() <= eps
}

#[test]
fn histogram_fit_and_drift() {
    let h = Histogram::new(&[1.0, 2.0, 2.0, 3.0, 3.0, 3.0, 4.0, 4.0, 5.0], 5).unwrap();
    assert_eq!(h.counts, vec![1, 2, 3, 2, 1]);
    assert_eq!(h.mean, 3.0);
    assert!(close(h.std, 1.5f64.sqrt(), 1e-12));
    assert_eq!(h.n, 9);
    assert_eq!(Histogram::new(&[7.0, 7.0, 7.0], 0).unwrap().counts, vec![3]);
    assert_eq!(Histogram::new(&[], 0), None);
    let sines: Vec<f64> = (0..1000).map(|i| (i as f64).sin()).collect();
    let auto = Histogram::new(&sines, 0).unwrap();
    assert!((5..=60).contains(&auto.counts.len()));
    assert_eq!(auto.counts.iter().sum::<usize>(), 1000);
    let fit = LinearFit::new(&[0.0, 1.0, 2.0, 3.0], &[1.0, 3.0, 5.0, 7.0]).unwrap();
    assert_eq!([fit.slope, fit.intercept, fit.r2], [2.0, 1.0, 1.0]);
    assert_eq!(LinearFit::new(&[1.0, 1.0], &[1.0, 2.0]), None);
    assert_eq!(LinearFit::new(&[1.0], &[1.0]), None);
    // 1 mV per minute over ten minutes of readings
    let times: Vec<f64> = (0..=600).map(|i| 1e6 + i as f64 * 1000.0).collect();
    let vals: Vec<f64> = times.iter().map(|t| 5.0 + (t - 1e6) / 60000.0 * 0.001).collect();
    let d = Drift::new(&times, &vals).unwrap();
    assert!(close(d.per_min, 0.001, 1e-12));
    assert!(close(d.per_hour, 0.06, 1e-10));
    assert_eq!(Drift::new(&[], &[]), None);
    assert_eq!(median_step(&[0.0, 1000.0, 2000.0, 9000.0]), Some(1.0));
    assert_eq!(median_step(&[0.0]), None);
}

#[test]
fn allan_deviation_known_cases() {
    // alternating ±1: averages over even m are 0, m = 1 gives σ² = ½·E[(Δ)²] = ½·4 = 2
    let alt: Vec<f64> = (0..64).map(|i| if i % 2 != 0 { 1.0 } else { -1.0 }).collect();
    let a = allan_deviation(&alt, 1.0, 3);
    assert!(close(a[0].adev, 2f64.sqrt(), 1e-12));
    assert!(a[1].adev < 1e-12);
    assert_eq!(a.iter().map(|p| p.tau).collect::<Vec<_>>(), vec![1.0, 2.0, 4.0, 8.0, 16.0]);
    assert_eq!(a[0].terms, 63);
    // a constant has zero deviation; τ scales with tau0
    assert!(allan_deviation(&[3.0; 20], 0.5, 3).iter().all(|p| p.adev == 0.0 && p.tau % 0.5 == 0.0));
    // white noise falls about as 1/sqrt(τ)
    let mut x = 7.0;
    let white: Vec<f64> = (0..4096)
        .map(|_| {
            x = (x * 1_103_515_245.0 + 12345.0) % 2_147_483_648.0;
            x / 2_147_483_648.0 - 0.5
        })
        .collect();
    let w = allan_deviation(&white, 1.0, 3);
    let ratio = w[4].adev / w[0].adev; // τ 16 vs 1: expect 1/4
    assert!(ratio > 0.2 && ratio < 0.3, "{ratio}");
    assert_eq!(allan_deviation(&[1.0, 2.0], 1.0, 3), vec![]);
}

#[test]
fn battery_load_mode_trapezoids_cutoff_gaps() {
    let config =
        BatteryConfig { mode: BatteryMode::Load, load_ohm: 10.0, cutoff_v: 3.0, confirm: 2, ..Default::default() };
    let mut b = BatteryTest::new(config);
    b.begin(0.0).unwrap();
    // 4.0 V for one hour in 1 s steps across 10 Ω: 400 mA -> 400 mAh, 1.6 Wh
    for s in 0..=3600 {
        b.add(s as f64 * 1000.0, 4.0, "V");
    }
    assert!(close(b.m_ah(), 400.0, 1e-6));
    assert!(close(b.wh(), 1.6, 1e-9));
    // a 20 s gap is not integrated
    b.add(3620.0 * 1000.0, 4.0, "V");
    assert!(close(b.m_ah(), 400.0, 1e-6));
    b.add(3621.0 * 1000.0, 2.0, "Ω"); // another quantity: skipped
    assert_eq!(b.skipped(), 1);
    assert_eq!(b.add(3622.0 * 1000.0, 2.9, "V"), None);
    assert_eq!(b.add(3623.0 * 1000.0, 2.9, "V"), Some(BatteryEnd::Cutoff));
    assert!(!b.active());
    assert_eq!(b.done(), Some(BatteryEnd::Cutoff));
    assert_eq!(b.min_v(), Some(2.9));
    assert_eq!(b.add(3624.0 * 1000.0, 2.9, "V"), None);
    assert_eq!(b.elapsed_s(9e9), 3623.0);
    let csv = b.csv();
    let lines: Vec<&str> = csv.split('\n').collect();
    assert_eq!(lines[0], "time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh");
    assert_eq!(lines[2], "1970-01-01T00:00:01.000Z,1.0,4.0000,0.40000,1.60000,0.111,0.00044");
    assert_eq!(BatteryTest::hms(3723.9), "01:02:03");
}

#[test]
fn battery_current_mode_ramp_refuses_bad_load() {
    let mut b = BatteryTest::new(BatteryConfig { mode: BatteryMode::Current, nominal_v: 3.7, ..Default::default() });
    assert_eq!(b.elapsed_s(5.0), 0.0);
    b.begin(0.0).unwrap();
    b.add_sample(Some(&MeterSample::new(0.0, 0.0, "A")));
    b.add_sample(Some(&MeterSample::new(10.0 * 1000.0, -1.0, "A"))); // sign of the leads does not matter
                                                                     // trapezoid 0..1 A over 10 s = 5 As = 1.3889 mAh
    assert!(close(b.m_ah(), 5000.0 / 3600.0, 1e-9));
    assert!(close(b.wh(), 5.0 * 3.7 / 3600.0, 1e-12));
    assert_eq!(b.add(11000.0, 4.0, "V"), None);
    assert_eq!(b.skipped(), 1);
    assert_eq!(b.elapsed_s(12000.0), 12.0);
    assert!(!b.configure_with(|c| c.mode = BatteryMode::Load)); // not while running
    b.stop(BatteryEnd::Stopped);
    assert_eq!(b.done(), Some(BatteryEnd::Stopped));
    assert!(b.configure_with(|c| c.mode = BatteryMode::Load));
    assert_eq!(b.config().mode, BatteryMode::Load);
    let mut bad = BatteryTest::new(BatteryConfig { mode: BatteryMode::Load, load_ohm: 0.0, ..Default::default() });
    let err = bad.begin(0.0).unwrap_err();
    assert_eq!(err.to_string(), "load resistance must be > 0");
}

#[test]
fn servo_exact_pulses_whole_percent_duty() {
    for ms in [0.5, 1.0, 1.5, 2.0, 2.5] {
        let s = servo::settings(ms).unwrap();
        assert!((40..=60).contains(&s.freq_hz));
        assert!(s.error_us < 1.0, "{ms}: {}", s.error_us);
        assert!(close(10.0 * s.duty as f64 / s.freq_hz as f64, s.pulse_ms, 1e-12));
    }
    assert_eq!(servo::settings(1.5), Some(ServoSettings { freq_hz: 40, duty: 6, pulse_ms: 1.5, error_us: 0.0 }));
    let mut ms = 0.5;
    while ms <= 2.5 {
        assert!(servo::settings(ms).unwrap().error_us <= 25.0, "{ms}");
        ms += 0.01;
    }
    assert_eq!(servo::settings(9.0).unwrap().pulse_ms, 2.5); // clamped
    assert_eq!(servo::settings_in(1.5, 1000, 2000, 50), None);
    assert_eq!(servo::sweep_pulse(0.0), 1.0);
    assert_eq!(servo::sweep_pulse(2.0), 2.0);
    assert_eq!(servo::sweep_pulse(3.0), 1.5);
    assert_eq!(servo::sweep_pulse(5.0), 1.5);
}

#[test]
fn alarms_with_hysteresis() {
    assert_eq!(parse_si(Some("4.7k")), Some(4700.0));
    assert_eq!(parse_si(Some("10m")), Some(0.01));
    assert_eq!(parse_si(Some("2,5")), Some(2.5));
    assert_eq!(parse_si(Some("1µ")), Some(1e-6));
    assert_eq!(parse_si(Some(" -3 M ")), Some(-3e6));
    assert_eq!(parse_si(Some("abc")), None);
    assert_eq!(parse_si(None), None);
    assert_eq!(parse_si(Some("1K")), None); // case matters
    let mut a = Alarm::default();
    a.set_config(AlarmConfig { enabled: true, low: Some(4.9), high: Some(5.1), hysteresis_pct: 1.0, base: "V".into() });
    let s = |v: f64| MeterSample::new(0.0, v, "V");
    assert_eq!(a.update(Some(&s(5.0))), None);
    assert_eq!(a.update(Some(&s(5.2))), Some(AlarmState::High));
    assert_eq!(a.update(Some(&s(5.07))), None); // within the hysteresis band
    assert_eq!(a.update(Some(&s(5.0))), Some(AlarmState::Ok));
    assert_eq!(a.update(Some(&s(4.8))), Some(AlarmState::Low));
    assert_eq!(a.update(Some(&s(5.3))), Some(AlarmState::High)); // jumps straight across
    assert_eq!(a.update(Some(&MeterSample::new(0.0, 100.0, "Ω"))), Some(AlarmState::Ok)); // another quantity: no alarm
    a.configure(|c| c.enabled = false);
    assert_eq!(a.update(Some(&s(9.0))), None);
    assert_eq!(a.config().high, Some(5.1)); // the rest of the settings is kept
    assert_eq!(a.state(), AlarmState::Ok);
}
