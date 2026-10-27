// Threshold alarms on the multimeter reading: low / high limits in base units
// (V, A, Ω, F, °C) with hysteresis, so a value sitting on a limit does not
// toggle on every reading. Pure: returns events, the view plays sounds.

export class Alarm {
  constructor() {
    this.config = { enabled: false, low: null, high: null, hysteresisPct: 1, base: '' };
    this.state = 'ok';   // ok | low | high
  }

  configure(patch) {
    this.config = { ...this.config, ...patch };
    this.state = 'ok';
  }

  // sample: {v, base} from meter.sampleOf(). Returns 'low' | 'high' | 'ok'
  // when the state changes, else null.
  update(sample) {
    const c = this.config;
    if (!c.enabled || !sample || (c.base && sample.base !== c.base)) {
      return this.set('ok');
    }
    const span = Math.max(Math.abs(c.low ?? 0), Math.abs(c.high ?? 0), 1e-12);
    const h = (span * c.hysteresisPct) / 100;
    const v = sample.v;
    if (this.state === 'high') {
      if (c.high === null || v < c.high - h) return this.set(c.low !== null && v < c.low ? 'low' : 'ok');
      return null;
    }
    if (this.state === 'low') {
      if (c.low === null || v > c.low + h) return this.set(c.high !== null && v > c.high ? 'high' : 'ok');
      return null;
    }
    if (c.high !== null && v > c.high) return this.set('high');
    if (c.low !== null && v < c.low) return this.set('low');
    return null;
  }

  set(state) {
    if (state === this.state) return null;
    this.state = state;
    return state;
  }
}

// "4.7k", "10m", "1.5", "2M" -> number (SI prefixes, µ/u for micro).
export function parseSi(text) {
  const m = /^\s*(-?\d+(?:[.,]\d+)?)\s*([pnuµmkMG]?)\s*$/.exec(String(text ?? ''));
  if (!m) return null;
  const mult = { p: 1e-12, n: 1e-9, u: 1e-6, 'µ': 1e-6, m: 1e-3, '': 1, k: 1e3, M: 1e6, G: 1e9 }[m[2]];
  return parseFloat(m[1].replace(',', '.')) * mult;
}
