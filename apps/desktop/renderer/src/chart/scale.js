// Axis maths for the trend chart.

export function niceStep(raw) {
  if (!(raw > 0)) return 1;
  const p = 10 ** Math.floor(Math.log10(raw));
  const m = raw / p;
  return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}

const TIME_STEPS_S = [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200];

export function niceTimeStep(rawMs) {
  const s = TIME_STEPS_S.find((x) => x * 1000 >= rawMs);
  return (s || TIME_STEPS_S[TIME_STEPS_S.length - 1]) * 1000;
}

const pad = (n) => String(n).padStart(2, '0');

export function clock(ms, withSeconds) {
  const d = new Date(ms);
  return withSeconds
    ? `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`
    : `${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

// Y range around [min, max] with some headroom. A flat signal gets a band
// sized to its magnitude (or ±1 around zero) so it is drawn mid-chart, but a
// real small drift is never flattened.
export function valueRange(min, max) {
  if (!Number.isFinite(min) || !Number.isFinite(max)) return { lo: 0, hi: 1 };
  let lo = min;
  let hi = max;
  if (hi - lo <= Math.max(Math.abs(hi), Math.abs(lo)) * 1e-9 || hi === lo) {
    const mid = (hi + lo) / 2;
    const half = Math.abs(mid) * 0.001 || 1;
    lo = mid - half;
    hi = mid + half;
  }
  const headroom = (hi - lo) * 0.12;
  return { lo: lo - headroom, hi: hi + headroom };
}
