// Power from a capture: CH1 = voltage (through a ×1 / ×10 probe), CH2 =
// current as a voltage (shunt or clamp, `ampsPerVolt`). Averages are taken
// over whole periods of the voltage when it is periodic.

function risingCrossings(v) {
  let min = Infinity;
  let max = -Infinity;
  for (const x of v) {
    if (x < min) min = x;
    if (x > max) max = x;
  }
  const mid = (min + max) / 2;
  const h = (max - min) * 0.05;
  const out = [];
  let armed = v[0] < mid - h;
  for (let i = 1; i < v.length; i++) {
    if (armed && v[i] >= mid) {
      out.push(i);
      armed = false;
    } else if (!armed && v[i] < mid - h) {
      armed = true;
    }
  }
  return max - min > 0 ? out : [];
}

// ch1Mv / ch2Mv: Float64Array in millivolts at the channel input.
export function powerAnalysis(ch1Mv, ch2Mv, sampleNs, { probe = 1, ampsPerVolt = 1 } = {}) {
  const n = Math.min(ch1Mv.length, ch2Mv.length);
  if (n < 2) return null;
  const v = new Float64Array(n);
  const i = new Float64Array(n);
  const p = new Float64Array(n);
  for (let k = 0; k < n; k++) {
    v[k] = (ch1Mv[k] / 1000) * probe;
    i[k] = (ch2Mv[k] / 1000) * ampsPerVolt;
    p[k] = v[k] * i[k];
  }
  const rises = risingCrossings(v);
  const whole = rises.length >= 2;
  const a = whole ? rises[0] : 0;
  const b = whole ? rises[rises.length - 1] : n;
  let sp = 0;
  let sv2 = 0;
  let si2 = 0;
  let pPeak = 0;
  for (let k = a; k < b; k++) {
    sp += p[k];
    sv2 += v[k] * v[k];
    si2 += i[k] * i[k];
  }
  for (let k = 0; k < n; k++) if (Math.abs(p[k]) > Math.abs(pPeak)) pPeak = p[k];
  const m = b - a;
  const pAvg = sp / m;
  const vRms = Math.sqrt(sv2 / m);
  const iRms = Math.sqrt(si2 / m);
  const s = vRms * iRms;
  const dt = sampleNs / 1e9;
  return {
    p,
    pAvg,
    pPeak,
    vRms,
    iRms,
    apparent: s,
    reactive: Math.sqrt(Math.max(0, s * s - pAvg * pAvg)),
    pf: s > 0 ? pAvg / s : null,
    periods: whole ? rises.length - 1 : 0,
    freqHz: whole ? (rises.length - 1) / ((b - a) * dt) : null,
    energyJ: pAvg * n * dt,   // over the whole capture
    durationS: n * dt,
  };
}
