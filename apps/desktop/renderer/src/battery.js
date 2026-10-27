// Battery discharge test from the reading stream.
//   current mode: the meter measures the discharge current (A / mA range);
//                 Wh uses the nominal cell voltage.
//   load mode:    the meter measures the cell voltage across a known load
//                 resistor; I = V / R, P = V² / R, and the test stops at the
//                 cut-off voltage.
// Charge and energy are integrated with trapezoids on the sample times; a gap
// longer than `maxGapS` (cable out, meter off) is not bridged.

export class BatteryTest {
  constructor({ mode = 'load', loadOhm = 10, nominalV = 3.7, cutoffV = 3.0, maxGapS = 10, confirm = 3 } = {}) {
    this.config = { mode, loadOhm, nominalV, cutoffV, maxGapS, confirm };
    this.reset();
  }

  reset() {
    this.active = false;
    this.done = '';
    this.start = null;
    this.last = null;
    this.mAh = 0;
    this.wh = 0;
    this.rows = [];
    this.skipped = 0;
    this.belowCount = 0;
    this.minV = null;
  }

  configure(config) {
    if (this.active) return false;
    Object.assign(this.config, config);
    return true;
  }

  begin(now) {
    const c = this.config;
    if (c.mode === 'load' && !(c.loadOhm > 0)) throw new RangeError('load resistance must be > 0');
    this.reset();
    this.active = true;
    this.start = now;
  }

  stop(reason = 'stopped') {
    if (!this.active) return;
    this.active = false;
    this.done = reason;
  }

  // sample: {t (ms), v, base}. Returns 'cutoff' when the test just ended.
  add(sample) {
    if (!this.active || !sample) return '';
    const c = this.config;
    let volts;
    let amps;
    if (c.mode === 'current') {
      if (sample.base !== 'A') {
        this.skipped += 1;
        return '';
      }
      amps = Math.abs(sample.v);
      volts = c.nominalV;
    } else {
      if (sample.base !== 'V') {
        this.skipped += 1;
        return '';
      }
      volts = sample.v;
      amps = volts / c.loadOhm;
    }
    const point = { t: sample.t, volts, amps, watts: volts * amps };
    const prev = this.last;
    if (prev) {
      const dt = (point.t - prev.t) / 1000;
      if (dt > 0 && dt <= c.maxGapS) {
        this.mAh += (((prev.amps + point.amps) / 2) * dt * 1000) / 3600;
        this.wh += (((prev.watts + point.watts) / 2) * dt) / 3600;
      }
    }
    this.last = point;
    this.rows.push({ ...point, mAh: this.mAh, wh: this.wh });
    if (this.rows.length > 1_000_000) this.rows.shift();
    if (c.mode === 'load') {
      this.minV = this.minV === null ? volts : Math.min(this.minV, volts);
      this.belowCount = volts <= c.cutoffV ? this.belowCount + 1 : 0;
      if (this.belowCount >= c.confirm) {
        this.stop('cutoff');
        return 'cutoff';
      }
    }
    return '';
  }

  elapsedS(now) {
    const end = this.active ? now : this.last ? this.last.t : this.start;
    return this.start === null ? 0 : Math.max(0, (end - this.start) / 1000);
  }
}

export function batteryCsv(test) {
  const lines = ['time,elapsed_s,voltage_v,current_a,power_w,charge_mah,energy_wh'];
  for (const r of test.rows) {
    lines.push([
      new Date(r.t).toISOString(),
      ((r.t - test.start) / 1000).toFixed(1),
      r.volts.toFixed(4),
      r.amps.toFixed(5),
      r.watts.toFixed(5),
      r.mAh.toFixed(3),
      r.wh.toFixed(5),
    ].join(','));
  }
  return `${lines.join('\n')}\n`;
}

export function hms(seconds) {
  const s = Math.floor(seconds);
  const p = (x) => String(x).padStart(2, '0');
  return `${p(Math.floor(s / 3600))}:${p(Math.floor((s % 3600) / 60))}:${p(s % 60)}`;
}
