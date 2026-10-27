// Tests tab: battery discharge test (mAh / Wh) from the reading stream,
// stopping at the cut-off voltage with a sound and a notification.
import { $, css, el, fitCanvas, setText } from './dom.js';
import { BatteryTest, batteryCsv, hms } from '../battery.js';
import { fileStamp } from '../logger.js';
import { siFormat } from '../units.js';

const num = (id) => parseFloat(String($(id).value).replace(',', '.'));

export class BatteryPanel {
  constructor({ t, toast, save, beep = null }) {
    this.t = t;
    this.toast = toast;
    this.save = save;
    this.beep = beep;
    this.test = new BatteryTest();
    $('batMode').addEventListener('change', () => this.syncFields());
    $('batStartBtn').addEventListener('click', () => this.start());
    $('batStopBtn').addEventListener('click', () => {
      this.test.stop();
      this.render();
    });
    $('batCsvBtn').addEventListener('click', () => this.exportCsv());
    new ResizeObserver(() => this.draw()).observe($('batCanvas'));
    setInterval(() => this.test.active && this.render(), 1000);
    this.syncFields();
    this.render();
  }

  syncFields() {
    const mode = $('batMode').value;
    document.querySelectorAll('[data-bat]').forEach((x) => {
      x.hidden = x.dataset.bat !== mode;
    });
  }

  start() {
    const mode = $('batMode').value;
    const config = { mode, loadOhm: num('batR'), nominalV: num('batNomV'), cutoffV: num('batCut') };
    if (mode === 'load' && !(config.loadOhm > 0)) return this.toast(`${this.t('err')}: ${this.t('loadOhm')}`, { error: true });
    if (mode === 'current' && !(config.nominalV > 0)) return this.toast(`${this.t('err')}: ${this.t('nominalV')}`, { error: true });
    this.test.configure(config);
    this.test.begin(Date.now());
    this.render();
    return undefined;
  }

  onSample(sample) {
    if (!this.test.active) return;
    if (this.test.add(sample) === 'cutoff') {
      const msg = `${this.t('batCutoff')}: ${this.test.mAh.toFixed(0)} mAh · ${this.test.wh.toFixed(2)} Wh`;
      this.toast(msg);
      this.beep?.();
      try {
        if (Notification.permission === 'granted') new Notification('OpenScope', { body: msg });
        else if (Notification.permission !== 'denied') Notification.requestPermission();
      } catch {
        /* notifications unavailable */
      }
    }
    this.render();
  }

  render() {
    const tst = this.test;
    const t = this.t;
    const now = Date.now();
    const last = tst.last;
    setText($('batState'), tst.active ? t('running') : tst.done === 'cutoff' ? t('batCutoff') : tst.done ? t('stopped') : '');
    $('batInfo').replaceChildren(...[
      [t('elapsed'), hms(tst.elapsedS(now))],
      [t('charge'), `${tst.mAh.toFixed(1)} mAh`],
      [t('energyWh'), `${tst.wh.toFixed(3)} Wh`],
      [t('voltage'), last ? siFormat(last.volts, 'V', { digits: 4 }) : '—'],
      [t('current'), last ? siFormat(last.amps, 'A', { digits: 4 }) : '—'],
      ...(tst.skipped ? [[t('skipped'), String(tst.skipped)]] : []),
    ].flatMap(([k, v]) => [el('span', { class: 'k', textContent: k }), el('span', { class: 'v', textContent: v })]));
    $('batStartBtn').disabled = tst.active;
    $('batStopBtn').disabled = !tst.active;
    for (const id of ['batMode', 'batR', 'batNomV', 'batCut']) $(id).disabled = tst.active;
    this.draw();
  }

  // Voltage (load mode) or current over time.
  draw() {
    const { g, w, h } = fitCanvas($('batCanvas'));
    if (!w || !h) return;
    g.clearRect(0, 0, w, h);
    g.strokeStyle = css('--line-soft');
    g.strokeRect(0.5, 0.5, w - 1, h - 1);
    const rows = this.test.rows;
    if (rows.length < 2) return;
    const key = this.test.config.mode === 'load' ? 'volts' : 'amps';
    let lo = Infinity;
    let hi = -Infinity;
    for (const r of rows) {
      lo = Math.min(lo, r[key]);
      hi = Math.max(hi, r[key]);
    }
    if (hi - lo < 1e-9) hi = lo + 1e-3;
    const t0 = rows[0].t;
    const span = Math.max(1, rows[rows.length - 1].t - t0);
    g.strokeStyle = css('--orange');
    g.lineWidth = 1.4;
    g.beginPath();
    const step = Math.max(1, Math.floor(rows.length / w));
    for (let k = 0; k < rows.length; k += step) {
      const x = 2 + ((rows[k].t - t0) / span) * (w - 4);
      const y = h - 4 - ((rows[k][key] - lo) / (hi - lo)) * (h - 8);
      if (k === 0) g.moveTo(x, y);
      else g.lineTo(x, y);
    }
    g.stroke();
    g.fillStyle = css('--dim');
    g.font = '10px "PT Mono", monospace';
    const unit = key === 'volts' ? 'V' : 'A';
    g.fillText(siFormat(hi, unit, { digits: 4 }), 4, 11);
    g.fillText(siFormat(lo, unit, { digits: 4 }), 4, h - 4);
  }

  async exportCsv() {
    if (!this.test.rows.length) return this.toast(this.t('noData'), { error: true });
    const p = await this.save(`openscope-battery-${fileStamp()}.csv`, batteryCsv(this.test), [{ name: 'CSV', extensions: ['csv'] }]);
    if (p) this.toast(`${this.t('exported')}: ${p}`);
    return p;
  }
}
