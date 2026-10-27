// Servo tester on the generator's square wave. The firmware takes the duty
// cycle in whole percent, which at 50 Hz is a 0.2 ms step; trimming the frame
// rate as well (servos accept 40..60 Hz) gets the pulse within a few µs.

export const SERVO_MIN_MS = 0.5;
export const SERVO_MAX_MS = 2.5;
export const SERVO_CENTER_MS = 1.5;

// pulse in ms -> {freqHz, duty, pulseMs (what is produced), errorUs}
export function servoSettings(pulseMs, { minHz = 40, maxHz = 60, preferHz = 50 } = {}) {
  const p = Math.max(SERVO_MIN_MS, Math.min(SERVO_MAX_MS, pulseMs));
  let best = null;
  for (let duty = 1; duty <= 15; duty++) {
    // pulse = duty/100 · 1000/f ms  ->  f = 10·duty / pulse
    const f = Math.round((10 * duty) / p);
    if (f < minHz || f > maxHz) continue;
    const got = (10 * duty) / f;
    const err = Math.abs(got - p) * 1000;
    const score = err + Math.abs(f - preferHz) * 0.05;   // ties: closest to 50 Hz
    if (!best || score < best.score) best = { freqHz: f, duty, pulseMs: got, errorUs: err, score };
  }
  const { score, ...out } = best;
  return out;
}

// Back-and-forth sweep position (ms) at `t` seconds for a period of `periodS`.
export function sweepPulse(t, periodS = 4, lo = 1.0, hi = 2.0) {
  const phase = (t % periodS) / periodS;
  const tri = phase < 0.5 ? phase * 2 : 2 - phase * 2;
  return lo + (hi - lo) * tri;
}
