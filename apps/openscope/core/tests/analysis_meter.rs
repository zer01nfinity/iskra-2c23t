// Ported from the Swift AnalysisMeterTests (originally apps/desktop/test/
// domain.test.mjs): meter, trend, recorder, plus the JavaScript-compatible
// number formatting the exports rely on.
use openscope_core::analysis::js_format;
use openscope_core::analysis::meter::*;
use openscope_core::analysis::recorder::Recorder;
use openscope_core::analysis::trend_buffer::TrendBuffer;
use openscope_core::protocol::replies::MeterReading;
use std::time::{Duration, SystemTime};

fn reading(line: &str) -> MeterReading {
    MeterReading::parse_meas_all(line).unwrap_or_else(|| panic!("{line}"))
}

fn describe(line: &str) -> MeterDisplay {
    describe_reading(&reading(line))
}

fn sample(t: f64, v: f64, base: &str, raw: &str, unit: &str, mode: &str, rel: bool) -> MeterSample {
    MeterSample { raw: raw.into(), unit: unit.into(), mode: mode.into(), rel, ..MeterSample::new(t, v, base) }
}

#[test]
fn readings_overload_hazard_diode_live_other_screen() {
    assert_eq!(describe("OPEN;;RES;;;;;;0;DMM").aux.unwrap().key(), "overload");
    assert_eq!(describe("OPEN;;DIODE;;;;;;0;DMM").aux.unwrap().key(), "d_open");
    assert_eq!(describe("OL;;DCV;L;;;;;0;DMM").aux.unwrap().key(), "beyondRange");
    let hv = describe("230.0;V;ACV;D;;;;;0;DMM");
    assert_eq!(hv.alert.unwrap().key, MeterAlertKey::HvDanger);
    assert_eq!(hv.tone, MeterTone::Danger);
    let Some(MeterAux::Db { dbv, .. }) = hv.aux else { panic!("no dB line: {:?}", hv.aux) };
    assert!((dbv - 47.23).abs() <= 0.01);
    // firmware without the W/D flags: computed locally
    assert_eq!(describe("45.00;V;AUTO;;;;;;0;DMM").alert.unwrap().key, MeterAlertKey::HvDanger);
    assert_eq!(describe("45.00;V;DCV;;;;;;0;DMM").alert.unwrap().key, MeterAlertKey::HvWarn);
    assert_eq!(describe("45.00;V;DCV;;;;;;0;DMM").alert.unwrap().level, AlertLevel::Warn);
    assert_eq!(describe("45.00;V;DCV;R;;;;;0;DMM").alert, None); // relative: no local hazard
    assert_eq!(describe("0.612;V;DIODE;;;;;;0;DMM").aux.unwrap().key(), "d_si");
    assert_eq!(describe("L1UE;;LIVE;;;;;;0;DMM").aux.unwrap().key(), "live_no");
    let live = describe("LIVE;;LIVE;;;;;;0;DMM");
    assert_eq!(live.text, "LIVE");
    assert_eq!(live.alert, Some(MeterAlert { key: MeterAlertKey::LiveYes, level: AlertLevel::Danger }));
    let other = describe(";;DCV;;;;;;0;OTHER");
    assert_eq!(other.alert.unwrap().key, MeterAlertKey::NotDmm);
    assert_eq!(other.text, "----");
    assert_eq!(DiodeClass::from_volts(0.3), DiodeClass::Schottky);
    assert_eq!(DiodeClass::from_volts(2.0), DiodeClass::Led);
    assert_eq!(DiodeClass::from_volts(0.05), DiodeClass::Short);
    assert_eq!(DiodeClass::from_volts(5.0), DiodeClass::High);
}

#[test]
fn titles_units_and_hold() {
    let r = describe("4.700;KOHM;RES;H;;;;;0;DMM");
    assert_eq!(r.title, "Ω");
    assert_eq!(r.text, "4.700");
    assert_eq!(r.unit, "kΩ");
    assert_eq!(r.tone, MeterTone::Held);
    assert_eq!(describe("1.0;V;XYZ;;;;;;0;DMM").title, "XYZ");
    assert_eq!(describe("1.0;V;;;;;;;0;DMM").title, "—");
    assert_eq!(meter_mode_title("AC10A"), Some("AC 10A"));
    // a diode reading in Ω (continuity-like) under 50 Ω is a short
    let short = describe("12;OHM;DIODE;;;;;;0;DMM");
    assert_eq!(short.aux, Some(MeterAux::Diode(DiodeClass::Short)));
    assert_eq!(short.tone, MeterTone::Ok);
    assert_eq!(MeterDisplay::from_reading(&reading("OPEN;;RES;;;;;;0;DMM")).tone, MeterTone::Warn);
}

#[test]
fn held_readings_are_not_new_trend_samples() {
    assert_eq!(MeterSample::from_reading(&reading("1.000;V;DCV;H;;;;;0;DMM"), 1.0), None);
    assert_eq!(MeterSample::from_reading(&reading("OPEN;;RES;;;;;;0;DMM"), 1.0), None);
    assert_eq!(MeterSample::from_reading(&reading("1.000;V;DCV;;;;;;0;OTHER"), 1.0), None);
    let s = MeterSample::from_reading(&reading("2.500;MV;DCV;R;;;;;0;DMM"), 5.0).unwrap();
    assert_eq!(s.t, 5.0);
    assert!((s.v - 0.0025).abs() <= 1e-15);
    assert_eq!(s.base, "V");
    assert_eq!(s.raw, "2.500");
    assert_eq!(s.unit, "mV");
    assert_eq!(s.mode, "DCV");
    assert!(s.rel);
}

#[test]
fn trend_buffer_ring_windows_unit_changes_columns() {
    let mut tb = TrendBuffer::new(5);
    for i in 0..8 {
        tb.push(i as f64 * 1000.0, i as f64, "V");
    }
    assert_eq!(tb.len(), 5);
    assert_eq!(tb.first().unwrap().v, 3.0);
    assert_eq!(tb.last().unwrap().v, 7.0);
    assert_eq!(tb.lower_bound(5500.0), 3);
    assert_eq!(tb.nearest(5600.0).unwrap().v, 6.0);
    assert_eq!(tb.points().iter().map(|p| p.v).collect::<Vec<_>>(), vec![3.0, 4.0, 5.0, 6.0, 7.0]);
    tb.mark(7000.0, "x");
    assert_eq!(tb.marks().len(), 1);
    tb.push(9000.0, 1.0, "Ω");
    assert_eq!(tb.len(), 1);
    assert_eq!(tb.base(), "Ω");
    assert!(tb.marks().is_empty());
    assert_eq!(TrendBuffer::default().nearest(0.0), None);

    let mut big = TrendBuffer::new(100_000);
    for i in 0..100_000 {
        big.push(i as f64, (i as f64 / 100.0).sin(), "V");
    }
    let c = big.columns(0.0, 99999.0, 500);
    assert!(c.cols.len() <= 500);
    assert!(c.cols.len() > 490);
    assert!(c.min < -0.99);
    assert!(c.max > 0.99);
    for col in &c.cols {
        assert!(col.lo <= col.hi);
    }
}

#[test]
fn csv_bom_quoting_relative_flag_and_marks() {
    let mut rec = Recorder::default();
    rec.toggle(0.0);
    rec.add(Some(&sample(1000.0, 4700.0, "Ω", "4.700", "kΩ", "RES", false)));
    rec.add(Some(&sample(2000.0, 1.0, "V", "1,000", "V", "DCV", true)));
    let csv = rec.csv();
    assert!(csv.starts_with("\u{FEFF}time,"));
    assert!(csv.contains(",4.700,kΩ,4700.000,Ω,RES,0"), "{csv}");
    assert!(csv.contains(",\"1,000\",V,"), "{csv}");
    assert!(csv.contains("1970-01-01T00:00:01.000Z,1.000,"), "{csv}");
    assert_eq!(rec.duration_s(), 2);
    // markers go into the note column of the next sample
    assert!(rec.mark("power on"));
    assert!(rec.mark("load 2 A"));
    rec.add(Some(&sample(3000.0, 2.0, "V", "2.000", "V", "DCV", false)));
    rec.add(Some(&sample(4000.0, 2.0, "V", "2.000", "V", "DCV", false)));
    let text = Recorder::csv_of(rec.rows(), rec.start());
    let marked: Vec<&str> = text.split('\n').collect();
    assert!(marked[0].ends_with(",note"));
    assert!(marked[3].ends_with(",DCV,0,power on; load 2 A"), "{}", marked[3]);
    assert!(marked[4].ends_with(",DCV,0,"), "{}", marked[4]);
    assert_eq!(rec.marks(), 2);
    rec.toggle(5000.0);
    assert!(!rec.mark("ignored")); // not recording
    rec.add(Some(&MeterSample::new(6000.0, 2.0, "V")));
    assert_eq!(rec.count(), 4);
    // the limit drops the oldest rows
    let mut small = Recorder::new(2);
    small.toggle(0.0);
    for k in 1..=3 {
        small.add(Some(&MeterSample::new(k as f64, k as f64, "V")));
    }
    assert_eq!(small.rows().iter().map(|r| r.v).collect::<Vec<_>>(), vec![2.0, 3.0]);
    let date = SystemTime::UNIX_EPOCH + Duration::from_secs_f64(1_793_190_896.789);
    assert_eq!(Recorder::file_stamp(date), "2026-10-28-12-34-56");
}

#[test]
fn java_script_number_formats() {
    assert_eq!(js_format::exponential(0.0, 6), "0.000000e+0");
    assert_eq!(js_format::exponential(2e-8, 6), "2.000000e-8");
    assert_eq!(js_format::exponential(12345.0, 4), "1.2345e+4");
    assert_eq!(js_format::precision(4700.0, 7), "4700.000");
    assert_eq!(js_format::precision(0.0025, 7), "0.002500000");
    assert_eq!(js_format::precision(1.5e-7, 7), "1.500000e-7");
    assert_eq!(js_format::precision(12_345_678.0, 7), "1.234568e+7");
    assert_eq!(js_format::precision(0.0, 3), "0.00");
    assert_eq!(js_format::fixed(-0.0, 2), "0.00");
    // exact halves round away from zero like JS, not to even like printf
    assert_eq!(js_format::fixed(1.25, 1), "1.3");
    assert_eq!(js_format::fixed(0.125, 2), "0.13");
    assert_eq!(js_format::fixed(-1.25, 1), "-1.3");
    assert_eq!(js_format::fixed(0.5, 0), "1");
    assert_eq!(js_format::fixed(1.005, 2), "1.00"); // 1.005 is just below the half
    assert_eq!(js_format::precision(2.5, 1), "3");
    assert_eq!(js_format::exponential(125.0, 1), "1.3e+2");
    assert_eq!(js_format::number(11.0), "11");
    assert_eq!(js_format::number(5.002), "5.002");
    assert_eq!(js_format::round(2.5), 3.0);
    assert_eq!(js_format::round(-2.5), -2.0);
    assert_eq!(js_format::iso_timestamp_ms(0.0), "1970-01-01T00:00:00.000Z");
    assert_eq!(js_format::iso_timestamp_ms(1_793_190_896_789.0), "2026-10-28T12:34:56.789Z");
    assert_eq!(js_format::iso_timestamp_ms(951_782_400_000.0), "2000-02-29T00:00:00.000Z");
    assert_eq!(js_format::iso_timestamp_ms(-1.0), "1969-12-31T23:59:59.999Z");
}
