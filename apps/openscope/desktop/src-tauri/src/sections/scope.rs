// The oscilloscope section's backend: captures (WAVE?) and everything computed
// from them (measurements, spectrum, XY / V-I, power, bus decoding), the Bode
// results, the pass / fail mask, REF A / B and the exports. The last capture,
// the mask and the references live here, so every view of the UI asks with
// `{op, ...}` and gets back one compact JSON view of the scope.
use crate::commands::Res;
use crate::App;
use openscope_core::analysis::bus_decoder::{self, DecodedFrame, Parity, SpiOptions, UartOptions};
use openscope_core::analysis::mask::MaskTester;
use openscope_core::analysis::power::PowerAnalysis;
use openscope_core::analysis::pwl;
use openscope_core::analysis::references::{RefSlot, RefStore};
use openscope_core::analysis::spectrum::Spectrum;
use openscope_core::analysis::vi_curve::{nice_range, ViKind, ViSummary, XyPairs};
use openscope_core::analysis::wave_measurements::WaveMeasurements;
use openscope_core::protocol::commands as cmd;
use openscope_core::protocol::replies::{BodePoint, WaveCapture};
use serde::Deserialize;
use serde_json::{json, Value};
use std::sync::{Arc, LazyLock, Mutex};
use tauri::State;

/// What the section keeps between requests.
#[derive(Default)]
struct Store {
    capture: Option<WaveCapture>,
    csv: Option<Vec<u8>>,
    bode: Vec<BodePoint>,
    mask: MaskTester,
    refs: RefStore,
    /// Bumped when the mask bands or the references change, so the UI only
    /// gets those arrays again when it has an older copy.
    rev: u64,
}

static STORE: LazyLock<Mutex<Store>> =
    LazyLock::new(|| Mutex::new(Store { refs: RefStore::new(), ..Default::default() }));

/// The view's options: which mode, the V-I / power inputs, the decoder.
#[derive(Deserialize, Clone)]
#[serde(default, rename_all = "camelCase")]
pub struct ViewOpts {
    /// signal | spectrum | bode | xy | power | decoder
    mode: String,
    shunt: f64,
    probe: f64,
    amps_per_volt: f64,
    /// uart | i2c | spi
    bus: String,
    /// 0 = auto
    baud: i64,
    invert: bool,
    /// none | even | odd
    parity: String,
    spi_mode: i64,
    /// The overlay revision the UI has.
    rev: u64,
}

impl Default for ViewOpts {
    fn default() -> Self {
        ViewOpts {
            mode: "signal".into(),
            shunt: 100.0,
            probe: 1.0,
            amps_per_volt: 0.01,
            bus: "uart".into(),
            baud: 0,
            invert: false,
            parity: "none".into(),
            spi_mode: 0,
            rev: u64::MAX,
        }
    }
}

#[derive(Deserialize)]
#[serde(tag = "op", rename_all = "camelCase")]
pub enum ScopeOp {
    /// One WAVE? (switching the meter to its scope screen first).
    Capture {
        view: ViewOpts,
    },
    /// The last capture again with other options (no meter traffic).
    View {
        view: ViewOpts,
    },
    /// BODE? from the meter.
    Bode,
    /// RUN state (null when the meter is not on its scope screen) and the demo signal.
    Status,
    Run {
        on: bool,
    },
    DemoSignal {
        signal: String,
    },
    /// The V-I tracer's source: a 50 Hz sine from the generator.
    StartVi,
    MaskLearn {
        tol: f64,
        view: ViewOpts,
    },
    MaskReset {
        view: ViewOpts,
    },
    RefSave {
        slot: String,
        view: ViewOpts,
    },
    RefClear {
        view: ViewOpts,
    },
    RefVisible {
        on: bool,
        view: ViewOpts,
    },
    RefExport,
    RefImport {
        json: String,
        view: ViewOpts,
    },
    ExportCsv,
    ExportPwl {
        ch: usize,
    },
    ExportBode,
}

fn err(e: impl std::fmt::Display) -> String {
    e.to_string()
}

/// Millivolts to 0.01 mV: plenty for drawing and half the JSON.
fn compact(v: &[f64]) -> Vec<f64> {
    v.iter().map(|x| (x * 100.0).round() / 100.0).collect()
}

fn round(v: f64, digits: i32) -> f64 {
    let k = 10f64.powi(digits);
    (v * k).round() / k
}

fn measurements(samples: &[f64], sample_ns: f64) -> Value {
    match WaveMeasurements::new(samples, sample_ns) {
        Some(m) => json!({
            "vpp": m.vpp / 1000.0, "rms": m.rms / 1000.0, "mean": m.mean / 1000.0,
            "min": m.min / 1000.0, "max": m.max / 1000.0, "freq": m.freq_hz, "duty": m.duty,
        }),
        None => Value::Null,
    }
}

fn spectrum(samples: &[f64], sample_ns: f64) -> Value {
    match Spectrum::new(samples, sample_ns) {
        Some(s) if s.db.len() > 1 => json!({
            "binHz": s.bin_hz,
            "db": s.db.iter().map(|d| round(*d, 2)).collect::<Vec<_>>(),
            "peakHz": s.peak.hz,
            "peakDb": s.peak.db,
        }),
        _ => Value::Null,
    }
}

fn parity(s: &str) -> Parity {
    match s {
        "even" => Parity::Even,
        "odd" => Parity::Odd,
        _ => Parity::None,
    }
}

fn frames(frames: &[DecodedFrame]) -> Vec<Value> {
    frames.iter().map(|f| json!({ "s": f.start, "e": f.end, "label": f.label(), "err": f.error.is_some() })).collect()
}

fn decode(c: &WaveCapture, o: &ViewOpts) -> Value {
    let (list, baud) = match o.bus.as_str() {
        "i2c" => (bus_decoder::decode_i2c(&c.ch1, &c.ch2, None), None),
        "spi" => (bus_decoder::decode_spi(&c.ch1, &c.ch2, &SpiOptions::mode(o.spi_mode, false)).frames, None),
        _ => {
            let opts = UartOptions { baud: o.baud.max(0), invert: o.invert, parity: parity(&o.parity), levels: None };
            let d = bus_decoder::decode_uart(&c.ch1, c.sample_ns, &opts);
            (d.frames, d.baud)
        }
    };
    json!({
        "frames": frames(&list),
        "baud": baud,
        "text": bus_decoder::frames_text(&list),
        "count": list.len(),
    })
}

/// Everything the UI draws for the current capture and options.
fn view(st: &Store, o: &ViewOpts) -> Value {
    let mut out =
        json!({ "rev": st.rev, "bode": !st.bode.is_empty(), "refsAny": st.refs.any(), "refsVisible": st.refs.visible });
    if o.rev != st.rev {
        let mask = st.mask.mask().map(|m| json!({ "lo": compact(&m.lo), "hi": compact(&m.hi) }));
        let refs: serde_json::Map<String, Value> =
            st.refs.slots.iter().map(|(k, w)| (k.as_str().to_string(), json!(compact(&w.ch1)))).collect();
        out["overlay"] = json!({ "mask": mask, "refs": refs });
    }
    if st.mask.mask().is_some() {
        let last = st.mask.last();
        out["maskState"] = json!({
            "pass": last.is_none_or(|r| r.pass()),
            "first": last.and_then(|r| r.first),
            "passed": st.mask.passed(),
            "failed": st.mask.failed(),
        });
    }
    let Some(c) = &st.capture else {
        out["capture"] = Value::Null;
        return out;
    };
    out["capture"] = json!({
        "n": c.ch1.len(),
        "sampleNs": c.sample_ns,
        "vdiv": c.vdiv_mv,
        "ch1": compact(&c.ch1),
        "ch2": compact(&c.ch2),
        "meas": [measurements(&c.ch1, c.sample_ns), measurements(&c.ch2, c.sample_ns)],
    });
    match o.mode.as_str() {
        "spectrum" => {
            out["spectrum"] = json!([spectrum(&c.ch1, c.sample_ns), spectrum(&c.ch2, c.sample_ns)]);
        }
        "xy" => {
            let xy = XyPairs::from_channels(&c.ch1, &c.ch2, Some(o.shunt));
            let sum = ViSummary::new(&xy.x, &xy.y);
            out["xy"] = json!({
                "x": xy.x.iter().map(|v| round(*v, 6)).collect::<Vec<_>>(),
                "y": xy.y.iter().map(|v| round(*v, 9)).collect::<Vec<_>>(),
                "xr": nice_range(&xy.x),
                "yr": nice_range(&xy.y),
                "summary": sum.as_ref().map(|s| json!({
                    "kind": ViKind::of(Some(s)).as_str(),
                    "ohms": if s.ohms.is_finite() { Some(s.ohms) } else { None },
                    "r2": s.r2,
                    "kneeFwd": s.knee_fwd,
                    "kneeRev": s.knee_rev,
                })),
            });
        }
        "power" => {
            out["power"] = match PowerAnalysis::new(&c.ch1, &c.ch2, c.sample_ns, o.probe, o.amps_per_volt) {
                Some(p) => json!({
                    "p": p.p.iter().map(|v| round(*v, 9)).collect::<Vec<_>>(),
                    "pAvg": p.p_avg, "pPeak": p.p_peak, "vRms": p.v_rms, "iRms": p.i_rms,
                    "apparent": p.apparent, "pf": p.pf, "energy": p.energy_j,
                }),
                None => Value::Null,
            };
        }
        "decoder" => out["decoder"] = decode(c, o),
        _ => {}
    }
    out
}

fn slot(s: &str) -> Res<RefSlot> {
    match s {
        "A" => Ok(RefSlot::A),
        "B" => Ok(RefSlot::B),
        _ => Err(format!("no REF {s}")),
    }
}

/// Changes the store and answers with the view.
fn edit(o: &ViewOpts, f: impl FnOnce(&mut Store) -> Res<()>) -> Res<Value> {
    let mut st = STORE.lock().unwrap();
    f(&mut st)?;
    Ok(view(&st, o))
}

fn bode_json(points: &[BodePoint]) -> Value {
    let corner = points.first().and_then(|f| points.iter().find(|p| p.db <= f.db - 3.0)).map(|p| p.hz);
    json!({
        "hz": points.iter().map(|p| p.hz).collect::<Vec<_>>(),
        "db": points.iter().map(|p| p.db).collect::<Vec<_>>(),
        "deg": points.iter().map(|p| p.deg).collect::<Vec<_>>(),
        "corner": corner,
    })
}

#[tauri::command]
pub async fn scope(app: State<'_, Arc<App>>, req: Value) -> Res<Value> {
    let req: ScopeOp = serde_json::from_value(req).map_err(err)?;
    let s = &app.session;
    match req {
        ScopeOp::Capture { view: o } => {
            if s.state().screen != "SCOPE" {
                s.send(&cmd::set_screen("SCOPE")).await.map_err(err)?;
            }
            let (w, csv) = s.wave().await.map_err(err)?;
            edit(&o, |st| {
                if o.mode == "signal" && st.mask.mask().is_some() {
                    st.mask.check(&w.ch1);
                }
                st.capture = Some(w);
                st.csv = Some(csv);
                Ok(())
            })
        }
        ScopeOp::View { view: o } => edit(&o, |_| Ok(())),
        ScopeOp::Bode => {
            let (points, _) = s.bode().await.map_err(err)?;
            let out = bode_json(&points);
            STORE.lock().unwrap().bode = points;
            Ok(out)
        }
        ScopeOp::Status | ScopeOp::Run { .. } | ScopeOp::DemoSignal { .. } => {
            match req {
                ScopeOp::Run { on } => {
                    s.send(&cmd::scope_run(on)).await.map_err(err)?;
                }
                ScopeOp::DemoSignal { signal } => {
                    s.send(&format!("DEMO:SIGNAL {signal}")).await.map_err(err)?;
                }
                _ => {}
            }
            let st = s.state();
            let running = if st.connected() && st.screen == "SCOPE" {
                Some(s.send(cmd::SCOPE_RUN_QUERY).await.is_ok_and(|r| r == "1"))
            } else {
                None
            };
            let demo = st.demo.then(|| s.demo_device().lock().map(|d| d.signal.clone()).unwrap_or_default());
            Ok(json!({ "running": running, "demoSignal": demo, "signals": openscope_core::transport::demo::SIGNALS }))
        }
        ScopeOp::StartVi => {
            let mut last = None;
            for c in [cmd::gen_wave("SINE"), cmd::gen_freq(50.0), cmd::gen_amp(3.3), cmd::gen_out(true)] {
                if let Err(e) = s.send(&c).await {
                    last = Some(e.to_string());
                }
            }
            last.map_or(Ok(Value::Null), Err)
        }
        ScopeOp::MaskLearn { tol, view: o } => edit(&o, |st| {
            let c = st.capture.as_ref().ok_or("no capture")?;
            let ch1 = c.ch1.clone();
            st.mask.learn(&ch1, tol, 2);
            st.rev += 1;
            Ok(())
        }),
        ScopeOp::MaskReset { view: o } => edit(&o, |st| {
            st.mask.reset();
            st.rev += 1;
            Ok(())
        }),
        ScopeOp::RefSave { slot: name, view: o } => edit(&o, |st| {
            let slot = slot(&name)?;
            let c = st.capture.clone().ok_or("no capture")?;
            st.refs.save(slot, &c, "", std::time::SystemTime::now());
            st.rev += 1;
            Ok(())
        }),
        ScopeOp::RefClear { view: o } => edit(&o, |st| {
            st.refs.clear(None);
            st.rev += 1;
            Ok(())
        }),
        ScopeOp::RefVisible { on, view: o } => edit(&o, |st| {
            st.refs.visible = on;
            Ok(())
        }),
        ScopeOp::RefExport => {
            Ok(json!({ "text": STORE.lock().unwrap().refs.json_string(), "name": "openscope-refs.json" }))
        }
        ScopeOp::RefImport { json, view: o } => edit(&o, |st| {
            let r = st.refs.load_json(json.as_bytes()).map(|_| ()).map_err(err);
            st.rev += 1;
            r
        }),
        ScopeOp::ExportCsv => {
            let st = STORE.lock().unwrap();
            let csv = st.csv.as_ref().ok_or("no capture")?;
            Ok(json!({ "text": String::from_utf8_lossy(csv), "name": "capture.csv" }))
        }
        ScopeOp::ExportPwl { ch } => {
            let st = STORE.lock().unwrap();
            let c = st.capture.as_ref().ok_or("no capture")?;
            let text = pwl::to_pwl(if ch == 1 { &c.ch1 } else { &c.ch2 }, c.sample_ns, 1);
            Ok(json!({ "text": text, "name": format!("capture-ch{ch}.pwl") }))
        }
        ScopeOp::ExportBode => {
            let st = STORE.lock().unwrap();
            let mut text = String::from("freq_hz,gain_db,phase_deg\n");
            for p in &st.bode {
                text += &format!("{},{},{}\n", p.hz, p.db, p.deg);
            }
            Ok(json!({ "text": text, "name": "bode.csv" }))
        }
    }
}
