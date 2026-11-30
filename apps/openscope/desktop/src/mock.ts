// A fake backend for working on the UI in a plain browser (npm run dev, no
// Tauri): a demo meter that drifts around 12 V. Not used in the app.
import type { ReadingView, StateView } from "./api";
import scope from "./mocks/scope";
import generator from "./mocks/generator";
import front_panel from "./mocks/front_panel";
import tests from "./mocks/tests";
import system from "./mocks/system";

const sections: Record<string, (req: Record<string, any>) => Promise<any>> = { scope, generator, front_panel, tests, system };

type Listener = (payload: any) => void;
const listeners: Record<string, Listener[]> = {};
const t0 = Date.now();
const history: { t: number[]; v: number[] } = { t: [], v: [] };
let mode = "DCV";
const settings: Record<string, any> = { lang: "uk", demo: true, alarm_sound: true, alarm_notify: true };

const state: StateView = {
  state: "on",
  demo: true,
  idn: { model: "F2C23T", hw: "HW4.0", version: "v2026.10.1-u10 (demo)" },
  caps: { measAll: true, bootloader: true, rawAndSys: true, u8: true, u9: true },
  screen: "DMM",
  system: { loadPct: 41, peakPct: 58, renderMs: 11.8, frameMs: 0, batteryMv: 3920, batteryPct: 76, charging: false },
  streaming: true,
  port: "demo",
  lastError: null,
  rate: 3.1,
};

function reading(): ReadingView {
  const s = (Date.now() - t0) / 1000;
  const v = 12 + 0.35 * Math.sin(s / 3) + 0.04 * Math.sin(s * 2.7);
  const text = v.toFixed(3);
  return {
    reading: { value: text, unit: "V", mode, flags: { hold: false, rel: false, lock: false, hazard: 0 },
      stats: { min: "12.048", avg: "12.230", max: "12.378", unit: "V", count: history.v.length }, dmm: true },
    display: { title: mode === "DCV" ? "DC V" : mode, text, unit: "V", aux: null, dbv: null, dbu: null, alert: null, alertLevel: null, tone: "" },
    t: Date.now(),
    v,
    base: "V",
  };
}

setInterval(() => {
  const r = reading();
  history.t.push(r.t);
  history.v.push(r.v!);
  (listeners.reading ?? []).forEach((f) => f(r));
}, 330);

export async function invoke(cmd: string, args: any = {}): Promise<any> {
  if (cmd in sections) return sections[cmd](args.req ?? {});
  switch (cmd) {
    case "get_state": return state;
    case "get_reading": return reading();
    case "get_settings": return settings;
    case "set_settings": Object.assign(settings, args.patch); return settings;
    case "device_state": return { gen: { wave: "SINE", freqHz: 1000, dutyPercent: 50, ampVolts: 3.3, output: true, sweep: 0, fm: 0 },
      log: { active: false, intervalS: 1, samples: 0, files: 0 }, scopeRunning: null };
    case "send": {
      const c: string = args.command;
      if (c.startsWith("MEAS:MODE ")) mode = c.slice(10);
      if (c.startsWith("SCREEN ")) { state.screen = c.slice(7); (listeners.state ?? []).forEach((f) => f({ ...state })); }
      return "OK";
    }
    case "dmm_history": {
      const from = args.windowS > 0 ? Date.now() - args.windowS * 1000 : 0;
      const i = history.t.findIndex((x) => x >= from);
      return { t: history.t.slice(i < 0 ? 0 : i), v: history.v.slice(i < 0 ? 0 : i), base: "V" };
    }
    case "dmm_stats": return null;
    case "dmm_tool": return { recorder: { active: false, count: 0, duration: "00:00:00" },
      alarm: { enabled: false, state: "ok", low: null, high: null },
      battery: { active: false, started: false, rows: 0, mAh: 0, wh: 0, volts: null, amps: null, elapsed: "00:00:00", cutoff: false } };
    default: throw `mock: ${cmd}`;
  }
}

/** Sends a fake event (section mocks use it for progress and live data). */
export function emit(event: string, payload: unknown) {
  (listeners[event] ?? []).forEach((f) => f(payload));
}

/** The fake meter's state, for section mocks. */
export const mockState = state;

export async function listen(event: string, f: Listener) {
  (listeners[event] ??= []).push(f);
  return () => {};
}
