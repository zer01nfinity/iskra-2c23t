// The big value panel.
import { $, setText } from './dom.js';

export function renderReadout(desc, reading, rate, t) {
  setText($('modeName'), desc ? desc.title : '—');
  const flags = $('flags');
  flags.replaceChildren();
  const f = reading?.flags || {};
  for (const [on, cls, key] of [[f.hold, 'hold', 'hold'], [f.rel, 'rel', 'rel'], [f.lock, 'lock', 'lock']]) {
    if (!on) continue;
    const s = document.createElement('span');
    s.className = `tag ${cls}`;
    s.textContent = t(key);
    flags.appendChild(s);
  }
  setText($('rangeText'), f.lock ? t('lockedRange') : t('autoRange'));

  const value = $('value');
  const text = desc ? desc.text : '----';
  setText(value, text);
  value.className = `value${text.length > 7 ? ' small' : ''}${desc?.tone ? ` ${desc.tone}` : ''}`;
  setText($('unit'), desc ? desc.unit : '');

  let aux = '';
  if (desc?.aux) {
    aux = desc.aux.key === 'db'
      ? `${desc.aux.args.dbv.toFixed(2)} dBV   ${desc.aux.args.dbu.toFixed(2)} dBu`
      : t(desc.aux.key);
  }
  setText($('aux'), aux);

  const alert = $('alert');
  alert.hidden = !desc?.alert;
  if (desc?.alert) {
    setText(alert, t(desc.alert.key));
    alert.className = `alert ${desc.alert.level === 'warn' ? 'warn' : ''}`;
    alert.style.cursor = desc.alert.key === 'notDmm' ? 'pointer' : 'default';
  }
  setText($('rate'), rate.toFixed(1));
}

// Readings per second over the last few seconds.
export class RateMeter {
  constructor(windowMs = 3000) {
    this.windowMs = windowMs;
    this.times = [];
  }

  tick(now) {
    this.times.push(now);
    while (this.times.length && now - this.times[0] > this.windowMs) this.times.shift();
  }

  reset() {
    this.times = [];
  }

  get rate() {
    const n = this.times.length;
    return n > 1 ? (n - 1) / ((this.times[n - 1] - this.times[0]) / 1000) : 0;
  }
}
