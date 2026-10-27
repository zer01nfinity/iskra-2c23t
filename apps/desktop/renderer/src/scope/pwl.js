// SPICE piecewise-linear sources and arbitrary waveforms.
//   toPwl:  capture -> LTspice "PWL file=" text (one "t v" pair per line)
//   fromPwl / fromCsv: a file -> points, resampled for the generator's ARB
//   buffer (0..255 per sample, up to 2048 samples).

export const ARB_MAX = 2048;
export const ARB_DEFAULT = 1024;

export function toPwl(samplesMv, sampleNs, { decimate = 1 } = {}) {
  const step = Math.max(1, Math.floor(decimate));
  const lines = [`* OpenScope F2C23T capture, ${samplesMv.length} samples, ${sampleNs} ns/sample`];
  for (let i = 0; i < samplesMv.length; i += step) {
    lines.push(`${((i * sampleNs) / 1e9).toExponential(6)} ${(samplesMv[i] / 1000).toFixed(4)}`);
  }
  return `${lines.join('\n')}\n`;
}

// SPICE number: "2.5u", "1m" (milli), "1meg", "10k", "3.3V", "1e-3s".
// Case-insensitive like SPICE: "M" is milli, mega is "meg".
const SPICE_SCALE = { f: 1e-15, p: 1e-12, n: 1e-9, u: 1e-6, 'µ': 1e-6, m: 1e-3, k: 1e3, meg: 1e6, g: 1e9, t: 1e12 };
export function parseSpiceNumber(text) {
  const m = /^([+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?)(meg|[fpnuµmkgt])?[a-zµΩ°]*$/i.exec(String(text).trim());
  if (!m) return null;
  const v = parseFloat(m[1]) * (m[2] ? SPICE_SCALE[m[2].toLowerCase()] : 1);
  return Number.isFinite(v) ? v : null;
}

// PWL text (a file for "PWL file=", or an inline "PWL(...)" source) ->
// [{t, v}] in seconds and volts. Lines starting with "+ " continue the
// previous one; a time written as "+1m" is relative to the previous point.
export function fromPwl(text) {
  const joined = [];
  for (const raw of String(text).split(/\r?\n/)) {
    const line = raw.replace(/;.*$/, '').trim();
    if (!line || line.startsWith('*')) continue;
    if (/^\+\s/.test(line) && joined.length) joined[joined.length - 1] += ` ${line.slice(1)}`;
    else joined.push(line);
  }
  let body = joined.join(' ');
  const inline = /pwl\s*\(([^)]*)\)/i.exec(body);
  if (inline) body = inline[1];
  const tokens = body.split(/[\s,]+/).filter(Boolean);
  const points = [];
  let last = 0;
  for (let k = 0; k + 1 < tokens.length; k += 2) {
    const rel = tokens[k].startsWith('+');
    const t = parseSpiceNumber(rel ? tokens[k].slice(1) : tokens[k]);
    const v = parseSpiceNumber(tokens[k + 1]);
    if (t === null || v === null) {
      if (!points.length) {   // a header such as "time voltage": skip one token
        k -= 1;
        continue;
      }
      throw new Error(`bad PWL point near "${tokens[k]} ${tokens[k + 1]}"`);
    }
    const abs = rel ? last + t : t;
    if (points.length && abs < last) throw new Error('PWL time must not go backwards');
    points.push({ t: abs, v });
    last = abs;
  }
  if (points.length < 2) throw new Error('PWL needs at least two points');
  return points;
}

// CSV with one column (values, one per sample) or two (time, value). Header
// rows are skipped; ";" files may use a decimal comma.
export function fromCsv(text) {
  const rows = [];
  for (const raw of String(text).replace(/^﻿/, '').split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith('#')) continue;
    const sep = line.includes(';') ? ';' : line.includes('\t') ? '\t' : ',';
    const cells = line.split(sep).map((c) => c.trim());
    const nums = cells.map((c) => parseSpiceNumber(sep === ';' ? c.replace(',', '.') : c));
    if (nums.some((x) => x === null)) {
      if (!rows.length) continue;   // header
      throw new Error(`bad CSV row: ${line.slice(0, 40)}`);
    }
    rows.push(nums);
  }
  if (rows.length < 2) throw new Error('CSV needs at least two rows');
  if (rows[0].length >= 2) {
    const points = rows.map((r) => ({ t: r[0], v: r[1] }));
    for (let k = 1; k < points.length; k++) if (points[k].t < points[k - 1].t) throw new Error('CSV time must not go backwards');
    return points;
  }
  return rows.map((r, k) => ({ t: k, v: r[0], uniform: true }));
}

// One period of `points` sampled at `n` equal steps. Uniform sample lists
// (one CSV column) wrap from the last value back to the first.
export function resample(points, n = ARB_DEFAULT) {
  const count = Math.max(2, Math.min(ARB_MAX, Math.round(n)));
  const uniform = points[0]?.uniform;
  const pts = uniform ? [...points, { t: points.length, v: points[0].v }] : points;
  const t0 = pts[0].t;
  const span = pts[pts.length - 1].t - t0;
  const out = new Float64Array(count);
  if (!(span > 0)) {
    out.fill(pts[0].v);
    return out;
  }
  let j = 0;
  for (let k = 0; k < count; k++) {
    const t = t0 + (span * k) / count;
    while (j < pts.length - 2 && pts[j + 1].t <= t) j++;
    const a = pts[j];
    const b = pts[j + 1];
    const f = b.t > a.t ? (t - a.t) / (b.t - a.t) : 0;
    out[k] = a.v + (b.v - a.v) * f;
  }
  return out;
}

// Values -> ARB bytes, min..max mapped to 0..255 (the output swing is set
// with the generator amplitude). Also returns the source swing in volts.
export function toArbBytes(values) {
  let min = Infinity;
  let max = -Infinity;
  for (const v of values) {
    if (v < min) min = v;
    if (v > max) max = v;
  }
  const bytes = new Uint8Array(values.length);
  const span = max - min;
  for (let k = 0; k < values.length; k++) bytes[k] = span > 0 ? Math.round(((values[k] - min) / span) * 255) : 128;
  return { bytes, min, max, vpp: span };
}

// Period of the source points in seconds (for the generator frequency), or
// null for a plain list of samples.
export function periodOf(points) {
  if (points[0]?.uniform) return null;
  const span = points[points.length - 1].t - points[0].t;
  return span > 0 ? span : null;
}
