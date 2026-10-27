// What to show for a reading: big value, unit, the line below it and alerts.
// Pure: returns i18n keys, the views translate them.

import { isNumeric, toBase, unitInfo } from './units.js';

export const MODE_TITLE = {
  AUTO: 'AUTO',
  DCV: 'DC V',
  ACV: 'AC V',
  RES: 'Ω',
  DIODE: 'DIODE',
  CAP: 'CAP',
  LIVE: 'LIVE',
  CONT: 'CONT',
  TEMP: 'TEMP',
  AC10A: 'AC 10A',
  DC10A: 'DC 10A',
  ACMA: 'AC mA',
  DCMA: 'DC mA',
};

// Same thresholds as src/meter.c (mV upper bounds).
const DIODE_CLASSES = [
  [100, 'd_short'],
  [450, 'd_schottky'],
  [950, 'd_si'],
  [1400, 'd_double'],
  [3600, 'd_led'],
];

export function diodeClass(volts) {
  const mv = Math.abs(volts) * 1000;
  const hit = DIODE_CLASSES.find(([limit]) => mv < limit);
  return hit ? hit[1] : 'd_high';
}

// Local fallback for firmware without the W/D flags.
function hazardOf(reading, base, v) {
  if (reading.flags.hazard) return reading.flags.hazard;
  if (base !== 'V' || v === null || reading.flags.rel) return 0;
  const a = Math.abs(v);
  if ((reading.mode === 'DCV' && a >= 60) || (reading.mode !== 'DCV' && a >= 30)) return 2;
  return a >= 30 ? 1 : 0;
}

// reading: parseMeasAll() result. Returns
// {title, text, unit, aux: {key, args}|null, alert: {key, level}|null, tone}
export function describeReading(r) {
  const out = { title: MODE_TITLE[r.mode] || r.mode || '—', text: '----', unit: '', aux: null, alert: null, tone: '' };
  if (!r.dmm) {
    out.alert = { key: 'notDmm', level: 'warn' };
    return out;
  }
  const numeric = isNumeric(r.value);
  const info = unitInfo(r.unit);
  const v = numeric ? toBase(r.value, r.unit) : null;
  out.text = r.value || '----';
  out.unit = numeric ? info.text : '';

  if (r.mode === 'LIVE') {
    const live = r.value && r.value !== 'L1UE';
    out.text = live ? 'LIVE' : '----';
    out.aux = { key: live ? 'live_yes' : 'live_no' };
    if (live) {
      out.alert = { key: 'live_yes', level: 'danger' };
      out.tone = 'danger';
    }
    return out;
  }
  if (r.value === 'OPEN' || r.value === 'OL') {
    out.aux = { key: r.mode === 'DIODE' ? 'd_open' : r.value === 'OL' ? 'beyondRange' : 'overload' };
    out.tone = r.mode === 'DIODE' ? '' : 'warn';
    return out;
  }
  if (v === null) return out;

  if (r.mode === 'ACV' && info.base === 'V' && v > 0) {
    out.aux = { key: 'db', args: { dbv: 20 * Math.log10(v), dbu: 20 * Math.log10(v / 0.7746) } };
  }
  if (r.mode === 'DIODE' && info.base === 'V') {
    const cls = diodeClass(v);
    out.aux = { key: cls };
    if (cls === 'd_short') out.tone = 'ok';
  }
  if (r.mode === 'DIODE' && info.base === 'Ω' && v <= 50) {
    out.aux = { key: 'd_short' };
    out.tone = 'ok';
  }
  const hazard = hazardOf(r, info.base, v);
  if (hazard === 2) {
    out.alert = { key: 'hvDanger', level: 'danger' };
    out.tone = 'danger';
  } else if (hazard === 1) {
    out.alert = { key: 'hvWarn', level: 'warn' };
  }
  if (r.flags.hold) out.tone = out.tone || 'held';
  return out;
}

// A sample for the trend / log, or null when the reading is not a live number
// (held values are not new samples).
export function sampleOf(r, t) {
  if (!r.dmm || r.flags.hold) return null;
  const v = toBase(r.value, r.unit);
  if (v === null) return null;
  const info = unitInfo(r.unit);
  return { t, v, base: info.base, raw: r.value, unit: info.text, mode: r.mode, rel: r.flags.rel };
}
