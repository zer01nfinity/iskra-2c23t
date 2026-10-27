// Generator tab: arbitrary waveform from an LTspice PWL or CSV file,
// resampled, previewed and uploaded to the generator (firmware u9).
import { $, css, el, fitCanvas, setText } from './dom.js';
import { cmd } from '../protocol/commands.js';
import { fromCsv, fromPwl, periodOf, resample, toArbBytes } from '../scope/pwl.js';
import { siFormat } from '../units.js';

export class ArbPanel {
  constructor({ gen, session, t, toast }) {
    this.gen = gen;
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.source = null;   // {name, points}
    this.arb = null;      // {bytes, min, max, vpp}
    this.status = '';     // upload progress / result
    $('arbPickBtn').addEventListener('click', () => $('arbFile').click());
    $('arbFile').addEventListener('change', () => this.load());
    $('arbPoints').addEventListener('change', () => this.prepare());
    $('arbUploadBtn').addEventListener('click', () => this.upload());
    new ResizeObserver(() => this.draw()).observe($('arbCanvas'));
    this.render();
  }

  async load() {
    const file = $('arbFile').files[0];
    $('arbFile').value = '';
    if (!file) return;
    try {
      if (file.size > 16 * 1024 * 1024) throw new Error('file too large');
      const text = await file.text();
      const csv = /\.csv$/i.test(file.name) || (!/pwl/i.test(text) && /[,;\t]/.test(text.split('\n').find((l) => l.trim() && !/^[#*]/.test(l)) || ''));
      this.source = { name: file.name, points: csv ? fromCsv(text) : fromPwl(text) };
      this.prepare();
    } catch (e) {
      this.source = null;
      this.arb = null;
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
      this.render();
    }
  }

  prepare() {
    if (!this.source) return;
    this.arb = toArbBytes(resample(this.source.points, +$('arbPoints').value));
    this.render();
  }

  render() {
    const t = this.t;
    const src = this.source;
    const period = src ? periodOf(src.points) : null;
    const rows = src ? [
      [t('k_file'), src.name],
      [t('sourcePoints'), String(src.points.length)],
      [t('period'), period ? `${siFormat(period, 's', { digits: 4 })} → ${siFormat(1 / period, 'Hz', { digits: 4 })}` : '—'],
      [t('swing'), this.arb ? `${siFormat(this.arb.min, 'V', { digits: 3 })} … ${siFormat(this.arb.max, 'V', { digits: 3 })}` : '—'],
    ] : [];
    $('arbInfo').replaceChildren(...rows.flatMap(([k, v]) => [el('span', { class: 'k', textContent: k }), el('span', { class: 'v', textContent: v })]));
    const u9 = this.session.caps.u9;
    $('arbUploadBtn').disabled = !this.arb || this.session.state !== 'on' || !u9;
    setText($('arbState'), this.session.state === 'on' && !u9 ? t('needU9') : this.status);
    this.draw();
  }

  draw() {
    const canvas = $('arbCanvas');
    const { g, w, h } = fitCanvas(canvas);
    if (!w || !h) return;
    g.clearRect(0, 0, w, h);
    g.strokeStyle = css('--line-soft');
    g.strokeRect(0.5, 0.5, w - 1, h - 1);
    g.beginPath();
    g.moveTo(0, h / 2 + 0.5);
    g.lineTo(w, h / 2 + 0.5);
    g.stroke();
    if (!this.arb) {
      g.fillStyle = css('--dim');
      g.font = '11px "PT Mono", monospace';
      g.fillText(this.t('arbEmpty'), 8, h / 2 - 6);
      return;
    }
    const b = this.arb.bytes;
    g.strokeStyle = css('--violet');
    g.lineWidth = 1.4;
    g.beginPath();
    for (let k = 0; k < b.length; k++) {
      const x = (k / (b.length - 1)) * (w - 4) + 2;
      const y = h - 4 - (b[k] / 255) * (h - 8);
      if (k === 0) g.moveTo(x, y);
      else g.lineTo(x, y);
    }
    g.stroke();
  }

  async upload() {
    if (!this.arb) return;
    const t = this.t;
    $('arbUploadBtn').disabled = true;
    try {
      const saved = await this.session.uploadArb(this.arb.bytes, {
        save: $('arbSaveDrive').checked,
        onProgress: (f) => {
          this.status = `↑ ${Math.round(f * 100)} %`;
          setText($('arbState'), this.status);
        },
      });
      const extra = [];
      const period = periodOf(this.source.points);
      if ($('arbSetFreq').checked && period) extra.push(cmd.genFreq(Math.max(1, Math.round(1 / period))));
      if (this.arb.vpp > 0) extra.push(cmd.genAmp(Math.max(0.1, Math.min(3.3, this.arb.vpp))));
      await this.gen.run(extra);
      this.status = saved ? `✓ ${saved}` : '✓';
      this.toast(saved ? `${t('arbUploaded')} · ${saved}` : t('arbUploaded'));
    } catch (e) {
      this.status = '';
      this.toast(`${t('err')}: ${e.message}`, { error: true });
    }
    this.render();
  }
}
