// The System section's backend state (servers, firmware), shared by its panels.
import { reactive } from "vue";
import { api, errorText, on } from "../../api";
import { flash, store } from "../../store";

export interface FwStage {
  kind: "checking" | "waitingBootloader" | "found" | "authorizing" | "writing" | "waitingMeter" | "finished";
  remainingS?: number;
  device?: string;
  size?: number;
  done?: number;
  total?: number;
}
export interface Firmware {
  picked: { path: string; file: string; version: string; hw: string; base: number; size: number } | null;
  job: {
    stage: FwStage | null;
    note: string | null;
    busy: boolean;
    dryRun: boolean;
    result: { ok: boolean; text: string } | null;
  } | null;
}
export interface SystemStatus {
  api: { url: string; port: number; token: string; clients: number } | null;
  scpi: { host: string; port: number; clients: number } | null;
  mqtt: { state: "off" | "connecting" | "on" | "waiting"; broker: string; sent: number; error: string };
  hasPassword: boolean;
  firmware: Firmware;
}

export const sys = reactive({
  status: null as SystemStatus | null,
  /** a start / stop in flight, by server */
  busy: { api: false, scpi: false, mqtt: false } as Record<string, boolean>,
});

/** Runs an op; the reply (the status) is kept. Errors become a message; returns null then. */
export async function system(req: Record<string, unknown>): Promise<any> {
  try {
    const r = await api.section("system", req);
    if (r && "mqtt" in r) sys.status = r;
    return r;
  } catch (e) {
    flash(errorText(e), true);
    return null;
  } finally {
    // starts and stops switch settings on and off
    if (/^(api|scpi|mqtt)(Start|Stop)$/.test(String(req.op))) store.settings = await api.settings();
  }
}

/** Start or stop one server, with the switch showing the wait. */
export async function toggleServer(name: "api" | "scpi" | "mqtt", on: boolean, extra: Record<string, unknown> = {}) {
  sys.busy[name] = true;
  await system({ op: `${name}${on ? "Start" : "Stop"}`, ...extra });
  sys.busy[name] = false;
}

/** Saves settings fields. */
export async function saveSettings(patch: Record<string, unknown>) {
  try {
    store.settings = await api.setSettings(patch);
  } catch (e) {
    flash(errorText(e), true);
  }
}

let listening = false;
export function listenSystem() {
  if (listening) return;
  listening = true;
  on<Firmware>("flash-stage", (f) => {
    if (sys.status) sys.status.firmware = f;
  });
  on("system-changed", () => system({ op: "status" }));
}
