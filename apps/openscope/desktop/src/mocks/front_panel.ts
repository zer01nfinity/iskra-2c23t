// Fake front_panel backend for UI work in a browser (see ../mock.ts): a
// 320×240 meter screen drawn on a canvas (multimeter, scope or generator,
// LEFT/RIGHT switch, MENU opens a menu, F1–F4 pick the soft keys).
import { mockState } from "../mock";

const W = 320;
const H = 240;
const SCREENS = ["DMM", "SCOPE", "GEN"] as const;
const SOFT: Record<string, string[]> = {
  DMM: ["AUTO", "HOLD", "REL", "RANGE"],
  SCOPE: ["CH1", "CH2", "TRIG", "MEAS"],
  GEN: ["WAVE", "FREQ", "AMP", "OUT"],
};
const MENU = ["Display", "Sound", "Auto power off", "Language", "Calibration", "About"];
const AMBER = "#f3b33e";
const CYAN = "#2fd3e6";
const VIOLET = "#b388ff";

const ui = { screen: 0, soft: 0, menu: false, item: 0, hold: false, value: 12 };
const t0 = Date.now();
let canvas: HTMLCanvasElement | null = null;

function frame(g: CanvasRenderingContext2D, name: string) {
  g.fillStyle = "#020406";
  g.fillRect(0, 0, W, H);
  // status bar: the screen's tab, the battery
  g.fillStyle = name === "DMM" ? AMBER : name === "SCOPE" ? CYAN : VIOLET;
  g.fillRect(0, 0, 52, 22);
  g.fillStyle = "#000";
  g.font = "bold 13px Menlo, monospace";
  g.textBaseline = "middle";
  g.textAlign = "center";
  g.fillText(name, 26, 11.5);
  g.strokeStyle = "#cfd6de";
  g.lineWidth = 1;
  g.strokeRect(286.5, 6.5, 22, 10);
  g.fillStyle = "#cfd6de";
  g.fillRect(309, 9, 2, 5);
  g.fillStyle = "#3ddb85";
  g.fillRect(288, 8, 15, 7);
  g.fillStyle = "#8c96a0";
  g.font = "10px Menlo, monospace";
  g.textAlign = "right";
  g.fillText(new Date().toLocaleTimeString([], { hour: "2-digit", minute: "2-digit" }), 278, 11.5);
}

function softKeys(g: CanvasRenderingContext2D, labels: string[], color: string) {
  const w = 72;
  labels.forEach((l, i) => {
    const x = 8 + i * (w + 6);
    const on = i === ui.soft;
    g.fillStyle = on ? color : "#1b202a";
    g.fillRect(x, 204, w, 30);
    g.fillStyle = on ? "#000" : "#aab4bf";
    g.font = "bold 11px Menlo, monospace";
    g.textAlign = "center";
    g.fillText(l, x + w / 2, 219.5);
  });
}

function dmm(g: CanvasRenderingContext2D, s: number) {
  if (!ui.hold) ui.value = 12 + 0.35 * Math.sin(s / 3) + 0.04 * Math.sin(s * 2.7);
  g.fillStyle = "#0e1216";
  g.fillRect(8, 30, 304, 166);
  g.fillStyle = AMBER;
  g.fillRect(8, 30, 3, 166);
  g.textAlign = "left";
  g.font = "bold 14px Menlo, monospace";
  g.fillStyle = AMBER;
  g.fillText("DC V", 20, 44);
  g.fillStyle = "#8c96a0";
  g.font = "10px Menlo, monospace";
  g.textAlign = "right";
  g.fillText(ui.hold ? "HOLD" : "AUTO", 302, 44);
  g.fillStyle = ui.hold ? "#8c96a0" : "#f2f4f6";
  g.font = "bold 62px Menlo, monospace";
  g.fillText(ui.value.toFixed(3), 262, 118);
  g.fillStyle = AMBER;
  g.font = "bold 26px Menlo, monospace";
  g.textAlign = "left";
  g.fillText("V", 270, 126);
  // bar graph
  const frac = (ui.value % 20) / 20;
  for (let i = 0; i < 40; i++) {
    g.fillStyle = i / 40 < frac ? AMBER : "#232a32";
    g.fillRect(20 + i * 7, 160, 5, i % 5 === 0 ? 14 : 10);
  }
  g.fillStyle = "#6b7580";
  g.font = "9px Menlo, monospace";
  g.fillText("MIN 11.652  MAX 12.389  AVG 12.031", 20, 186);
}

function scope(g: CanvasRenderingContext2D, s: number) {
  const x0 = 8;
  const y0 = 28;
  const w = 304;
  const h = 170;
  g.fillStyle = "#05080a";
  g.fillRect(x0, y0, w, h);
  g.strokeStyle = "#1d252d";
  g.lineWidth = 1;
  for (let i = 0; i <= 8; i++) {
    const x = Math.round(x0 + (i * w) / 8) + 0.5;
    g.beginPath();
    g.moveTo(x, y0);
    g.lineTo(x, y0 + h);
    g.stroke();
  }
  for (let i = 0; i <= 6; i++) {
    const y = Math.round(y0 + (i * h) / 6) + 0.5;
    g.beginPath();
    g.moveTo(x0, y);
    g.lineTo(x0 + w, y);
    g.stroke();
  }
  const trace = (color: string, f: (x: number) => number) => {
    g.strokeStyle = color;
    g.lineWidth = 1.5;
    g.beginPath();
    for (let i = 0; i <= w; i++) {
      const y = y0 + h / 2 - f(i / w) * (h / 2 - 8);
      if (i === 0) g.moveTo(x0 + i, y);
      else g.lineTo(x0 + i, y);
    }
    g.stroke();
  };
  trace("#f5c442", (x) => 0.7 * Math.sin(2 * Math.PI * (3 * x + s * 0.2)) + 0.2);
  trace(CYAN, (x) => (Math.sin(2 * Math.PI * (2 * x + s * 0.1)) > 0 ? -0.2 : -0.7));
  g.font = "10px Menlo, monospace";
  g.textAlign = "left";
  g.fillStyle = "#f5c442";
  g.fillText("CH1 1V  1kHz", 14, 190);
  g.fillStyle = CYAN;
  g.fillText("CH2 2V", 120, 190);
  g.fillStyle = "#aab4bf";
  g.textAlign = "right";
  g.fillText("200us", 306, 190);
}

function gen(g: CanvasRenderingContext2D, s: number) {
  g.fillStyle = "#0e1216";
  g.fillRect(8, 30, 304, 166);
  g.strokeStyle = VIOLET;
  g.lineWidth = 2;
  g.beginPath();
  for (let i = 0; i <= 280; i++) {
    const y = 80 - 34 * Math.sin((i / 280) * 4 * Math.PI + s);
    if (i === 0) g.moveTo(20 + i, y);
    else g.lineTo(20 + i, y);
  }
  g.stroke();
  g.textAlign = "left";
  g.font = "bold 20px Menlo, monospace";
  g.fillStyle = "#f2f4f6";
  g.fillText("SINE  1.000 kHz", 20, 150);
  g.font = "12px Menlo, monospace";
  g.fillStyle = "#8c96a0";
  g.fillText("AMP 3.3 Vpp   DUTY 50 %", 20, 174);
  g.fillStyle = "#3ddb85";
  g.textAlign = "right";
  g.fillText("OUT ON", 302, 174);
}

function menu(g: CanvasRenderingContext2D) {
  g.fillStyle = "rgba(0,0,0,0.6)";
  g.fillRect(0, 22, W, H - 22);
  g.fillStyle = "#151a20";
  g.fillRect(60, 36, 200, 20 + MENU.length * 22);
  g.strokeStyle = AMBER;
  g.strokeRect(60.5, 36.5, 199, 19 + MENU.length * 22);
  g.font = "12px Menlo, monospace";
  g.textAlign = "left";
  MENU.forEach((m, i) => {
    const y = 48 + i * 22;
    if (i === ui.item) {
      g.fillStyle = AMBER;
      g.fillRect(64, y - 1, 192, 20);
    }
    g.fillStyle = i === ui.item ? "#000" : "#cfd6de";
    g.fillText(m, 74, y + 9.5);
  });
}

function draw(): string {
  canvas ??= document.createElement("canvas");
  canvas.width = W;
  canvas.height = H;
  const g = canvas.getContext("2d")!;
  const s = (Date.now() - t0) / 1000;
  const name = SCREENS[ui.screen];
  frame(g, name);
  if (name === "DMM") dmm(g, s);
  else if (name === "SCOPE") scope(g, s);
  else gen(g, s);
  softKeys(g, SOFT[name], name === "DMM" ? AMBER : name === "SCOPE" ? CYAN : VIOLET);
  if (ui.menu) menu(g);
  return canvas.toDataURL("image/png").slice("data:image/png;base64,".length);
}

function key(name: string, long: boolean) {
  if (ui.menu) {
    if (name === "UP") ui.item = (ui.item + MENU.length - 1) % MENU.length;
    else if (name === "DOWN") ui.item = (ui.item + 1) % MENU.length;
    else if (name === "OK" || name === "MENU") ui.menu = false;
    return;
  }
  if (name === "MENU") ui.menu = true;
  else if (name === "LEFT") ui.screen = (ui.screen + SCREENS.length - 1) % SCREENS.length;
  else if (name === "RIGHT") ui.screen = (ui.screen + 1) % SCREENS.length;
  else if (/^F[1-4]$/.test(name)) {
    ui.soft = Number(name[1]) - 1;
    if (SCREENS[ui.screen] === "DMM" && ui.soft === 1 && !long) ui.hold = !ui.hold;
  }
}

export default async function (req: Record<string, any>): Promise<any> {
  switch (req.op) {
    case "screenshot":
      // a real transfer takes a while: ~40 ms (RLE, u8+) or ~400 ms (BMP)
      await new Promise((r) => setTimeout(r, mockState.caps.u8 ? 40 : 400));
      return { png: draw(), width: W, height: H };
    case "key":
      key(req.name, req.long);
      return null;
    default:
      throw `mock front_panel: ${req.op}`;
  }
}
