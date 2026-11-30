<!-- The oscilloscope screen: a device-like graticule and the traces of the
     selected view on a DPR-aware canvas. New captures glide from the last
     one, a new view fades in, and a capture with more samples than pixels is
     drawn as min/max per pixel column so it stays crisp. -->
<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref, watch } from "vue";
import { sc } from "./state";
import { t } from "../../i18n";
import { hz, si } from "../../units";

const box = ref<HTMLDivElement>();
const canvas = ref<HTMLCanvasElement>();
let ctx: CanvasRenderingContext2D | null = null;
let W = 0;
let H = 0;
let dpr = 1;
let raf = 0;

const C = { ch1: "#f5c442", ch2: "#2fd3e6", green: "#3ddb85", red: "#ff4d4d", orange: "#ff7a45", cyan: "#2fd3e6", amber: "#f3b33e" };
const MONO = '11px "SF Mono", ui-monospace, Menlo, "Cascadia Mono", Consolas, monospace';
const ease = (x: number) => 1 - Math.pow(1 - Math.min(1, Math.max(0, x)), 3);

// tweening: what is on screen glides to each new capture
type Arrays = { ch1: number[]; ch2: number[]; p: number[]; rng: number; prng: number };
let from: Arrays | null = null;
let to: Arrays | null = null;
let tweenAt = 0;
const TWEEN = 130;
let modeAt = performance.now();

function lerpArr(a: number[], b: number[], k: number): number[] {
  if (a.length !== b.length || k >= 1) return b;
  const out = new Array(b.length);
  for (let i = 0; i < b.length; i++) out[i] = a[i] + (b[i] - a[i]) * k;
  return out;
}

function current(now: number): Arrays | null {
  if (!to) return null;
  const k = ease((now - tweenAt) / TWEEN);
  if (!from || k >= 1) return to;
  return {
    ch1: lerpArr(from.ch1, to.ch1, k),
    ch2: lerpArr(from.ch2, to.ch2, k),
    p: lerpArr(from.p, to.p, k),
    rng: from.rng + (to.rng - from.rng) * k,
    prng: from.prng + (to.prng - from.prng) * k,
  };
}

function range(): number {
  const c = sc.capture!;
  let m = 0;
  for (const v of c.ch1) m = Math.max(m, Math.abs(v));
  for (const v of c.ch2) m = Math.max(m, Math.abs(v));
  const div = Math.max(c.vdiv[0], c.vdiv[1]);
  return Math.max(div > 0 ? div * 4 : 0, m * 1.1, 1);
}

function retarget() {
  const now = performance.now();
  const c = sc.capture;
  if (!c) {
    from = to = null;
    return;
  }
  const p = sc.power?.p ?? [];
  let pm = 0;
  for (const v of p) pm = Math.max(pm, Math.abs(v));
  const next: Arrays = { ch1: c.ch1, ch2: c.ch2, p, rng: range(), prng: Math.max(pm, 1e-9) * 1.1 };
  from = current(now);
  to = next;
  tweenAt = now;
}

// ---------------------------------------------------------------- drawing

type R = { x: number; y: number; w: number; h: number };

function px(v: number) {
  return Math.round(v * dpr) / dpr + 0.5 / dpr;
}

function grid(r: R) {
  const g = ctx!;
  g.lineWidth = 1 / dpr;
  g.strokeStyle = "rgba(255,255,255,0.09)";
  g.beginPath();
  for (let i = 0; i <= 12; i++) {
    const x = px(r.x + (r.w * i) / 12);
    g.moveTo(x, r.y);
    g.lineTo(x, r.y + r.h);
  }
  for (let i = 0; i <= 8; i++) {
    const y = px(r.y + (r.h * i) / 8);
    g.moveTo(r.x, y);
    g.lineTo(r.x + r.w, y);
  }
  g.stroke();
  // centre axes with fifth-of-a-division ticks, like the meter's screen
  const cx = px(r.x + r.w / 2);
  const cy = px(r.y + r.h / 2);
  g.strokeStyle = "rgba(255,255,255,0.2)";
  g.beginPath();
  g.moveTo(cx, r.y);
  g.lineTo(cx, r.y + r.h);
  g.moveTo(r.x, cy);
  g.lineTo(r.x + r.w, cy);
  for (let i = 0; i <= 60; i++) {
    const x = px(r.x + (r.w * i) / 60);
    g.moveTo(x, cy - 3);
    g.lineTo(x, cy + 3);
  }
  for (let i = 0; i <= 40; i++) {
    const y = px(r.y + (r.h * i) / 40);
    g.moveTo(cx - 3, y);
    g.lineTo(cx + 3, y);
  }
  g.stroke();
}

/** A capture as a path: every sample when they fit, min/max per device pixel otherwise. */
function tracePath(v: number[], r: R, rng: number): Path2D {
  const p = new Path2D();
  const n = v.length;
  if (n < 2 || !(rng > 0)) return p;
  const mid = r.y + r.h / 2;
  const y = (mv: number) => mid - (mv / rng) * (r.h / 2);
  const cols = Math.max(1, Math.round(r.w * dpr));
  if (n <= cols * 1.5) {
    for (let i = 0; i < n; i++) {
      const x = r.x + (r.w * i) / (n - 1);
      if (i === 0) p.moveTo(x, y(v[i]));
      else p.lineTo(x, y(v[i]));
    }
    return p;
  }
  const per = n / cols;
  for (let c = 0; c < cols; c++) {
    const a = Math.min(n - 1, Math.floor(c * per));
    const b = Math.min(n, Math.max(a + 1, Math.floor((c + 1) * per)));
    let lo = Infinity;
    let hi = -Infinity;
    for (let i = a; i < b; i++) {
      lo = Math.min(lo, v[i]);
      hi = Math.max(hi, v[i]);
    }
    const x = r.x + (r.w * c) / (cols - 1);
    if (c === 0) p.moveTo(x, y(v[a]));
    p.lineTo(x, y(hi));
    p.lineTo(x, y(lo));
  }
  return p;
}

function stroke(path: Path2D, color: string, width = 1.4, glow = true, dash?: number[]) {
  const g = ctx!;
  g.save();
  g.strokeStyle = color;
  g.lineWidth = width;
  g.lineJoin = "round";
  g.lineCap = "round";
  if (dash) g.setLineDash(dash);
  if (glow) {
    g.shadowColor = color;
    g.shadowBlur = 6;
  }
  g.stroke(path);
  g.restore();
}

function label(r: R, text: string, color: string) {
  const g = ctx!;
  g.font = MONO;
  g.fillStyle = color;
  g.textBaseline = "middle";
  g.textAlign = "left";
  g.fillText(text, r.x + 8, r.y + r.h - 11);
}

function signal(r: R, a: Arrays) {
  const g = ctx!;
  const n = a.ch1.length;
  if (sc.mode === "signal" && sc.refsVisible) {
    for (const [slot, w] of Object.entries(sc.refs)) {
      stroke(tracePath(w, r, a.rng), slot === "A" ? "rgba(255,255,255,0.38)" : "rgba(175,82,222,0.6)", 1, false, [4, 3]);
    }
  }
  if (sc.mode === "signal" && sc.mask) {
    // the band between the limits, then its edges
    const lo = tracePath(sc.mask.lo, r, a.rng);
    const hi = tracePath(sc.mask.hi, r, a.rng);
    const fail = sc.maskState?.pass === false;
    stroke(hi, fail ? "rgba(255,77,77,0.55)" : "rgba(61,219,133,0.55)", 1, false);
    stroke(lo, fail ? "rgba(255,77,77,0.55)" : "rgba(61,219,133,0.55)", 1, false);
    const first = sc.maskState?.first;
    if (first != null && sc.maskState?.pass === false) {
      const x = px(r.x + (r.w * first) / Math.max(1, n - 1));
      g.save();
      g.strokeStyle = C.red;
      g.lineWidth = 2;
      g.shadowColor = C.red;
      g.shadowBlur = 8;
      g.beginPath();
      g.moveTo(x, r.y);
      g.lineTo(x, r.y + r.h);
      g.stroke();
      g.restore();
    }
  }
  if (sc.show[1]) stroke(tracePath(a.ch2, r, a.rng), C.ch2);
  if (sc.show[0]) stroke(tracePath(a.ch1, r, a.rng), C.ch1);
  if (sc.mode === "decoder" && sc.decoder) frames(r, n);
  label(r, `${si(a.rng / 4 / 1000, "V")}/div`, C.ch1);
}

/** Decoded frames as boxes along the top; labels that would collide go one lane down. */
function frames(r: R, n: number) {
  const g = ctx!;
  g.font = '10px "SF Mono", ui-monospace, Menlo, monospace';
  g.textAlign = "center";
  g.textBaseline = "middle";
  const lanes: number[] = [-Infinity, -Infinity, -Infinity];
  for (const f of sc.decoder!.frames) {
    const x0 = r.x + (r.w * f.s) / Math.max(1, n - 1);
    const x1 = r.x + (r.w * f.e) / Math.max(1, n - 1);
    const tw = g.measureText(f.label).width + 8;
    const w = Math.max(14, x1 - x0, tw);
    const cx = Math.max(x0 + w / 2, (x0 + x1) / 2);
    const left = cx - w / 2;
    let lane = lanes.findIndex((end) => left >= end + 2);
    if (lane < 0) lane = lanes.indexOf(Math.min(...lanes));
    lanes[lane] = left + w;
    const y = r.y + 6 + lane * 22;
    g.fillStyle = f.err ? "rgba(255,77,77,0.38)" : "rgba(61,219,133,0.24)";
    g.strokeStyle = f.err ? "rgba(255,77,77,0.7)" : "rgba(61,219,133,0.5)";
    g.lineWidth = 1 / dpr;
    g.beginPath();
    g.roundRect(left, y, w, 18, 4);
    g.fill();
    g.stroke();
    // the span on the trace
    g.fillStyle = f.err ? "rgba(255,77,77,0.06)" : "rgba(61,219,133,0.05)";
    g.fillRect(x0, y + 18, Math.max(1, x1 - x0), r.h - (y + 18 - r.y));
    g.fillStyle = "#fff";
    g.fillText(f.label, cx, y + 9.5);
  }
}

function spectrum(r: R) {
  const g = ctx!;
  const top = 20;
  const bottom = -100;
  // dB scale on the left
  g.font = '10px "SF Mono", ui-monospace, Menlo, monospace';
  g.fillStyle = "rgba(255,255,255,0.35)";
  g.textAlign = "left";
  g.textBaseline = "top";
  for (let i = 1; i < 8; i++) g.fillText(`${top - i * 15}`, r.x + 4, r.y + (r.h * i) / 8 + 2);
  let labelled = false;
  for (const k of [1, 0]) {
    const s = sc.spectrum?.[k];
    if (!sc.show[k] || !s || s.db.length < 2) continue;
    const color = k === 0 ? C.ch1 : C.ch2;
    const p = new Path2D();
    const yOf = (db: number) => r.y + (r.h * (top - Math.max(bottom, Math.min(top, db)))) / (top - bottom);
    s.db.forEach((db, i) => {
      const x = r.x + (r.w * i) / (s.db.length - 1);
      if (i === 0) p.moveTo(x, yOf(db));
      else p.lineTo(x, yOf(db));
    });
    const fill = new Path2D(p);
    fill.lineTo(r.x + r.w, r.y + r.h);
    fill.lineTo(r.x, r.y + r.h);
    fill.closePath();
    const grad = g.createLinearGradient(0, r.y, 0, r.y + r.h);
    grad.addColorStop(0, color + "40");
    grad.addColorStop(1, color + "00");
    g.fillStyle = grad;
    g.fill(fill);
    stroke(p, color, 1.2);
  }
  for (const k of [0, 1]) {
    const s = sc.spectrum?.[k];
    if (labelled || !sc.show[k] || !s) continue;
    labelled = true;
    label(r, `PK ${hz(s.peakHz)} ${s.peakDb.toFixed(1)} dBV · 0…${hz(s.binHz * s.db.length)}`, "#fff");
  }
}

function placeholder(r: R, text: string) {
  const g = ctx!;
  g.font = "14px -apple-system, BlinkMacSystemFont, sans-serif";
  g.fillStyle = "#9c9c9c";
  g.textAlign = "center";
  g.textBaseline = "middle";
  g.fillText(text, r.x + r.w / 2, r.y + r.h / 2);
}

function bode(r: R) {
  const b = sc.bode;
  if (!b || b.hz.length < 2 || !(b.hz[b.hz.length - 1] > b.hz[0])) {
    placeholder(r, t("Немає результатів Bode", "No Bode results"));
    return;
  }
  const f0 = b.hz[0];
  const f1 = b.hz[b.hz.length - 1];
  const lx = (f: number) => r.x + (r.w * Math.log10(f / f0)) / Math.log10(f1 / f0);
  const mag = new Path2D();
  const ph = new Path2D();
  b.hz.forEach((f, i) => {
    const x = lx(f);
    const ym = r.y + ((r.h / 2) * (20 - Math.max(-60, Math.min(20, b.db[i])))) / 80;
    const yp = r.y + r.h / 2 + ((r.h / 2) * (180 - Math.max(-180, Math.min(180, b.deg[i])))) / 360;
    if (i === 0) {
      mag.moveTo(x, ym);
      ph.moveTo(x, yp);
    } else {
      mag.lineTo(x, ym);
      ph.lineTo(x, yp);
    }
  });
  if (b.corner) {
    const g = ctx!;
    const x = px(lx(b.corner));
    g.save();
    g.setLineDash([3, 4]);
    g.strokeStyle = "rgba(255,255,255,0.35)";
    g.lineWidth = 1;
    g.beginPath();
    g.moveTo(x, r.y);
    g.lineTo(x, r.y + r.h);
    g.stroke();
    g.restore();
  }
  stroke(mag, C.cyan, 1.6);
  stroke(ph, C.amber, 1.6);
  label(r, `${hz(f0)} … ${hz(f1)}   ` + t("дБ (+20…−60) · фаза (±180°)", "dB (+20…−60) · phase (±180°)"), "#fff");
}

function xy(r: R) {
  const v = sc.xy;
  if (!v || !(v.xr > 0) || !(v.yr > 0)) return;
  const g = ctx!;
  g.save();
  g.fillStyle = C.green;
  g.shadowColor = C.green;
  g.shadowBlur = 5;
  g.beginPath();
  const n = Math.min(v.x.length, v.y.length);
  for (let i = 0; i < n; i++) {
    const x = r.x + r.w / 2 + (v.x[i] / v.xr) * (r.w / 2);
    const y = r.y + r.h / 2 - (v.y[i] / v.yr) * (r.h / 2);
    g.moveTo(x + 1.1, y);
    g.arc(x, y, 1.1, 0, Math.PI * 2);
  }
  g.fill();
  g.restore();
  label(r, `X ±${si(v.xr, "V")}   Y ±${si(v.yr, "A")}`, "#fff");
}

function power(r: R, a: Arrays) {
  if (!sc.power || a.p.length < 2) return;
  stroke(tracePath(a.p, r, a.prng), C.orange);
  label(r, `P ±${si(a.prng, "W")}`, C.orange);
}

function draw() {
  raf = 0;
  if (!ctx || !W || !H) return;
  const now = performance.now();
  const g = ctx;
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, W, H);
  const r: R = { x: 6, y: 6, w: W - 12, h: H - 12 };
  grid(r);
  const fade = ease((now - modeAt) / 260);
  g.save();
  g.globalAlpha = fade;
  const a = current(now);
  g.save();
  g.beginPath();
  g.rect(r.x, r.y, r.w, r.h);
  g.clip();
  switch (sc.mode) {
    case "signal":
    case "decoder":
      if (a) signal(r, a);
      break;
    case "spectrum":
      spectrum(r);
      break;
    case "bode":
      bode(r);
      break;
    case "xy":
      xy(r);
      break;
    case "power":
      if (a) power(r, a);
      break;
  }
  g.restore();
  g.restore();
  if (fade < 1 || (from && now - tweenAt < TWEEN)) schedule();
}

function schedule() {
  if (!raf) raf = requestAnimationFrame(draw);
}

function resize() {
  const el = box.value;
  const cv = canvas.value;
  if (!el || !cv) return;
  dpr = window.devicePixelRatio || 1;
  W = el.clientWidth;
  H = el.clientHeight;
  cv.width = Math.round(W * dpr);
  cv.height = Math.round(H * dpr);
  cv.style.width = `${W}px`;
  cv.style.height = `${H}px`;
  draw();
}

let ro: ResizeObserver | null = null;
onMounted(() => {
  ctx = canvas.value!.getContext("2d");
  ro = new ResizeObserver(resize);
  ro.observe(box.value!);
  retarget();
  resize();
});
onBeforeUnmount(() => {
  ro?.disconnect();
  cancelAnimationFrame(raf);
});

watch(() => sc.seq, () => {
  retarget();
  schedule();
});
watch(() => sc.mode, () => {
  modeAt = performance.now();
  from = null;
  schedule();
});
watch(() => [sc.show[0], sc.show[1]], schedule);
</script>

<template>
  <div ref="box" class="plot">
    <canvas ref="canvas" />
    <Transition name="fade">
      <div v-if="!sc.capture && sc.mode !== 'bode'" class="hint">{{ t("Натисніть «Наживо» або «Захопити»", "Press Live or Capture") }}</div>
    </Transition>
  </div>
</template>

<style scoped>
.plot {
  position: relative;
  flex: 1;
  min-height: 420px;
  border-radius: 8px;
  background: #050505;
  border: 1px solid var(--panel-line);
  overflow: hidden;
}
canvas {
  position: absolute;
  inset: 0;
  display: block;
}
.hint {
  position: absolute;
  inset: 0;
  display: flex;
  align-items: center;
  justify-content: center;
  color: var(--text-2);
  font-size: 14px;
  pointer-events: none;
}
</style>
