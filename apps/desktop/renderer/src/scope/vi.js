// XY display and V-I curve tracer. The DUT sits in series with a shunt:
// CH1 across the DUT (voltage), CH2 across the shunt (current = V / R).

export function xyPairs(ch1Mv, ch2Mv, { shuntOhm = null } = {}) {
  const n = Math.min(ch1Mv.length, ch2Mv.length);
  const x = new Float64Array(n);
  const y = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    x[k] = ch1Mv[k] / 1000;
    y[k] = shuntOhm ? ch2Mv[k] / 1000 / shuntOhm : ch2Mv[k] / 1000;
  }
  return { x, y };
}

// A symmetric 1-2-5 axis range that holds |values| (with 10 % room).
export function niceRange(values) {
  let m = 0;
  for (const v of values) if (Math.abs(v) > m) m = Math.abs(v);
  if (!(m > 0)) return 1;
  m *= 1.1;
  const p = 10 ** Math.floor(Math.log10(m));
  for (const f of [1, 2, 5, 10]) if (m <= f * p) return f * p;
  return 10 * p;
}

// Summary of a V-I curve: the slope resistance (least squares through all
// points), peak voltage / current, and the forward and reverse knees, where
// |I| first exceeds 10 % of its peak (the diode / zener voltage).
export function viSummary(v, i) {
  const n = v.length;
  if (!n) return null;
  let sv = 0;
  let si = 0;
  let svv = 0;
  let svi = 0;
  let sii = 0;
  let vMax = 0;
  let iMax = 0;
  for (let k = 0; k < n; k++) {
    sv += v[k];
    si += i[k];
    svv += v[k] * v[k];
    svi += v[k] * i[k];
    sii += i[k] * i[k];
    if (Math.abs(v[k]) > vMax) vMax = Math.abs(v[k]);
    if (Math.abs(i[k]) > iMax) iMax = Math.abs(i[k]);
  }
  const cov = svi / n - (sv / n) * (si / n);
  const varV = svv / n - (sv / n) ** 2;
  const varI = sii / n - (si / n) ** 2;
  const slope = varV > 0 ? cov / varV : 0;   // A per V
  const r2 = varV > 0 && varI > 0 ? (cov * cov) / (varV * varI) : 0;
  let fwd = null;
  let rev = null;
  const lim = iMax * 0.1;
  for (let k = 0; k < n; k++) {
    if (i[k] > lim && v[k] > 0 && (fwd === null || v[k] < fwd)) fwd = v[k];
    if (i[k] < -lim && v[k] < 0 && (rev === null || v[k] > rev)) rev = v[k];
  }
  return {
    ohms: slope !== 0 ? 1 / slope : Infinity,
    linear: r2 > 0.98,
    r2,
    vMax,
    iMax,
    kneeFwd: iMax > 0 ? fwd : null,
    kneeRev: iMax > 0 ? rev : null,
  };
}

// What the curve looks like, for the label in the corner.
export function viKind(s) {
  if (!s || s.iMax <= 0) return 'open';
  if (s.linear) return Math.abs(s.ohms) < 1 ? 'short' : 'resistor';
  if (s.kneeFwd !== null && s.kneeRev !== null) return 'zener';
  if (s.kneeFwd !== null || s.kneeRev !== null) return 'diode';
  return 'other';
}
