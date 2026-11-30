// Fake scope backend for UI work in a browser (see ../mock.ts): the demo
// meter's signals (1 kHz sine on CH1 / square on CH2, a V-I diode, power, a
// UART / I²C / SPI frame), a low-pass Bode sweep, the mask and REF A / B.
import { mockState } from "../mock";

const N = 2048;
const SIGNALS = ["WAVE", "VI", "POWER", "UART", "I2C", "SPI"];
let signal = "WAVE";
let running = true;
let rev = 1;
let capture: { sampleNs: number; vdiv: number[]; ch1: number[]; ch2: number[] } | null = null;
let frames: { s: number; e: number; label: string; err: boolean }[] = [];
let mask: { lo: number[]; hi: number[] } | null = null;
let maskStats = { passed: 0, failed: 0, pass: true, first: null as number | null };
const refs: Record<string, number[]> = {};
let refsVisible = true;
let bode: { hz: number[]; db: number[]; deg: number[] } | null = null;

const noise = (a: number) => (Math.random() - 0.5) * a;
const hex = (v: number) => "0x" + v.toString(16).toUpperCase().padStart(2, "0");
const show = (v: number) => (v >= 32 && v < 127 ? ` '${String.fromCharCode(v)}'` : "");

/** Serial bits as samples: idle high, `bit` samples per bit. */
function serial(bytes: number[], bit: number, lead: number, frame: (b: number, s: number, e: number) => void) {
  const out = new Array(N).fill(3300);
  let i = lead;
  for (const b of bytes) {
    const bits = [0, ...Array.from({ length: 8 }, (_, k) => (b >> k) & 1), 1];
    const s = Math.round(i);
    bits.forEach((v, k) => {
      for (let j = Math.round(i + k * bit); j < Math.round(i + (k + 1) * bit) && j < N; j++) out[j] = v ? 3300 : 0;
    });
    frame(b, s, Math.round(i + 10 * bit));
    i += 10 * bit + bit * 0.6;
  }
  return out;
}

function synth() {
  const t0 = performance.now() / 1000;
  const ph = 0.02 * Math.sin(t0 * 3); // triggered: the phase barely moves
  const sampleNs = signal === "UART" || signal === "I2C" || signal === "SPI" ? 1000 : 5000;
  const ch1: number[] = [];
  const ch2: number[] = [];
  frames = [];
  for (let i = 0; i < N; i++) {
    const t = (i * sampleNs) / 1e9;
    const w = 2 * Math.PI * 1000 * t + ph;
    const sq = Math.sin(w + 0.3) >= 0 ? 1650 : -1650;
    switch (signal) {
      case "VI": {
        const v = 1655 * Math.sin(w);
        ch1.push(v + noise(6));
        ch2.push(Math.max(0, (v - 666) * 0.263) * 3.8 + noise(3));
        break;
      }
      case "POWER":
        ch1.push(1650 * Math.sin(w) + noise(8));
        ch2.push(900 * Math.sin(w - 0.5) + noise(8));
        break;
      default:
        ch1.push(1655 * Math.sin(w) + noise(14));
        ch2.push(sq);
    }
  }
  if (signal === "UART" || signal === "I2C" || signal === "SPI") {
    const text = signal === "UART" ? [..."OpenScope\r\n"].map((c) => c.charCodeAt(0)) : [0x48, 0xa5, 0x3c];
    const bit = signal === "UART" ? 8.68 : 14;
    if (signal === "I2C") frames.push({ s: 4, e: 12, label: "S", err: false });
    const data = serial(text, bit, signal === "UART" ? 12 : 16, (b, s, e) =>
      frames.push({ s, e, label: signal === "I2C" && frames.length === 1 ? `@${hex(b >> 1).slice(2)}W` : `${hex(b)}${show(b)}`, err: false }),
    );
    if (signal === "I2C") frames.push({ s: frames[frames.length - 1].e + 6, e: frames[frames.length - 1].e + 14, label: "P", err: false });
    for (let i = 0; i < N; i++) ch1[i] = data[i] + noise(20);
  }
  return { sampleNs, vdiv: [1000, 1000], ch1, ch2 };
}

function meas(v: number[], sampleNs: number) {
  let min = Infinity, max = -Infinity, sum = 0, sq = 0;
  for (const x of v) {
    min = Math.min(min, x);
    max = Math.max(max, x);
    sum += x;
    sq += x * x;
  }
  const mean = sum / v.length;
  const mid = (min + max) / 2;
  const rises: number[] = [];
  let high = 0;
  for (let i = 1; i < v.length; i++) {
    if (v[i - 1] < mid && v[i] >= mid) rises.push(i);
    if (v[i] >= mid) high++;
  }
  const freq = rises.length > 1 ? 1e9 / (((rises[rises.length - 1] - rises[0]) / (rises.length - 1)) * sampleNs) : null;
  return {
    vpp: (max - min) / 1000, rms: Math.sqrt(sq / v.length) / 1000, mean: mean / 1000, min: min / 1000, max: max / 1000,
    freq, duty: freq ? (100 * high) / v.length : null,
  };
}

function spectrum(v: number[], sampleNs: number) {
  const n = 1024;
  const binHz = 1e9 / (sampleNs * n);
  let mean = 0;
  for (let i = 0; i < n; i++) mean += v[i] / n;
  const x: number[] = [];
  let wsum = 0;
  for (let i = 0; i < n; i++) {
    const w = 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / (n - 1));
    wsum += w;
    x.push(((v[i] - mean) / 1000) * w);
  }
  const db: number[] = [];
  let peak = { hz: 0, db: -Infinity };
  for (let k = 0; k < n / 2; k++) {
    let re = 0, im = 0;
    for (let i = 0; i < n; i++) {
      const a = (2 * Math.PI * k * i) / n;
      re += x[i] * Math.cos(a);
      im -= x[i] * Math.sin(a);
    }
    const d = 20 * Math.log10(Math.max(1e-9, (2 * Math.hypot(re, im)) / wsum));
    db.push(d);
    if (k > 0 && d > peak.db) peak = { hz: k * binHz, db: d };
  }
  return { binHz, db, peakHz: peak.hz, peakDb: peak.db };
}

function nice(vals: number[]) {
  const m = Math.max(...vals.map(Math.abs)) * 1.1;
  if (!(m > 0)) return 0;
  const e = Math.pow(10, Math.floor(Math.log10(m)));
  for (const k of [1, 2, 5, 10]) if (k * e >= m) return k * e;
  return 10 * e;
}

function view(o: any) {
  const out: any = { rev, bode: !!bode, refsAny: Object.keys(refs).length > 0, refsVisible };
  if (o?.rev !== rev) out.overlay = { mask, refs: { ...refs } };
  if (mask) out.maskState = { ...maskStats };
  const c = capture;
  if (!c) return { ...out, capture: null };
  out.capture = { n: N, sampleNs: c.sampleNs, vdiv: c.vdiv, ch1: c.ch1, ch2: c.ch2, meas: [meas(c.ch1, c.sampleNs), meas(c.ch2, c.sampleNs)] };
  const mode = o?.mode ?? "signal";
  if (mode === "spectrum") out.spectrum = [spectrum(c.ch1, c.sampleNs), spectrum(c.ch2, c.sampleNs)];
  if (mode === "xy") {
    const shunt = o.shunt || 100;
    const x = c.ch1.map((v) => v / 1000);
    const y = c.ch2.map((v) => v / 1000 / shunt);
    out.xy = { x, y, xr: nice(x), yr: nice(y), summary: { kind: "diode", ohms: 380.6, r2: 0.703, kneeFwd: 0.666, kneeRev: null } };
  }
  if (mode === "power") {
    const p = c.ch1.map((v, i) => (v / 1000) * o.probe * (c.ch2[i] / 1000) * o.ampsPerVolt);
    const pAvg = p.reduce((a, b) => a + b, 0) / p.length;
    const vRms = meas(c.ch1, c.sampleNs).rms * o.probe;
    const iRms = meas(c.ch2, c.sampleNs).rms * o.ampsPerVolt;
    out.power = { p, pAvg, pPeak: Math.max(...p.map(Math.abs)), vRms, iRms, apparent: vRms * iRms, pf: pAvg / (vRms * iRms),
      energy: pAvg * (N * c.sampleNs) / 1e9 };
  }
  if (mode === "decoder") {
    const ok = (o.bus === "uart" && signal === "UART") || (o.bus === "i2c" && signal === "I2C") || (o.bus === "spi" && signal === "SPI");
    const list = ok ? frames : [];
    out.decoder = {
      frames: list,
      baud: o.bus === "uart" && ok ? 115200 : null,
      count: list.length,
      text: list.filter((f) => f.label.startsWith("0x")).map((f) => {
        const v = parseInt(f.label.slice(2, 4), 16);
        return v === 10 ? "\\n" : v === 13 ? "\\r" : v >= 32 && v < 127 ? String.fromCharCode(v) : `\\x${v.toString(16).padStart(2, "0")}`;
      }).join(""),
    };
  }
  return out;
}

function lowPass() {
  const hz: number[] = [], db: number[] = [], deg: number[] = [];
  for (let i = 0; i <= 60; i++) {
    const f = 10 * Math.pow(10, (i / 60) * 4);
    const r = f / 1600;
    hz.push(f);
    db.push(-10 * Math.log10(1 + r * r) + noise(0.2));
    deg.push((-Math.atan(r) * 180) / Math.PI);
  }
  return { hz, db, deg };
}

const pause = (ms: number) => new Promise((r) => setTimeout(r, ms));

export default async function (req: Record<string, any>): Promise<any> {
  switch (req.op) {
    case "capture": {
      await pause(25);
      if (mockState.screen !== "SCOPE") mockState.screen = "SCOPE";
      if (running || !capture) capture = synth();
      if (req.view?.mode === "signal" && mask) {
        let first: number | null = null;
        capture.ch1.forEach((v, i) => {
          if (first == null && (v < mask!.lo[i] || v > mask!.hi[i])) first = i;
        });
        maskStats = { ...maskStats, pass: first == null, first, passed: maskStats.passed + (first == null ? 1 : 0), failed: maskStats.failed + (first == null ? 0 : 1) };
      }
      return view(req.view);
    }
    case "view": return view(req.view);
    case "bode": {
      await pause(80);
      bode = lowPass();
      const corner = bode.hz.find((_, i) => bode!.db[i] <= bode!.db[0] - 3) ?? null;
      return { ...bode, corner };
    }
    case "run": running = req.on; return { running, demoSignal: signal, signals: SIGNALS };
    case "demoSignal": signal = req.signal; return { running, demoSignal: signal, signals: SIGNALS };
    case "status": return { running: mockState.screen === "SCOPE" ? running : null, demoSignal: signal, signals: SIGNALS };
    case "startVi": return null;
    case "maskLearn":
      if (capture) mask = { lo: capture.ch1.map((v) => v - req.tol), hi: capture.ch1.map((v) => v + req.tol) };
      maskStats = { passed: 0, failed: 0, pass: true, first: null };
      rev++;
      return view(req.view);
    case "maskReset": mask = null; maskStats = { passed: 0, failed: 0, pass: true, first: null }; rev++; return view(req.view);
    case "refSave": if (capture) refs[req.slot] = capture.ch1.slice(); rev++; return view(req.view);
    case "refClear": for (const k in refs) delete refs[k]; rev++; return view(req.view);
    case "refVisible": refsVisible = req.on; return view(req.view);
    case "refExport": return { text: JSON.stringify({ format: "openscope-ref", refs, version: 1 }), name: "openscope-refs.json" };
    case "refImport": {
      const f = JSON.parse(req.json);
      if (f.format !== "openscope-ref") throw "not an OpenScope reference file";
      for (const k of Object.keys(f.refs)) refs[k] = f.refs[k].ch1 ?? f.refs[k];
      rev++;
      return view(req.view);
    }
    case "exportCsv":
      if (!capture) throw "no capture";
      return { text: "index,time_us,ch1_mV,ch2_mV\n" + capture.ch1.map((v, i) => `${i},${(i * capture!.sampleNs) / 1000},${v.toFixed(1)},${capture!.ch2[i].toFixed(1)}`).join("\n"), name: "capture.csv" };
    case "exportPwl":
      if (!capture) throw "no capture";
      return { text: (req.ch === 1 ? capture.ch1 : capture.ch2).map((v, i) => `${(i * capture!.sampleNs) / 1e9} ${(v / 1000).toFixed(4)}`).join("\n"), name: `capture-ch${req.ch}.pwl` };
    case "exportBode":
      return { text: "freq_hz,gain_db,phase_deg\n" + (bode?.hz ?? []).map((f, i) => `${f},${bode!.db[i]},${bode!.deg[i]}`).join("\n"), name: "bode.csv" };
    default:
      throw `mock scope: ${req.op}`;
  }
}
