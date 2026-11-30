// The backend: Tauri commands and events, typed.
import { invoke as tauriInvoke } from "@tauri-apps/api/core";
import { listen as tauriListen, type UnlistenFn } from "@tauri-apps/api/event";
import * as mock from "./mock";

/** Outside Tauri (UI work in a browser) a fake demo meter answers. */
const inTauri = "__TAURI_INTERNALS__" in window;
const invoke = <T>(cmd: string, args?: Record<string, unknown>): Promise<T> =>
  inTauri ? tauriInvoke<T>(cmd, args) : (mock.invoke(cmd, args) as Promise<T>);
const listen = <T>(event: string, f: (e: { payload: T }) => void): Promise<UnlistenFn> =>
  inTauri ? tauriListen<T>(event, f) : mock.listen(event, (p) => f({ payload: p }));

export interface Caps { measAll: boolean; bootloader: boolean; rawAndSys: boolean; u8: boolean; u9: boolean }
export interface SystemInfo { loadPct: number; peakPct: number; renderMs: number; frameMs: number; batteryMv: number; batteryPct: number; charging: boolean }
export interface StateView {
  state: "off" | "connecting" | "on";
  demo: boolean;
  idn: { model: string; hw: string; version: string } | null;
  caps: Caps;
  screen: string;
  system: SystemInfo | null;
  streaming: boolean;
  port: string;
  lastError: string | null;
  rate: number;
}
export interface MeterStats { min: string; avg: string; max: string; unit: string; count: number }
export interface MeterReading {
  value: string;
  unit: string;
  mode: string;
  flags: { hold: boolean; rel: boolean; lock: boolean; hazard: number };
  stats: MeterStats | null;
  dmm: boolean;
}
export interface DisplayView {
  title: string;
  text: string;
  unit: string;
  aux: string | null;
  dbv: number | null;
  dbu: number | null;
  alert: string | null;
  alertLevel: "warn" | "danger" | null;
  tone: "" | "ok" | "warn" | "danger" | "held";
}
export interface ReadingView { reading: MeterReading; display: DisplayView; t: number; v: number | null; base: string }
export interface GenState { wave: string; freqHz: number; dutyPercent: number; ampVolts: number; output: boolean; sweep: number; fm: number }
export interface LogState { active: boolean; intervalS: number; samples: number; files: number }
export interface DeviceState { gen: GenState | null; log: LogState | null; scopeRunning: boolean | null }

export const api = {
  state: () => invoke<StateView>("get_state"),
  reading: () => invoke<ReadingView | null>("get_reading"),
  send: (command: string) => invoke<string>("send", { command }),
  setDemo: (on: boolean) => invoke<void>("set_demo", { on }),
  reconnect: (connect: boolean) => invoke<void>("reconnect", { connect }),
  settings: () => invoke<Record<string, any>>("get_settings"),
  setSettings: (patch: Record<string, unknown>) => invoke<Record<string, any>>("set_settings", { patch }),
  showMain: () => invoke<void>("show_main"),
  quit: () => invoke<void>("quit"),
  deviceState: () => invoke<DeviceState>("device_state"),
  saveText: (name: string, content: string, filter?: string) =>
    invoke<string | null>("save_file", { name, content, base64: false, filter }),
  saveBase64: (name: string, content: string, filter?: string) =>
    invoke<string | null>("save_file", { name, content, base64: true, filter }),
  history: (windowS: number) => invoke<{ t: number[]; v: number[]; base: string }>("dmm_history", { windowS }),
  stats: (kind: "histogram" | "allan") => invoke<any>("dmm_stats", { kind }),
  dmmTool: (req: Record<string, unknown>) => invoke<any>("dmm_tool", { req }),
  section: (name: "scope" | "generator" | "front_panel" | "tests" | "system", req: Record<string, unknown>) =>
    invoke<any>(name, { req }),
};

export function on<T>(event: string, f: (payload: T) => void): Promise<UnlistenFn> {
  return listen<T>(event, (e) => f(e.payload));
}

/** Errors from commands are their display text. */
export function errorText(e: unknown): string {
  return typeof e === "string" ? e : e instanceof Error ? e.message : String(e);
}
