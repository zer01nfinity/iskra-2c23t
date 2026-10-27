// Multimeter tab, chart panel: the trend, or a histogram / Allan deviation of
// the readings in the chosen time window, with the drift in the legend.
import { $, css, fitCanvas, setText } from './dom.js';
import { allanDeviation, drift, histogram, medianStep } from '../stats.js';
import { siFormat } from '../units.js';

export class StatsView {
  constructor({ trend, chart, t }) {
    this.trend = trend;
    this.chart = chart;
    this.t = t;
    this.mode = 'trend';
    this.pending = false;
    $('chartModeSeg').querySelectorAll('button').forEach((b) => b.addEventListener('click', () => this.setMode(b.dataset.cmode)));
    new ResizeObserver(() => this.request()).observe($('statsCanvas').parentElement);
  }

  setMode(mode) {
    this.mode = mode;
    $('chartModeSeg').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.cmode === mode));
    $('statsCanvas').hidden = mode === 'trend';
    $('chart').hidden = mode !== 'trend';
    if (mode === 'trend') this.chart.request();
    else this.request();
  }

  // Readings in the chart's time window: {times, values}.
  windowData() {
    const tr = this.trend;
    const last = tr.last();
    if (!last) return { times: [], values: [] };
    const t0 = this.chart.windowSec ? last.t - this.chart.windowSec * 1000 : -Infinity;
    const times = [];
    const values = [];
    for (let k = tr.lowerBound(t0); k < tr.length; k++) {
      const s = tr.at(k);
      times.push(s.t);
      values.push(s.v);
    }
    return { times, values };
  }

  request() {
    if (this.mode === 'trend') {
      this.chart.request();
      return;
    }
    if (this.pending) return;
    this.pending = true;
    requestAnimationFrame(() => {
      this.pending = false;
      this.draw();
    });
  }

  draw() {
    const { g, w, h } = fitCanvas($('statsCanvas'));
    if (!w || !h) return;
    g.clearRect(0, 0, w, h);
    g.font = '11px "PT Mono", monospace';
    const { times, values } = this.windowData();
    const base = this.trend.base;
    const box = { x: 64, y: 10, w: w - 76, h: h - 34 };
    g.strokeStyle = css('--line');
    g.strokeRect(box.x + 0.5, box.y + 0.5, box.w, box.h);
    if (values.length < 8) {
      g.fillStyle = css('--dim');
      g.fillText(this.t('needMoreData'), box.x + 12, box.y + 22);
      setText($('chartLegend'), '');
      return;
    }
    const d = drift(times, values);
    const driftText = d ? `${this.t('drift')} ${siFormat(d.perHour, base, { digits: 3 })}/${this.t('hour')}` : '';
    if (this.mode === 'hist') this.drawHistogram(g, box, values, base, driftText);
    else this.drawAllan(g, box, times, values, base, driftText);
  }

  drawHistogram(g, box, values, base, driftText) {
    const hst = histogram(values);
    const peak = Math.max(...hst.counts);
    const bw = box.w / hst.counts.length;
    g.fillStyle = 'rgba(255,176,0,0.55)';
    g.strokeStyle = css('--amber');
    hst.counts.forEach((c, k) => {
      const bh = (c / peak) * (box.h - 4);
      g.fillRect(box.x + k * bw + 1, box.y + box.h - bh, Math.max(1, bw - 2), bh);
    });
    // mean and ±1σ
    const xOf = (v) => box.x + ((v - hst.min) / (hst.max - hst.min || 1)) * box.w;
    g.strokeStyle = css('--cyan');
    g.setLineDash([4, 3]);
    for (const v of [hst.mean - hst.std, hst.mean, hst.mean + hst.std]) {
      g.beginPath();
      g.moveTo(xOf(v) + 0.5, box.y);
      g.lineTo(xOf(v) + 0.5, box.y + box.h);
      g.stroke();
    }
    g.setLineDash([]);
    g.fillStyle = css('--dim');
    g.fillText(siFormat(hst.min, base, { digits: 5 }), box.x, box.y + box.h + 16);
    const right = siFormat(hst.max, base, { digits: 5 });
    g.fillText(right, box.x + box.w - g.measureText(right).width, box.y + box.h + 16);
    g.fillText(String(peak), 8, box.y + 10);
    g.fillText('0', 8, box.y + box.h);
    setText($('chartLegend'), `n=${hst.n} · x̄ ${siFormat(hst.mean, base, { digits: 6 })} · σ ${siFormat(hst.std, base, { digits: 3 })} · ${driftText}`);
  }

  drawAllan(g, box, times, values, base, driftText) {
    const tau0 = medianStep(times) || 1;
    const pts = allanDeviation(values, tau0).filter((p) => p.adev > 0);
    if (pts.length < 2) {
      g.fillStyle = css('--dim');
      g.fillText(this.t('needMoreData'), box.x + 12, box.y + 22);
      return;
    }
    const lx0 = Math.floor(Math.log10(pts[0].tau));
    const lx1 = Math.ceil(Math.log10(pts[pts.length - 1].tau)) || lx0 + 1;
    const ly = pts.map((p) => Math.log10(p.adev));
    const ly0 = Math.floor(Math.min(...ly));
    const ly1 = Math.max(ly0 + 1, Math.ceil(Math.max(...ly)));
    const xOf = (tau) => box.x + ((Math.log10(tau) - lx0) / Math.max(1, lx1 - lx0)) * box.w;
    const yOf = (a) => box.y + box.h - ((Math.log10(a) - ly0) / (ly1 - ly0)) * box.h;
    g.strokeStyle = css('--line-soft');
    g.fillStyle = css('--dim');
    g.beginPath();
    for (let e = lx0; e <= lx1; e++) {
      const x = Math.round(xOf(10 ** e)) + 0.5;
      g.moveTo(x, box.y);
      g.lineTo(x, box.y + box.h);
      const label = siFormat(10 ** e, 's', { digits: 2 });
      g.fillText(label, Math.min(x - 10, box.x + box.w - g.measureText(label).width), box.y + box.h + 16);
    }
    for (let e = ly0; e <= ly1; e++) {
      const y = Math.round(yOf(10 ** e)) + 0.5;
      g.moveTo(box.x, y);
      g.lineTo(box.x + box.w, y);
      g.fillText(siFormat(10 ** e, base, { digits: 2 }), 4, y + 4);
    }
    g.stroke();
    g.strokeStyle = css('--amber');
    g.lineWidth = 1.6;
    g.beginPath();
    pts.forEach((p, k) => (k ? g.lineTo(xOf(p.tau), yOf(p.adev)) : g.moveTo(xOf(p.tau), yOf(p.adev))));
    g.stroke();
    g.fillStyle = css('--amber');
    for (const p of pts) g.fillRect(xOf(p.tau) - 2, yOf(p.adev) - 2, 4, 4);
    g.lineWidth = 1;
    const best = pts.reduce((a, b) => (b.adev < a.adev ? b : a));
    setText($('chartLegend'), `σy(τ) · τ0 ${siFormat(tau0, 's', { digits: 3 })} · min ${siFormat(best.adev, base, { digits: 3 })} @ ${siFormat(best.tau, 's', { digits: 3 })} · ${driftText}`);
  }
}
