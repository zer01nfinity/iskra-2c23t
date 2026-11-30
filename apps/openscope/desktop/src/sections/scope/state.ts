// The oscilloscope section's state on the UI side: the options of the open
// view, the last answer of the backend (capture, analysis, mask / refs
// overlay) and the actions. Shared by Scope.vue and its panels.
import { reactive } from "vue";
import { api, errorText } from "../../api";
import { flash } from "../../store";
import { t } from "../../i18n";

export type Mode = "signal" | "spectrum" | "bode" | "xy" | "power" | "decoder";
export type Bus = "uart" | "i2c" | "spi";

export interface Meas { vpp: number; rms: number; mean: number; min: number; max: number; freq: number | null; duty: number | null }
export interface Capture { n: number; sampleNs: number; vdiv: number[]; ch1: number[]; ch2: number[]; meas: (Meas | null)[] }
export interface SpectrumView { binHz: number; db: number[]; peakHz: number; peakDb: number }
export interface ViSummaryView { kind: string; ohms: number | null; r2: number; kneeFwd: number | null; kneeRev: number | null }
export interface XyView { x: number[]; y: number[]; xr: number; yr: number; summary: ViSummaryView | null }
export interface PowerView { p: number[]; pAvg: number; pPeak: number; vRms: number; iRms: number; apparent: number; pf: number | null; energy: number }
export interface Frame { s: number; e: number; label: string; err: boolean }
export interface DecoderView { frames: Frame[]; baud: number | null; text: string; count: number }
export interface MaskState { pass: boolean; first: number | null; passed: number; failed: number }
export interface BodeView { hz: number[]; db: number[]; deg: number[]; corner: number | null }

export const sc = reactive({
  mode: "signal" as Mode,
  show: [true, true],
  live: false,
  running: null as boolean | null,
  demoSignal: null as string | null,
  signals: [] as string[],
  // options
  shunt: 100,
  probe: 1,
  ampsPerVolt: 0.01,
  bus: "uart" as Bus,
  baud: 0,
  invert: false,
  parity: "none",
  spiMode: 0,
  maskTol: 100,
  // from the backend
  rev: -1,
  capture: null as Capture | null,
  spectrum: null as (SpectrumView | null)[] | null,
  xy: null as XyView | null,
  power: null as PowerView | null,
  decoder: null as DecoderView | null,
  mask: null as { lo: number[]; hi: number[] } | null,
  maskState: null as MaskState | null,
  refs: {} as Record<string, number[]>,
  refsAny: false,
  refsVisible: true,
  bode: null as BodeView | null,
  hasBode: false,
  /** bumps on every new answer, so the plot knows to redraw */
  seq: 0,
});

export function viewOpts() {
  return {
    mode: sc.mode, shunt: Number(sc.shunt) || 0, probe: sc.probe, ampsPerVolt: Number(sc.ampsPerVolt) || 0,
    bus: sc.bus, baud: Math.max(0, Math.round(Number(sc.baud) || 0)), invert: sc.invert, parity: sc.parity,
    spiMode: sc.spiMode, rev: sc.rev,
  };
}

function apply(v: any) {
  if (!v) return;
  if (v.overlay) {
    sc.mask = v.overlay.mask ?? null;
    sc.refs = v.overlay.refs ?? {};
  }
  sc.rev = v.rev;
  sc.maskState = v.maskState ?? null;
  sc.refsAny = v.refsAny;
  sc.refsVisible = v.refsVisible;
  sc.hasBode = v.bode;
  sc.capture = v.capture;
  sc.spectrum = v.spectrum ?? null;
  sc.xy = v.xy ?? null;
  sc.power = v.power ?? null;
  sc.decoder = v.decoder ?? null;
  sc.seq++;
}

async function call(req: Record<string, unknown>, quiet = false): Promise<any> {
  try {
    return await api.section("scope", req);
  } catch (e) {
    if (!quiet) flash(errorText(e), true);
    throw e;
  }
}

/** An op that answers with the view. */
async function viewOp(op: string, extra: Record<string, unknown> = {}) {
  try {
    apply(await call({ op, ...extra, view: viewOpts() }));
  } catch {
    /* shown */
  }
}

export const capture = (quiet = false) => call({ op: "capture", view: viewOpts() }, quiet).then(apply);
export const reanalyse = () => viewOp("view");
export const maskLearn = () => viewOp("maskLearn", { tol: Number(sc.maskTol) || 0 });
export const maskReset = () => viewOp("maskReset");
export const refSave = (slot: "A" | "B") => viewOp("refSave", { slot });
export const refClear = () => viewOp("refClear");
export const refVisible = (on: boolean) => viewOp("refVisible", { on });
export const refImport = (json: string) => viewOp("refImport", { json });

export async function status(op: Record<string, unknown> = { op: "status" }) {
  try {
    const s = await call(op, op.op === "status");
    sc.running = s.running;
    sc.demoSignal = s.demoSignal;
    sc.signals = s.signals ?? [];
  } catch {
    sc.running = null;
  }
}

export async function loadBode() {
  try {
    sc.bode = await call({ op: "bode" });
    sc.hasBode = !!sc.bode?.hz.length;
    sc.seq++;
  } catch {
    /* shown */
  }
}

export async function startVi() {
  try {
    await call({ op: "startVi" });
  } catch {
    /* shown */
  }
  sc.live = true;
}

/** Asks the backend for a text export and saves it through the dialog. */
export async function save(req: Record<string, unknown>, filter: string) {
  try {
    const r = await call(req);
    const name = await api.saveText(r.name, r.text, filter);
    if (name) flash(t("Збережено: ", "Saved: ") + name);
  } catch {
    /* shown */
  }
}

/** The demo meter feeds whatever the selected view needs. */
export function demoSignalFor(): string {
  if (sc.mode === "xy") return "VI";
  if (sc.mode === "power") return "POWER";
  if (sc.mode === "decoder") return sc.bus === "uart" ? "UART" : sc.bus === "i2c" ? "I2C" : "SPI";
  return "WAVE";
}
