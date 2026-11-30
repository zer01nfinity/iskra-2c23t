// Fake generator backend for UI work in a browser (see ../mock.ts): a
// generator that remembers its settings, the servo arithmetic of
// core::analysis::servo, a simple PWL/CSV reader and a slow ARB upload.
import { emit, mockState } from "../mock";
import type { GenState } from "../api";

const gen: GenState = { wave: "SINE", freqHz: 1000, dutyPercent: 50, ampVolts: 3.3, output: true, sweep: 0, fm: 0 };
const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

function servo(pulseMs: number) {
  const p = Math.max(0.5, Math.min(2.5, pulseMs));
  let best: { freqHz: number; duty: number; pulseMs: number; errorUs: number; score: number } | null = null;
  for (let duty = 1; duty <= 15; duty++) {
    const f = Math.round((10 * duty) / p);
    if (f < 40 || f > 60) continue;
    const got = (10 * duty) / f;
    const err = Math.abs(got - p) * 1000;
    const score = err + Math.abs(f - 50) * 0.05;
    if (!best || score < best.score) best = { freqHz: f, duty, pulseMs: got, errorUs: err, score };
  }
  return best && { freqHz: best.freqHz, duty: best.duty, pulseMs: best.pulseMs, errorUs: best.errorUs };
}

type Pt = { t: number; v: number };
function spice(s: string): number {
  const m = /^([-+]?[\d.]+(?:e[-+]?\d+)?)(meg|[fpnumkg])?/i.exec(s.trim());
  if (!m) return NaN;
  const k: Record<string, number> = { f: 1e-15, p: 1e-12, n: 1e-9, u: 1e-6, m: 1e-3, k: 1e3, meg: 1e6, g: 1e9 };
  return Number(m[1]) * (m[2] ? k[m[2].toLowerCase()] : 1);
}
function parse(name: string, text: string): { pts: Pt[]; uniform: boolean } {
  const rows = text
    .split(/\r?\n/)
    .map((l) => l.trim())
    .filter((l) => l && !l.startsWith("*") && !l.startsWith("#"))
    .map((l) => l.split(name.toLowerCase().endsWith(".csv") ? /[,;\t]/ : /[\s,]+/).map(spice))
    .filter((r) => r.every(isFinite));
  if (rows.length < 2) throw "PWL needs at least two points";
  if (rows[0].length === 1) return { pts: rows.map((r, i) => ({ t: i, v: r[0] })), uniform: true };
  return { pts: rows.map((r) => ({ t: r[0], v: r[1] })), uniform: false };
}
function bytes(name: string, text: string, n: number) {
  const { pts, uniform } = parse(name, text);
  const p = uniform ? [...pts, { t: pts.length, v: pts[0].v }] : pts;
  const t0 = p[0].t;
  const span = p[p.length - 1].t - t0;
  const vals: number[] = [];
  let j = 0;
  for (let k = 0; k < n; k++) {
    const t = t0 + (span * k) / n;
    while (j + 2 < p.length && p[j + 1].t <= t) j++;
    const a = p[j];
    const b = p[j + 1];
    vals.push(a.v + (b.v - a.v) * (b.t > a.t ? (t - a.t) / (b.t - a.t) : 0));
  }
  const lo = Math.min(...vals);
  const hi = Math.max(...vals);
  const out = vals.map((v) => (hi > lo ? Math.round(((v - lo) / (hi - lo)) * 255) : 128));
  return { bytes: out, points: pts.length, period: uniform ? null : span };
}

/** A demo file: a damped ringing burst, 200 µs long. */
function demoPwl(): string {
  const lines = ["* OpenScope demo: damped ringing"];
  for (let i = 0; i <= 400; i++) {
    const t = (i / 400) * 200e-6;
    const v = 1.65 + 1.5 * Math.exp(-t / 60e-6) * Math.sin(2 * Math.PI * 40e3 * t);
    lines.push(`${(t * 1e6).toFixed(2)}u ${v.toFixed(4)}`);
  }
  return lines.join("\n");
}

export default async function (req: Record<string, any>): Promise<any> {
  await sleep(40);
  switch (req.op) {
    case "apply":
      Object.assign(gen, { wave: req.wave, freqHz: Math.round(req.freq), ampVolts: Math.round(req.amp * 10) / 10, dutyPercent: Math.round(req.duty) });
      return { gen: { ...gen } };
    case "output":
      gen.output = req.on;
      return { gen: { ...gen } };
    case "servo": {
      const s = servo(req.pulse);
      if (req.apply && s) Object.assign(gen, { wave: "SQUARE", freqHz: s.freqHz, dutyPercent: s.duty });
      return s;
    }
    case "pick":
      return { name: "ringing.pwl", text: demoPwl() };
    case "arb":
      return bytes(req.name, req.text, req.n);
    case "upload": {
      if (!mockState.caps.u9) throw "firmware u9 or newer needed";
      const b = bytes(req.name, req.text, req.n);
      const chunks = Math.ceil(b.bytes.length / 40) + 2;
      for (let k = 1; k <= chunks; k++) {
        await sleep(25);
        emit("arb-progress", k / chunks);
      }
      gen.wave = "ARB";
      if (req.freqFromFile && b.period) gen.freqHz = Math.round(Math.min(2e6, Math.max(1, 1 / b.period)));
      return { gen: { ...gen }, saved: req.save ? "ARB_01.CSV" : "" };
    }
    default:
      throw `mock generator: ${req.op}`;
  }
}
