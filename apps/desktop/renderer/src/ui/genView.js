// Generator tab: waveform, frequency, amplitude and duty, applied together;
// the output switch; a few presets.
import { $, el, setText } from './dom.js';
import { WAVES, cmd } from '../protocol/commands.js';
import { siFormat } from '../units.js';

const PRESETS = [
  ['1 kHz SINE 1 Vpp', { wave: 'SINE', freqHz: 1000, ampVolts: 1.0 }],
  ['50 Hz SINE', { wave: 'SINE', freqHz: 50, ampVolts: 3.3 }],
  ['10 kHz SQUARE', { wave: 'SQUARE', freqHz: 10000, ampVolts: 3.3, dutyPercent: 50 }],
  ['PWM 25 kHz 30 %', { wave: 'SQUARE', freqHz: 25000, ampVolts: 3.3, dutyPercent: 30 }],
  ['SERVO 1.5 ms (50 Hz 7 %)', { wave: 'SQUARE', freqHz: 50, ampVolts: 3.3, dutyPercent: 7 }],
  ['1 MHz SINE', { wave: 'SINE', freqHz: 1e6, ampVolts: 1.0 }],
  ['NOISE', { wave: 'NOISE', ampVolts: 1.0 }],
];

export class GenView {
  constructor({ session, t, toast }) {
    this.session = session;
    this.t = t;
    this.toast = toast;
    this.state = null;
    this.wave = 'SINE';
    const grid = $('waveGrid');
    for (const w of WAVES) {
      grid.appendChild(el('button', { textContent: w, dataset: { wave: w }, onclick: () => this.pickWave(w) }));
    }
    for (const [name, p] of PRESETS) {
      $('genPresets').appendChild(el('button', { textContent: name, onclick: () => this.preset(p) }));
    }
    $('genAmp').addEventListener('input', () => setText($('genAmpOut'), (+$('genAmp').value).toFixed(1)));
    $('genDuty').addEventListener('input', () => setText($('genDutyOut'), $('genDuty').value));
    $('genApplyBtn').addEventListener('click', () => this.apply());
    $('genOutBtn').addEventListener('click', () => this.setOutput(!this.state?.output));
  }

  pickWave(w) {
    this.wave = w;
    $('waveGrid').querySelectorAll('button').forEach((b) => b.classList.toggle('on', b.dataset.wave === w));
    $('genDuty').disabled = w !== 'SQUARE';
  }

  fill(g) {
    this.state = g;
    this.pickWave(g.wave);
    const unit = g.freqHz >= 1e6 ? 1e6 : g.freqHz >= 1e3 ? 1e3 : 1;
    $('genFreqUnit').value = String(unit);
    $('genFreq').value = String(+(g.freqHz / unit).toPrecision(7));
    $('genAmp').value = String(g.ampVolts);
    setText($('genAmpOut'), g.ampVolts.toFixed(1));
    $('genDuty').value = String(g.dutyPercent);
    setText($('genDutyOut'), String(g.dutyPercent));
    this.renderOut();
  }

  renderOut() {
    const on = !!this.state?.output;
    $('genOutBtn').classList.toggle('on', on);
    setText($('genOutText'), this.t(on ? 'outputOn' : 'outputOff'));
    const g = this.state;
    setText($('genState'), g ? `${g.wave} · ${siFormat(g.freqHz, 'Hz', { digits: 6 })} · ${g.ampVolts.toFixed(1)} Vpp${g.sweep ? ' · SWEEP' : ''}${g.fm ? ' · FM' : ''}` : '');
  }

  async refresh() {
    if (this.session.state !== 'on') return;
    try {
      this.fill(await this.session.gen());
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    }
  }

  async run(commands) {
    try {
      for (const c of commands) await this.session.send(c);
      await this.refresh();
      return true;
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
      await this.refresh();
      return false;
    }
  }

  async apply() {
    const hz = parseFloat(String($('genFreq').value).replace(',', '.')) * +$('genFreqUnit').value;
    if (!Number.isFinite(hz) || hz <= 0) {
      this.toast(`${this.t('err')}: ${this.t('frequency')}`, { error: true });
      return;
    }
    const list = [cmd.genWave(this.wave), cmd.genFreq(hz), cmd.genAmp(+$('genAmp').value)];
    if (this.wave === 'SQUARE') list.push(cmd.genDuty(+$('genDuty').value));
    if (await this.run(list)) this.toast(this.t('genApplied'));
  }

  async preset(p) {
    const list = [cmd.genWave(p.wave)];
    if (p.freqHz) list.push(cmd.genFreq(p.freqHz));
    if (p.ampVolts) list.push(cmd.genAmp(p.ampVolts));
    if (p.dutyPercent) list.push(cmd.genDuty(p.dutyPercent));
    await this.run(list);
  }

  setOutput(on) {
    return this.run([cmd.genOut(on)]);
  }
}
