// Oscilloscope tab: live WAVE? captures, measurements, spectrum, the last
// Bode sweep, a pass/fail mask and exports (CSV, SPICE PWL, PNG).
import { $, css, fitCanvas, setText } from './dom.js';
import { measure } from '../scope/measure.js';
import { spectrum } from '../scope/fft.js';
import { MaskTester } from '../scope/mask.js';
import { toPwl } from '../scope/pwl.js';
import { siFormat } from '../units.js';
import { cmd } from '../protocol/commands.js';
import { fileStamp } from '../logger.js';

const ROWS = [
  ['m_vpp', (m) => m.vpp / 1000, 'V'],
  ['m_vrms', (m) => m.rms / 1000, 'V'],
  ['m_mean', (m) => m.mean / 1000, 'V'],
  ['m_min', (m) => m.min / 1000, 'V'],
  ['m_max', (m) => m.max / 1000, 'V'],
  ['m_freq', (m) => m.freqHz, 'Hz'],
  ['m_duty', (m) => m.duty, '%'],
];
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export class ScopeView {
  constructor({ session, t, toast, save }) {
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.save = save;
    this.mode = 'wave';
    this.wave = null;
    this.meas = [null, null];
    this.spec = [null, null];
    this.bode = null;
    this.live = false;
    this.visible = false;
    this.running = true;
    this.mask = new MaskTester();
    this.maskCh = 0;
    this.pending = false;

    $('scopeModeSeg').querySelectorAll('button').forEach((b) => b.addEventListener('click', () => this.setMode(b.dataset.smode)));
    for (const id of ['showCh1', 'showCh2']) $(id).addEventListener('change', () => this.request());
    $('scopeLiveBtn').addEventListener('click', () => this.setLive(!this.live));
    $('scopeGrabBtn').addEventListener('click', () => this.capture());
    $('scopeRunBtn').addEventListener('click', () => this.toggleRun());
    $('maskLearnBtn').addEventListener('click', () => this.learnMask());
    $('maskResetBtn').addEventListener('click', () => {
      this.mask.reset();
      this.renderMask();
      this.request();
    });
    $('maskCh').addEventListener('change', () => {
      this.mask.reset();
      this.renderMask();
    });
    $('waveCsvBtn').addEventListener('click', () => this.exportCsv());
    $('pwl1Btn').addEventListener('click', () => this.exportPwl(0));
    $('pwl2Btn').addEventListener('click', () => this.exportPwl(1));
    $('scopePngBtn').addEventListener('click', () => this.exportPng());
    $('bodeCsvBtn').addEventListener('click', () => this.exportBode());
    new ResizeObserver(() => this.request()).observe($('scopeCanvas').parentElement);
    this.buildTable();
  }

  buildTable() {
    const body = $('measTable').tBodies[0];
    body.replaceChildren();
    for (const [key] of ROWS) {
      const tr = document.createElement('tr');
      for (let i = 0; i < 3; i++) tr.appendChild(document.createElement('td'));
      tr.cells[0].dataset.key = key;
      body.appendChild(tr);
    }
    this.renderTable();
  }

  show(visible) {
    this.visible = visible;
    if (visible) {
      this.request();
      if (this.mode === 'bode') this.fetchBode();
      else if (this.session.state === 'on') this.setLive(true);
    } else {
      this.setLive(false);
    }
  }

  setMode(mode) {
    this.mode = mode;
    $('scopeModeSeg').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.smode === mode));
    if (mode === 'bode') this.fetchBode();
    this.request();
  }

  setLive(on) {
    this.live = on && this.session.state === 'on';
    $('scopeLiveBtn').classList.toggle('on', this.live);
    if (this.live && !this.loop) this.loop = this.liveLoop().finally(() => (this.loop = null));
  }

  // Keeps capturing while the tab is open; the meter needs a moment to show
  // its first frame after switching to the oscilloscope.
  async liveLoop() {
    let misses = 0;
    while (this.live && this.visible && this.session.state === 'on') {
      const res = await this.capture(true);
      if (res === true) {
        misses = 0;
        await sleep(120);
      } else if (res === 'noframe' && ++misses < 12) {
        await sleep(300);
      } else {
        if (res === 'noframe') this.toast(this.t('needScope'), { error: true });
        break;
      }
    }
    this.setLive(false);
  }

  // true, 'noframe' (not on the scope screen yet) or false (other error).
  async capture(quiet = false) {
    try {
      this.setWave(await this.session.wave());
      return true;
    } catch (e) {
      const noframe = /no captured frame/.test(e.message);
      if (!quiet) this.toast(noframe ? this.t('needScope') : `${this.t('err')}: ${e.message}`, { error: true });
      else if (!noframe) this.toast(`${this.t('err')}: ${e.message}`, { error: true });
      return noframe ? 'noframe' : false;
    }
  }

  async toggleRun() {
    try {
      await this.session.send(cmd.scopeRun(!this.running));
      this.running = !this.running;
      setText($('scopeRunBtn'), this.running ? this.t('run') : this.t('stopScope'));
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  setWave(w) {
    this.wave = w;
    const chans = [w.ch1, w.ch2];
    this.meas = chans.map((c) => measure(c, w.sampleNs));
    this.spec = this.mode === 'fft' ? chans.map((c) => spectrum(c, w.sampleNs)) : [null, null];
    this.mask.check(chans[this.maskCh]);
    this.renderTable();
    this.renderMask();
    this.request();
  }

  async fetchBode() {
    if (this.session.state !== 'on') return;
    try {
      this.bode = await this.session.bode();
      this.request();
    } catch (e) {
      this.bode = null;
      this.toast(/no Bode/i.test(e.message) ? this.t('noBode') : `${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  learnMask() {
    if (!this.wave) {
      this.toast(this.t('noWave'), { error: true });
      return;
    }
    this.maskCh = +$('maskCh').value;
    const tol = Math.max(1, parseFloat($('maskTol').value) || 100);
    this.mask.learn([this.wave.ch1, this.wave.ch2][this.maskCh], { tolMv: tol, slack: 3 });
    this.toast(this.t('maskLearned'));
    this.renderMask();
    this.request();
  }

  renderMask() {
    setText($('maskPass'), String(this.mask.passed));
    setText($('maskFail'), String(this.mask.failed));
    const badge = $('maskBadge');
    const last = this.mask.last;
    badge.className = `mask-badge${last ? (last.pass ? ' pass' : ' fail') : ''}`;
    setText(badge, last ? this.t(last.pass ? 'pass' : 'fail') : '');
  }

  renderTable() {
    for (const tr of $('measTable').tBodies[0].rows) {
      const key = tr.cells[0].dataset.key;
      const [, get, unit] = ROWS.find((r) => r[0] === key);
      setText(tr.cells[0], this.t(key));
      for (let ch = 0; ch < 2; ch++) {
        const m = this.meas[ch];
        const v = m ? get(m) : null;
        const text = v === null || v === undefined || !Number.isFinite(v) ? '—'
          : unit === '%' ? `${v.toFixed(1)} %` : siFormat(v, unit, { digits: 4 });
        setText(tr.cells[ch + 1], text);
      }
    }
  }

  request() {
    if (this.pending || !this.visible) return;
    this.pending = true;
    requestAnimationFrame(() => {
      this.pending = false;
      this.draw();
    });
  }

  theme() {
    return {
      grid: css('--line-soft'), frame: css('--line'), label: css('--dim'),
      ch: [css('--amber'), css('--cyan')], mask: 'rgba(61,220,132,0.14)', maskEdge: 'rgba(61,220,132,0.5)', bad: css('--red'),
    };
  }

  draw() {
    const { g, w, h } = fitCanvas($('scopeCanvas'));
    if (!w || !h) return;
    const th = this.theme();
    g.clearRect(0, 0, w, h);
    const box = { x: 46, y: 10, w: w - 56, h: h - 34 };
    g.strokeStyle = th.frame;
    g.strokeRect(box.x + 0.5, box.y + 0.5, box.w, box.h);
    g.font = '11px "PT Mono", monospace';
    g.fillStyle = th.label;
    if (this.mode === 'bode') return this.drawBode(g, box, th);
    if (!this.wave) {
      g.fillText(this.t('noWave'), box.x + 12, box.y + 22);
      return undefined;
    }
    return this.mode === 'fft' ? this.drawSpectrum(g, box, th) : this.drawWave(g, box, th);
  }

  grid(g, box, th, nx, ny) {
    g.strokeStyle = th.grid;
    g.beginPath();
    for (let i = 1; i < nx; i++) {
      const x = Math.round(box.x + (box.w * i) / nx) + 0.5;
      g.moveTo(x, box.y);
      g.lineTo(x, box.y + box.h);
    }
    for (let i = 1; i < ny; i++) {
      const y = Math.round(box.y + (box.h * i) / ny) + 0.5;
      g.moveTo(box.x, y);
      g.lineTo(box.x + box.w, y);
    }
    g.stroke();
  }

  drawWave(g, box, th) {
    const wv = this.wave;
    const n = wv.ch1.length;
    this.grid(g, box, th, 12, 8);
    const show = [$('showCh1').checked, $('showCh2').checked];
    // Each channel at its own V/div from the capture, 8 divisions tall.
    const scale = [0, 1].map((ch) => {
      const vdiv = wv.vdivMv[ch] || Math.max(1, (this.meas[ch]?.vpp || 1000) / 6);
      return vdiv;
    });
    const yOf = (ch, mv) => box.y + box.h / 2 - (mv / (scale[ch] * 8)) * box.h;
    const xOf = (i) => box.x + (i / (n - 1)) * box.w;
    g.save();
    g.beginPath();
    g.rect(box.x, box.y, box.w, box.h);
    g.clip();
    if (this.mask.mask && show[this.maskCh]) {
      const { lo, hi } = this.mask.mask;
      g.fillStyle = th.mask;
      g.beginPath();
      for (let i = 0; i < n; i++) g.lineTo(xOf(i), yOf(this.maskCh, hi[i]));
      for (let i = n - 1; i >= 0; i--) g.lineTo(xOf(i), yOf(this.maskCh, lo[i]));
      g.fill();
    }
    for (let ch = 0; ch < 2; ch++) {
      if (!show[ch]) continue;
      const data = ch ? wv.ch2 : wv.ch1;
      g.strokeStyle = th.ch[ch];
      g.lineWidth = 1.4;
      g.beginPath();
      // min/max per pixel column keeps narrow spikes visible
      const cols = Math.max(1, Math.floor(box.w));
      for (let c = 0; c < cols; c++) {
        const a = Math.floor((c / cols) * n);
        const b = Math.max(a + 1, Math.floor(((c + 1) / cols) * n));
        let lo = Infinity;
        let hi = -Infinity;
        for (let i = a; i < b && i < n; i++) {
          lo = Math.min(lo, data[i]);
          hi = Math.max(hi, data[i]);
        }
        const x = box.x + c + 0.5;
        if (c === 0) g.moveTo(x, yOf(ch, data[0]));
        g.lineTo(x, yOf(ch, hi));
        g.lineTo(x, yOf(ch, lo));
      }
      g.stroke();
    }
    if (this.mask.last && !this.mask.last.pass && this.mask.last.first >= 0) {
      g.strokeStyle = th.bad;
      g.setLineDash([4, 3]);
      const x = xOf(this.mask.last.first);
      g.beginPath();
      g.moveTo(x, box.y);
      g.lineTo(x, box.y + box.h);
      g.stroke();
      g.setLineDash([]);
    }
    g.restore();
    g.fillStyle = th.label;
    const tdiv = (n * wv.sampleNs) / 12 / 1e9;
    g.fillText(`${siFormat(tdiv, 's', { digits: 3 })}/div`, box.x, box.y + box.h + 16);
    for (let ch = 0; ch < 2; ch++) {
      if (!show[ch]) continue;
      g.fillStyle = th.ch[ch];
      g.fillText(`CH${ch + 1} ${siFormat(scale[ch] / 1000, 'V', { digits: 3 })}/div`, box.x + 140 + ch * 150, box.y + box.h + 16);
    }
    setText($('scopeInfo'), `${n} × ${siFormat(wv.sampleNs / 1e9, 's', { digits: 3 })}`);
  }

  drawSpectrum(g, box, th) {
    const wv = this.wave;
    if (!this.spec[0] && !this.spec[1]) this.spec = [wv.ch1, wv.ch2].map((c) => spectrum(c, wv.sampleNs));
    const top = 20;
    const bottom = -100;
    this.grid(g, box, th, 10, 6);
    const show = [$('showCh1').checked, $('showCh2').checked];
    const sp0 = this.spec[0] || this.spec[1];
    const nyq = sp0 ? sp0.binHz * sp0.db.length : 1;
    const peaks = [];
    for (let ch = 0; ch < 2; ch++) {
      const sp = this.spec[ch];
      if (!show[ch] || !sp) continue;
      g.strokeStyle = th.ch[ch];
      g.lineWidth = 1.2;
      g.beginPath();
      for (let k = 0; k < sp.db.length; k++) {
        const x = box.x + (k / sp.db.length) * box.w;
        const y = box.y + ((top - Math.max(bottom, Math.min(top, sp.db[k]))) / (top - bottom)) * box.h;
        if (k === 0) g.moveTo(x, y);
        else g.lineTo(x, y);
      }
      g.stroke();
      peaks.push(`CH${ch + 1} ${siFormat(sp.peak.hz, 'Hz', { digits: 4 })} ${sp.peak.db.toFixed(1)} dBV`);
    }
    g.fillStyle = th.label;
    for (let i = 0; i <= 6; i++) g.fillText(`${top - (i * (top - bottom)) / 6}`, 6, box.y + (box.h * i) / 6 + 4);
    g.fillText(`0 … ${siFormat(nyq, 'Hz', { digits: 3 })}   dBV`, box.x, box.y + box.h + 16);
    setText($('scopeInfo'), peaks.join('   '));
  }

  drawBode(g, box, th) {
    const pts = this.bode?.points || [];
    if (!pts.length) {
      g.fillText(this.t('noBode'), box.x + 12, box.y + 22);
      return;
    }
    const f0 = Math.log10(pts[0].hz);
    const f1 = Math.log10(pts[pts.length - 1].hz);
    const xOf = (hz) => box.x + ((Math.log10(hz) - f0) / Math.max(1e-9, f1 - f0)) * box.w;
    const half = box.h / 2;
    this.grid(g, box, th, Math.max(1, Math.round(f1 - f0)), 8);
    const plot = (get, lo, hi, y0, color) => {
      g.strokeStyle = color;
      g.lineWidth = 1.6;
      g.beginPath();
      pts.forEach((p, i) => {
        const y = y0 + ((hi - Math.max(lo, Math.min(hi, get(p)))) / (hi - lo)) * half;
        if (i === 0) g.moveTo(xOf(p.hz), y);
        else g.lineTo(xOf(p.hz), y);
      });
      g.stroke();
    };
    plot((p) => p.db, -60, 20, box.y, th.ch[1]);
    plot((p) => p.deg, -180, 180, box.y + half, th.ch[0]);
    g.fillStyle = th.ch[1];
    g.fillText('+20 dB', 4, box.y + 10);
    g.fillText('-60 dB', 4, box.y + half - 2);
    g.fillStyle = th.ch[0];
    g.fillText('+180°', 4, box.y + half + 12);
    g.fillText('-180°', 4, box.y + box.h - 2);
    g.fillStyle = th.label;
    g.fillText(`${siFormat(pts[0].hz, 'Hz', { digits: 3 })} … ${siFormat(pts[pts.length - 1].hz, 'Hz', { digits: 3 })}`, box.x, box.y + box.h + 16);
    // -3 dB point relative to the first point
    const ref = pts[0].db;
    const corner = pts.find((p) => p.db <= ref - 3);
    setText($('scopeInfo'), corner ? `−3 dB ≈ ${siFormat(corner.hz, 'Hz', { digits: 3 })}` : `${pts.length} pts`);
  }

  // ---- exports
  async exportCsv() {
    if (!this.wave) return this.toast(this.t('noWave'), { error: true });
    const p = await this.save(`openscope-wave-${fileStamp()}.csv`, this.wave.csv, [{ name: 'CSV', extensions: ['csv'] }]);
    if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    return p;
  }

  async exportPwl(ch) {
    if (!this.wave) return this.toast(this.t('noWave'), { error: true });
    const text = toPwl(ch ? this.wave.ch2 : this.wave.ch1, this.wave.sampleNs);
    const p = await this.save(`openscope-ch${ch + 1}-${fileStamp()}.pwl`, text, [{ name: 'PWL', extensions: ['pwl', 'txt'] }]);
    if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    return p;
  }

  async exportPng() {
    const blob = await new Promise((r) => $('scopeCanvas').toBlob(r, 'image/png'));
    if (!blob) return null;
    const p = await this.save(`openscope-plot-${fileStamp()}.png`, new Uint8Array(await blob.arrayBuffer()), [{ name: 'PNG', extensions: ['png'] }]);
    if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    return p;
  }

  async exportBode() {
    await this.fetchBode();
    if (!this.bode) return null;
    const p = await this.save(`openscope-bode-${fileStamp()}.csv`, this.bode.csv, [{ name: 'CSV', extensions: ['csv'] }]);
    if (p) this.toast(`${this.t('shotSaved')}: ${p}`);
    return p;
  }
}
