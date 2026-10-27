// Trend chart on the page: canvas sizing, theme colours, hover and a single
// requestAnimationFrame per change however many requests arrive.

import { $, setText } from './dom.js';
import { drawChart } from '../chart/draw.js';
import { clock } from '../chart/scale.js';
import { siFormat } from '../units.js';

function readTheme() {
  const css = getComputedStyle(document.documentElement);
  const c = (name) => css.getPropertyValue(name).trim();
  return {
    grid: c('--line-soft'),
    frame: c('--line'),
    label: c('--dim'),
    line: c('--amber'),
    fill0: 'rgba(255,176,0,0.18)',
    fill1: 'rgba(255,176,0,0)',
    cursor: c('--muted'),
    mark: c('--cyan'),
    dot: c('--text'),
  };
}

export class ChartView {
  constructor(canvas, trend) {
    this.canvas = canvas;
    this.trend = trend;
    this.windowSec = 120;
    this.hoverX = null;
    this.theme = readTheme();
    this.pending = false;
    canvas.addEventListener('mousemove', (e) => {
      this.hoverX = e.offsetX;
      this.request();
    });
    canvas.addEventListener('mouseleave', () => {
      this.hoverX = null;
      this.request();
    });
    new ResizeObserver(() => this.request()).observe(canvas.parentElement);
  }

  setWindow(sec) {
    this.windowSec = sec;
    this.request();
  }

  request() {
    if (this.pending) return;
    this.pending = true;
    requestAnimationFrame(() => {
      this.pending = false;
      this.draw();
    });
  }

  draw() {
    const dpr = window.devicePixelRatio || 1;
    const w = this.canvas.clientWidth;
    const h = this.canvas.clientHeight;
    if (!w || !h) return;
    if (this.canvas.width !== Math.round(w * dpr) || this.canvas.height !== Math.round(h * dpr)) {
      this.canvas.width = Math.round(w * dpr);
      this.canvas.height = Math.round(h * dpr);
    }
    const g = this.canvas.getContext('2d');
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    const last = this.trend.last();
    const t1 = Math.max(Date.now(), last ? last.t : 0);
    const first = this.trend.first();
    const t0 = this.windowSec ? t1 - this.windowSec * 1000 : first ? first.t : t1 - 60000;
    const { legend, tip } = drawChart(g, { trend: this.trend, t0, t1, width: w, height: h, hoverX: this.hoverX, theme: this.theme });

    const base = this.trend.base;
    setText($('chartLegend'), legend
      ? `${siFormat(legend.min, base)} … ${siFormat(legend.max, base)}  ·  Δ ${siFormat(legend.max - legend.min, base)}`
      : '');
    const tipEl = $('chartTip');
    tipEl.hidden = !tip;
    if (tip) {
      tipEl.textContent = `${clock(tip.t, true)}   ${siFormat(tip.v, base, { digits: 5 })}`;
      tipEl.style.left = `${Math.min(tip.x + 10, w - tipEl.offsetWidth - 4)}px`;
      tipEl.style.top = `${Math.max(4, tip.y - 30)}px`;
    }
  }
}
