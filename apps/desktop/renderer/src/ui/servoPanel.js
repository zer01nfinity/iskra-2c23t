// Generator tab: servo tester. A square wave whose pulse follows the slider
// (0.5..2.5 ms), with an optional back-and-forth sweep.
import { $, el, setText } from './dom.js';
import { cmd } from '../protocol/commands.js';
import { servoSettings, sweepPulse } from '../servo.js';

export class ServoPanel {
  // gen: the GenView (its run() sends commands and refreshes the state)
  constructor({ gen, t, toast }) {
    this.gen = gen;
    this.t = t;
    this.toast = toast;
    this.applied = null;   // {freqHz, duty} last sent
    this.busy = false;
    this.again = false;
    this.sweepTimer = null;
    $('servoOn').addEventListener('change', () => this.enable($('servoOn').checked));
    $('servoPulse').addEventListener('input', () => this.changed());
    document.querySelectorAll('[data-servo]').forEach((b) => b.addEventListener('click', () => {
      this.stopSweep();
      $('servoPulse').value = b.dataset.servo;
      this.changed();
    }));
    $('servoSweepBtn').addEventListener('click', () => (this.sweepTimer ? this.stopSweep() : this.startSweep()));
    this.render();
  }

  get pulseMs() {
    return +$('servoPulse').value;
  }

  render() {
    const s = servoSettings(this.pulseMs);
    setText($('servoOut'), `${this.pulseMs.toFixed(2)} ms`);
    $('servoInfo').replaceChildren(
      ...[
        [this.t('frameRate'), `${s.freqHz} Hz`],
        [this.t('duty'), `${s.duty} %`],
        [this.t('pulse'), `${(s.pulseMs * 1000).toFixed(0)} µs (±${s.errorUs.toFixed(0)} µs)`],
      ].flatMap(([k, v]) => [el('span', { class: 'k', textContent: k }), el('span', { class: 'v', textContent: v })]),
    );
    $('servoSweepBtn').classList.toggle('on', !!this.sweepTimer);
  }

  async enable(on) {
    if (!on) {
      this.stopSweep();
      this.applied = null;
      await this.gen.run([cmd.genOut(false)]);
      return;
    }
    const s = servoSettings(this.pulseMs);
    const ok = await this.gen.run([cmd.genWave('SQUARE'), cmd.genAmp(3.3), cmd.genFreq(s.freqHz), cmd.genDuty(s.duty), cmd.genOut(true)]);
    if (ok) this.applied = { freqHz: s.freqHz, duty: s.duty };
    else $('servoOn').checked = false;
  }

  // Slider moves: send only what changed, one exchange at a time.
  async changed() {
    this.render();
    if (!$('servoOn').checked) return;
    if (this.busy) {
      this.again = true;
      return;
    }
    this.busy = true;
    try {
      do {
        this.again = false;
        const s = servoSettings(this.pulseMs);
        const list = [];
        if (this.applied?.freqHz !== s.freqHz) list.push(cmd.genFreq(s.freqHz));
        if (this.applied?.duty !== s.duty) list.push(cmd.genDuty(s.duty));
        if (list.length) {
          for (const c of list) await this.gen.session.send(c);
          this.applied = { freqHz: s.freqHz, duty: s.duty };
        }
      } while (this.again);
    } catch (e) {
      this.toast(`${this.t('err')}: ${e.message}`, { error: true });
    } finally {
      this.busy = false;
    }
  }

  startSweep() {
    if (!$('servoOn').checked) {
      $('servoOn').checked = true;
      this.enable(true);
    }
    const t0 = Date.now();
    this.sweepTimer = setInterval(() => {
      $('servoPulse').value = sweepPulse((Date.now() - t0) / 1000).toFixed(2);
      this.changed();
    }, 100);
    this.render();
  }

  stopSweep() {
    clearInterval(this.sweepTimer);
    this.sweepTimer = null;
    this.render();
  }
}
