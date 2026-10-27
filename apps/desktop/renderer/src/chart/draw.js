// Trend chart renderer: draws a TrendBuffer window onto a 2D context.

import { clock, niceStep, niceTimeStep, valueRange } from './scale.js';
import { siFormat } from '../units.js';

const PAD = { l: 78, r: 12, t: 8, b: 22 };

// model: {trend, t0, t1, width, height, hoverX, theme}
// theme: {grid, frame, label, line, fill0, fill1, cursor, dot}
// Returns {legend: {min, max} | null, tip: {x, y, t, v} | null}.
export function drawChart(g, model) {
  const { trend, t0, t1, width: w, height: h, theme } = model;
  const pw = w - PAD.l - PAD.r;
  const ph = h - PAD.t - PAD.b;
  g.clearRect(0, 0, w, h);
  if (pw <= 0 || ph <= 0) return { legend: null, tip: null };

  const { cols, min, max } = trend.columns(t0, t1, Math.max(1, Math.round(pw)));
  const { lo, hi } = valueRange(min, max);
  const span = Math.max(1, t1 - t0);
  const X = (t) => PAD.l + ((t - t0) / span) * pw;
  const Y = (v) => PAD.t + (1 - (v - lo) / (hi - lo)) * ph;

  // grid + labels
  g.font = '11px "PT Mono", Menlo, monospace';
  g.lineWidth = 1;
  const step = niceStep((hi - lo) / 5);
  // enough significant digits for neighbouring labels to differ
  const digits = Math.min(7, Math.max(3, Math.ceil(Math.log10(Math.max(Math.abs(hi), Math.abs(lo)) / step)) + 1));
  g.textBaseline = 'middle';
  g.textAlign = 'right';
  for (let v = Math.ceil(lo / step) * step; v <= hi; v += step) {
    const y = Math.round(Y(v)) + 0.5;
    g.strokeStyle = theme.grid;
    g.beginPath();
    g.moveTo(PAD.l, y);
    g.lineTo(w - PAD.r, y);
    g.stroke();
    g.fillStyle = theme.label;
    const value = Math.abs(v) < step * 1e-6 ? 0 : v;
    g.fillText(siFormat(value, trend.base, { digits }), PAD.l - 8, y);
  }
  const tStep = niceTimeStep(span / 6);
  g.textAlign = 'center';
  g.textBaseline = 'top';
  for (let t = Math.ceil(t0 / tStep) * tStep; t <= t1; t += tStep) {
    const x = Math.round(X(t)) + 0.5;
    g.strokeStyle = theme.grid;
    g.beginPath();
    g.moveTo(x, PAD.t);
    g.lineTo(x, PAD.t + ph);
    g.stroke();
    g.fillStyle = theme.label;
    g.fillText(clock(t, tStep < 60000), x, PAD.t + ph + 6);
  }
  g.strokeStyle = theme.frame;
  g.strokeRect(PAD.l + 0.5, PAD.t + 0.5, pw, ph);
  if (!cols.length) return { legend: null, tip: null };

  // area under the trace
  const grad = g.createLinearGradient(0, PAD.t, 0, PAD.t + ph);
  grad.addColorStop(0, theme.fill0);
  grad.addColorStop(1, theme.fill1);
  g.beginPath();
  cols.forEach((c, i) => (i ? g.lineTo(X(c.t), Y(c.last)) : g.moveTo(X(c.t), Y(c.first))));
  g.lineTo(X(cols[cols.length - 1].t), PAD.t + ph);
  g.lineTo(X(cols[0].t), PAD.t + ph);
  g.closePath();
  g.fillStyle = grad;
  g.fill();

  // trace: a vertical stroke per column covers its min..max (no detail lost)
  g.beginPath();
  cols.forEach((c, i) => {
    const x = X(c.t);
    if (i) g.lineTo(x, Y(c.first));
    else g.moveTo(x, Y(c.first));
    if (c.hi !== c.lo) {
      g.lineTo(x, Y(c.hi));
      g.lineTo(x, Y(c.lo));
    }
    g.lineTo(x, Y(c.last));
  });
  g.strokeStyle = theme.line;
  g.lineWidth = 1.6;
  g.stroke();
  const tail = cols[cols.length - 1];
  g.fillStyle = theme.line;
  g.beginPath();
  g.arc(X(tail.t), Y(tail.last), 3, 0, Math.PI * 2);
  g.fill();

  // log markers
  g.font = '10px "PT Mono", monospace';
  for (const m of trend.marks || []) {
    if (m.t < t0 || m.t > t1) continue;
    const x = Math.round(X(m.t)) + 0.5;
    g.strokeStyle = theme.mark || theme.cursor;
    g.setLineDash([3, 3]);
    g.beginPath();
    g.moveTo(x, PAD.t);
    g.lineTo(x, PAD.t + ph);
    g.stroke();
    g.setLineDash([]);
    g.fillStyle = theme.mark || theme.cursor;
    g.fillText(m.text.slice(0, 24), x + 3, PAD.t + 11);
  }

  // hover
  let tip = null;
  if (model.hoverX !== null && model.hoverX >= PAD.l && model.hoverX <= w - PAD.r) {
    const p = trend.nearest(t0 + ((model.hoverX - PAD.l) / pw) * span);
    if (p && p.t >= t0) {
      const x = X(p.t);
      const y = Y(p.v);
      g.strokeStyle = theme.cursor;
      g.lineWidth = 1;
      g.setLineDash([3, 3]);
      g.beginPath();
      g.moveTo(x, PAD.t);
      g.lineTo(x, PAD.t + ph);
      g.stroke();
      g.setLineDash([]);
      g.fillStyle = theme.dot;
      g.beginPath();
      g.arc(x, y, 3.5, 0, Math.PI * 2);
      g.fill();
      tip = { x, y, t: p.t, v: p.v };
    }
  }
  return { legend: { min, max }, tip };
}
