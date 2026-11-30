<!-- A small canvas chart: a line (trend, Allan deviation) or bars (histogram),
     axes with SI labels, a quiet grid, sharp on Retina screens. Thousands of
     points are reduced to min/max per pixel column so spikes survive. -->
<script setup lang="ts">
import { onBeforeUnmount, onMounted, ref, watch } from "vue";

const props = withDefaults(
  defineProps<{
    x: number[];
    y: number[];
    kind?: "line" | "bars";
    color?: string;
    xFormat?: (v: number) => string;
    yFormat?: (v: number) => string;
    logX?: boolean;
    logY?: boolean;
    /** bar width in x units (bars) */
    barWidth?: number;
    dots?: boolean;
    empty?: string;
  }>(),
  { kind: "line", color: "#f3b33e", empty: "" },
);

const canvas = ref<HTMLCanvasElement>();
const box = ref<HTMLDivElement>();
let frame = 0;
let observer: ResizeObserver | null = null;

function niceTicks(lo: number, hi: number, n: number): number[] {
  const span = hi - lo || Math.abs(hi) || 1;
  const raw = span / n;
  const mag = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((s) => s >= raw) ?? raw;
  const out: number[] = [];
  for (let v = Math.ceil(lo / step) * step; v <= hi + step * 1e-9; v += step) out.push(Math.abs(v) < step * 1e-9 ? 0 : v);
  return out;
}

function logTicks(lo: number, hi: number): number[] {
  const out: number[] = [];
  for (let e = Math.floor(lo); e <= Math.ceil(hi); e++) if (e >= lo - 1e-9 && e <= hi + 1e-9) out.push(e);
  return out;
}

function draw() {
  const c = canvas.value;
  const b = box.value;
  if (!c || !b) return;
  const dpr = window.devicePixelRatio || 1;
  const W = b.clientWidth;
  const H = b.clientHeight;
  c.width = Math.round(W * dpr);
  c.height = Math.round(H * dpr);
  c.style.width = `${W}px`;
  c.style.height = `${H}px`;
  const g = c.getContext("2d")!;
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, W, H);
  const font = getComputedStyle(document.body).fontFamily;
  g.font = `11px ${font}`;

  const fx = (v: number) => (props.logX ? Math.log10(v) : v);
  const fy = (v: number) => (props.logY ? Math.log10(v) : v);
  const xs: number[] = [];
  const ys: number[] = [];
  for (let i = 0; i < Math.min(props.x.length, props.y.length); i++) {
    const a = fx(props.x[i]);
    const v = fy(props.y[i]);
    if (isFinite(a) && isFinite(v)) {
      xs.push(a);
      ys.push(v);
    }
  }
  if (xs.length === 0) {
    if (props.empty) {
      g.fillStyle = "#9c9c9c";
      g.font = `13px ${font}`;
      g.textAlign = "center";
      g.fillText(props.empty, W / 2, H / 2);
    }
    return;
  }
  let x0 = Math.min(...xs);
  let x1 = Math.max(...xs);
  let y0 = Math.min(...ys);
  let y1 = Math.max(...ys);
  if (props.kind === "bars") {
    y0 = 0;
    const bw = props.barWidth ?? 0;
    x0 -= bw / 2;
    x1 += bw / 2;
  }
  if (x1 === x0) x1 = x0 + 1;
  // a steady value still gets a readable axis
  const pad = Math.max((y1 - y0) * 0.08, Math.abs(y1) * 0.002, 1e-12);
  if (props.kind !== "bars") y0 -= pad;
  y1 += pad;

  const yTicks = props.logY ? logTicks(y0, y1) : niceTicks(y0, y1, 4);
  const yLabels = yTicks.map((v) => (props.yFormat ? props.yFormat(props.logY ? 10 ** v : v) : String(v)));
  const left = Math.max(...yLabels.map((s) => g.measureText(s).width)) + 12;
  const right = 8;
  const top = 8;
  const bottom = 22;
  const pw = W - left - right;
  const ph = H - top - bottom;
  const px = (v: number) => left + ((v - x0) / (x1 - x0)) * pw;
  const py = (v: number) => top + (1 - (v - y0) / (y1 - y0)) * ph;

  // grid + y labels
  g.textAlign = "right";
  g.textBaseline = "middle";
  yTicks.forEach((v, i) => {
    const y = Math.round(py(v)) + 0.5;
    if (y < top - 1 || y > top + ph + 1) return;
    g.strokeStyle = "rgba(255,255,255,0.08)";
    g.lineWidth = 1;
    g.beginPath();
    g.moveTo(left, y);
    g.lineTo(left + pw, y);
    g.stroke();
    g.fillStyle = "#8e8e8e";
    g.fillText(yLabels[i], left - 6, y);
  });
  // x labels with dashed verticals
  const xTicks = props.logX ? logTicks(x0, x1) : niceTicks(x0, x1, Math.max(2, Math.floor(pw / 110)));
  g.textAlign = "center";
  g.textBaseline = "top";
  g.setLineDash([2, 3]);
  for (const v of xTicks) {
    const x = Math.round(px(v)) + 0.5;
    if (x < left || x > left + pw) continue;
    g.strokeStyle = "rgba(255,255,255,0.07)";
    g.beginPath();
    g.moveTo(x, top);
    g.lineTo(x, top + ph);
    g.stroke();
    g.fillStyle = "#8e8e8e";
    g.fillText(props.xFormat ? props.xFormat(props.logX ? 10 ** v : v) : String(v), x, top + ph + 6);
  }
  g.setLineDash([]);

  g.save();
  g.beginPath();
  g.rect(left, top - 2, pw, ph + 4);
  g.clip();
  if (props.kind === "bars") {
    const bw = Math.max(1, ((props.barWidth ?? 1) / (x1 - x0)) * pw - 2);
    const grad = g.createLinearGradient(0, top, 0, top + ph);
    grad.addColorStop(0, props.color);
    grad.addColorStop(1, `${props.color}99`);
    g.fillStyle = grad;
    xs.forEach((x, i) => {
      const h = py(y0) - py(ys[i]);
      const r = Math.min(3, bw / 2);
      g.beginPath();
      g.roundRect(px(x) - bw / 2, py(ys[i]), bw, h, [r, r, 0, 0]);
      g.fill();
    });
  } else {
    // min/max per pixel column
    const cols = new Map<number, [number, number, number, number]>();
    xs.forEach((x, i) => {
      const col = Math.round(px(x));
      const c = cols.get(col);
      if (!c) cols.set(col, [ys[i], ys[i], ys[i], ys[i]]);
      else {
        c[0] = Math.min(c[0], ys[i]);
        c[1] = Math.max(c[1], ys[i]);
        c[3] = ys[i];
      }
    });
    const pts = [...cols.entries()].sort((a, b) => a[0] - b[0]);
    // soft fill under the line
    const grad = g.createLinearGradient(0, top, 0, top + ph);
    grad.addColorStop(0, `${props.color}33`);
    grad.addColorStop(1, `${props.color}00`);
    g.beginPath();
    pts.forEach(([x, [lo, hi, first, last]], i) => {
      if (i === 0) g.moveTo(x, py(first));
      else g.lineTo(x, py(first));
      if (hi !== lo) {
        g.lineTo(x, py(lo));
        g.lineTo(x, py(hi));
      }
      g.lineTo(x, py(last));
    });
    g.lineWidth = 2;
    g.lineJoin = "round";
    g.lineCap = "round";
    g.strokeStyle = props.color;
    g.stroke();
    if (!props.logY && pts.length > 1) {
      g.lineTo(pts[pts.length - 1][0], top + ph);
      g.lineTo(pts[0][0], top + ph);
      g.closePath();
      g.fillStyle = grad;
      g.fill();
    }
    if (props.dots) {
      g.fillStyle = props.color;
      xs.forEach((x, i) => {
        g.beginPath();
        g.arc(px(x), py(ys[i]), 3, 0, Math.PI * 2);
        g.fill();
      });
    }
  }
  g.restore();
}

function schedule() {
  cancelAnimationFrame(frame);
  frame = requestAnimationFrame(draw);
}

onMounted(() => {
  observer = new ResizeObserver(schedule);
  if (box.value) observer.observe(box.value);
  schedule();
});
onBeforeUnmount(() => {
  observer?.disconnect();
  cancelAnimationFrame(frame);
});
watch(() => [props.x, props.y, props.kind, props.color], schedule);
</script>

<template>
  <div ref="box" class="chart"><canvas ref="canvas" /></div>
</template>

<style scoped>
.chart {
  position: relative;
  width: 100%;
  height: 100%;
  min-height: 120px;
}
canvas {
  position: absolute;
  inset: 0;
}
</style>
