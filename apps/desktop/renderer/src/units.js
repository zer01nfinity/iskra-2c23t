// Firmware unit tokens, SI conversion and number formatting.

// token -> [display text, factor to the base unit, base unit]
const UNITS = {
  V: ['V', 1, 'V'],
  MV: ['mV', 1e-3, 'V'],
  A: ['A', 1, 'A'],
  MA: ['mA', 1e-3, 'A'],
  UA: ['µA', 1e-6, 'A'],
  OHM: ['Ω', 1, 'Ω'],
  KOHM: ['kΩ', 1e3, 'Ω'],
  MOHM: ['MΩ', 1e6, 'Ω'],      // mega
  F: ['F', 1, 'F'],
  MF: ['mF', 1e-3, 'F'],       // milli
  UF: ['µF', 1e-6, 'F'],
  NF: ['nF', 1e-9, 'F'],
  DEG: ['°C', 1, '°C'],
};

export function unitInfo(token) {
  const u = UNITS[(token || '').toUpperCase()];
  return u ? { text: u[0], factor: u[1], base: u[2] } : { text: token || '', factor: 1, base: token || '' };
}

export const isNumeric = (s) => /^-?\d+(\.\d+)?$/.test((s || '').trim());

// Value in base units (V, A, Ω, F, °C) or null.
export function toBase(value, token) {
  if (!isNumeric(value)) return null;
  return parseFloat(value) * unitInfo(token).factor;
}

const PREFIXES = [
  [1e9, 'G'],
  [1e6, 'M'],
  [1e3, 'k'],
  [1, ''],
  [1e-3, 'm'],
  [1e-6, 'µ'],
  [1e-9, 'n'],
  [1e-12, 'p'],
];

// 0.004712 V -> "4.712 mV". `digits` significant digits; trailing zeros kept
// when `fixed` is set (axis labels with a common step).
export function siFormat(v, base, { digits = 4, fixed = false } = {}) {
  if (v === null || v === undefined || !Number.isFinite(v)) return '—';
  if (base === '°C' || base === '') return `${v.toFixed(Math.max(0, digits - 3))} ${base}`.trim();
  const a = Math.abs(v);
  const [f, p] = a === 0 ? [1, ''] : PREFIXES.find(([ff]) => a >= ff * 0.99995) || PREFIXES[PREFIXES.length - 1];
  const scaled = v / f;
  const text = fixed ? scaled.toPrecision(digits) : String(parseFloat(scaled.toPrecision(digits)));
  return `${text === '-0' ? '0' : text} ${p}${base}`;
}
