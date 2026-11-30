// Fake system backend for UI work in a browser (see ../mock.ts): servers that
// "start" on any port, an MQTT publisher that counts, a logger, and a flash
// that walks through the stages with "flash-stage" events.
import { emit, mockState } from "../mock";

const api = { running: false, token: "" };
const scpi = { running: false };
const mqtt = { state: "off", broker: "", sent: 0, error: "" };
let password = "";
const log = { active: false, intervalS: 1, samples: 0, files: 2 };
let logTimer = 0;
let mqttTimer = 0;

interface Job { stage: any; note: string | null; busy: boolean; dryRun: boolean; result: { ok: boolean; text: string } | null }
const fw: { picked: any; job: Job | null } = { picked: null, job: null };
let cancelled = false;
let flashTimer = 0;

function status() {
  return {
    api: api.running ? { url: "http://127.0.0.1:8765", port: 8765, token: api.token, clients: 0 } : null,
    scpi: scpi.running ? { host: "127.0.0.1", port: 5025, clients: 0 } : null,
    mqtt: { ...mqtt },
    hasPassword: password !== "",
    firmware: JSON.parse(JSON.stringify(fw)),
  };
}

function stageStep(stage: any, delay: number) {
  return new Promise<void>((done) => {
    flashTimer = window.setTimeout(() => {
      if (fw.job) {
        fw.job.note = null;
        fw.job.stage = stage;
        emit("flash-stage", status().firmware);
      }
      done();
    }, delay);
  });
}

async function runFlash() {
  const job = fw.job!;
  if (mockState.state === "on" && mockState.caps.bootloader) {
    job.note = "restarting";
    emit("flash-stage", status().firmware);
  }
  await stageStep({ kind: "checking" }, 500);
  for (let s = 10; s > 7; s--) {
    if (cancelled) return finish(false, "cancelled");
    await stageStep({ kind: "waitingBootloader", remainingS: s }, 700);
  }
  if (cancelled) return finish(false, "cancelled");
  await stageStep({ kind: "found", device: "/dev/rdisk4", size: 4194304 }, 600);
  await stageStep({ kind: "authorizing" }, 900);
  const total = 412;
  for (let d = 0; d <= total; d += 23) await stageStep({ kind: "writing", done: Math.min(d, total), total }, 120);
  await stageStep({ kind: "waitingMeter" }, 900);
  await stageStep({ kind: "finished" }, 500);
  finish(true, `Dry run: ${fw.picked.file} (${fw.picked.version}, ${fw.picked.hw}) would take ${total} sectors in 3 runs. Nothing was written.`);
}

function finish(ok: boolean, text: string) {
  if (!fw.job) return;
  fw.job.busy = false;
  fw.job.result = { ok, text };
  emit("flash-stage", status().firmware);
}

export default async function (req: Record<string, any>): Promise<any> {
  switch (req.op) {
    case "status": break;
    case "connect": mockState.state = "on"; emit("state", { ...mockState }); break;
    case "disconnect": mockState.state = "off"; emit("state", { ...mockState }); break;
    case "log": {
      if (req.action === "start") {
        Object.assign(log, { active: true, intervalS: req.interval, samples: 0 });
        clearInterval(logTimer);
        logTimer = window.setInterval(() => log.samples++, req.interval * 1000);
      } else if (req.action === "stop") {
        clearInterval(logTimer);
        Object.assign(log, { active: false, files: log.files + 1 });
      }
      return { log: { ...log } };
    }
    case "apiStart":
      api.running = true;
      api.token = Array.from({ length: 32 }, () => "0123456789abcdef"[Math.floor(Math.random() * 16)]).join("");
      break;
    case "apiStop": api.running = false; break;
    case "scpiStart": scpi.running = true; break;
    case "scpiStop": scpi.running = false; break;
    case "mqttStart":
      if (req.password != null) password = req.password;
      Object.assign(mqtt, { state: "connecting", broker: "192.168.1.10:1883", error: "" });
      window.setTimeout(() => (mqtt.state = "on"), 900);
      clearInterval(mqttTimer);
      mqttTimer = window.setInterval(() => mqtt.state === "on" && mqtt.sent++, 1000);
      break;
    case "mqttStop": clearInterval(mqttTimer); Object.assign(mqtt, { state: "off", broker: "" }); break;
    case "fwPick":
      fw.job = null;
      fw.picked = { path: "/Users/demo/dist/openscope-hw40.bin", file: "openscope-hw40.bin", version: "v2026.11.12-u10", hw: "HW4.0", base: 0x8007000, size: 211968 };
      break;
    case "fwFlash":
      cancelled = false;
      fw.job = { stage: null, note: null, busy: true, dryRun: true, result: null };
      runFlash();
      break;
    case "fwCancel": cancelled = true; break;
    case "fwClose": clearTimeout(flashTimer); fw.job = null; break;
    default: throw `mock system: ${req.op}`;
  }
  return status();
}
