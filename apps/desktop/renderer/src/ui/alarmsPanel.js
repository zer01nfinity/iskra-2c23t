// Threshold alarms: limits in the side panel, a tag under the reading, a
// beep pattern and a system notification on every change of state.
import { $, setText } from './dom.js';
import { Alarm, parseSi } from '../alarms.js';

let audio = null;
export function beep(high) {
  try {
    audio ||= new AudioContext();
    const t0 = audio.currentTime;
    for (let i = 0; i < 3; i++) {
      const o = audio.createOscillator();
      const g = audio.createGain();
      o.frequency.value = high ? 1760 : 880;
      g.gain.setValueAtTime(0.0001, t0 + i * 0.18);
      g.gain.exponentialRampToValueAtTime(0.25, t0 + i * 0.18 + 0.01);
      g.gain.exponentialRampToValueAtTime(0.0001, t0 + i * 0.18 + 0.12);
      o.connect(g).connect(audio.destination);
      o.start(t0 + i * 0.18);
      o.stop(t0 + i * 0.18 + 0.13);
    }
  } catch {
    /* no audio device */
  }
}

export class AlarmsPanel {
  constructor({ t, toast, storage }) {
    this.t = t;
    this.toast = toast;
    this.alarm = new Alarm();
    this.storage = storage;
    const saved = (() => {
      try {
        return JSON.parse(storage?.getItem('alarm') || '{}');
      } catch {
        return {};
      }
    })();
    $('alarmLow').value = saved.low ?? '';
    $('alarmHigh').value = saved.high ?? '';
    $('alarmBase').value = saved.base ?? '';
    $('alarmSound').checked = saved.sound ?? true;
    $('alarmNotify').checked = saved.notify ?? true;
    for (const id of ['alarmOn', 'alarmLow', 'alarmHigh', 'alarmBase']) $(id).addEventListener('change', () => this.apply());
    for (const id of ['alarmSound', 'alarmNotify']) $(id).addEventListener('change', () => this.persist());
    this.apply(false);
  }

  persist() {
    try {
      this.storage?.setItem('alarm', JSON.stringify({
        low: $('alarmLow').value, high: $('alarmHigh').value, base: $('alarmBase').value,
        sound: $('alarmSound').checked, notify: $('alarmNotify').checked,
      }));
    } catch {
      /* storage blocked */
    }
  }

  apply(complain = true) {
    const parse = (id) => ($(id).value.trim() === '' ? null : parseSi($(id).value));
    const low = parse('alarmLow');
    const high = parse('alarmHigh');
    const bad = (low === null && $('alarmLow').value.trim()) || (high === null && $('alarmHigh').value.trim());
    if (bad && complain) this.toast(this.t('alarmBad'), { error: true });
    const enabled = $('alarmOn').checked && !bad && (low !== null || high !== null);
    this.alarm.configure({ enabled, low, high, base: $('alarmBase').value });
    if ($('alarmOn').checked && !enabled) $('alarmOn').checked = false;
    this.persist();
    this.render();
  }

  // sample: meter.sampleOf() result (null for no live number)
  update(sample) {
    const change = this.alarm.update(sample);
    if (!change) return;
    this.render();
    if (change === 'ok') return;
    const msg = `${this.t(change === 'high' ? 'alarmHighMsg' : 'alarmLowMsg')}: ${sample.raw} ${sample.unit}`;
    if ($('alarmSound').checked) beep(change === 'high');
    if ($('alarmNotify').checked && 'Notification' in window) {
      try {
        new Notification('OpenScope', { body: msg, silent: true });
      } catch {
        /* notifications blocked */
      }
    }
  }

  render() {
    const el = $('alarmState');
    const { enabled } = this.alarm.config;
    el.hidden = !enabled;
    if (!enabled) return;
    const s = this.alarm.state;
    el.className = `alarm-state${s === 'ok' ? ' ok' : ''}`;
    setText(el, this.t(s === 'high' ? 'alarmHighMsg' : s === 'low' ? 'alarmLowMsg' : 'alarmOkMsg'));
  }
}
