// Serial protocol decoders on captured waveforms (millivolts, one sample
// period): UART on one channel, I²C (SCL + SDA) and SPI (CLK + MOSI) on both.
// Each decoder returns frames {kind, value, start, end, ...} with sample
// indices, so the scope can annotate them and export a table.

export const BAUDS = [300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 250000, 460800, 500000, 921600, 1000000];

// Logic levels with a threshold halfway between min and max and 10 %
// hysteresis. Returns null when the channel carries no edges (flat line).
export function digitize(samples, { threshold = null, hysteresis = 0.1, minSwingMv = 100 } = {}) {
  const n = samples.length;
  if (!n) return null;
  let min = Infinity;
  let max = -Infinity;
  for (const v of samples) {
    if (v < min) min = v;
    if (v > max) max = v;
  }
  const swing = max - min;
  if (threshold === null && swing < minSwingMv) return null;
  const mid = threshold ?? (min + max) / 2;
  const h = (swing * hysteresis) / 2;
  const out = new Uint8Array(n);
  let level = samples[0] >= mid ? 1 : 0;
  for (let i = 0; i < n; i++) {
    const v = samples[i];
    if (level && v < mid - h) level = 0;
    else if (!level && v > mid + h) level = 1;
    out[i] = level;
  }
  return out;
}

// Indices where the level changes: [{i, rise}]
export function edges(levels) {
  const out = [];
  for (let i = 1; i < levels.length; i++) if (levels[i] !== levels[i - 1]) out.push({ i, rise: levels[i] === 1 });
  return out;
}

// Bit time from the shortest pulse, snapped to a standard rate within 12 %.
export function autoBaud(levels, sampleNs) {
  const e = edges(levels);
  if (e.length < 2) return null;
  const runs = [];
  for (let k = 1; k < e.length; k++) runs.push(e[k].i - e[k - 1].i);
  runs.sort((a, b) => a - b);
  // the shortest few runs can be glitches: use the 10th percentile, at least 2 samples
  const shortest = runs[Math.min(runs.length - 1, Math.floor(runs.length * 0.1))];
  if (shortest < 2) return null;
  const baud = 1e9 / (shortest * sampleNs);
  const std = BAUDS.reduce((best, b) => (Math.abs(b - baud) < Math.abs(best - baud) ? b : best), BAUDS[0]);
  return Math.abs(std - baud) / std <= 0.12 ? std : Math.round(baud);
}

// UART 8N1 (or 8E1/8O1 with `parity`), LSB first. `invert` for an idle-low line.
export function decodeUart(samples, sampleNs, { baud = 0, invert = false, parity = 'none', levels = null } = {}) {
  let lv = levels || digitize(samples);
  if (!lv) return { baud: baud || null, frames: [] };
  if (invert) lv = lv.map((x) => 1 - x);
  const rate = baud || autoBaud(lv, sampleNs);
  if (!rate) return { baud: null, frames: [] };
  const bit = 1e9 / (rate * sampleNs);   // samples per bit
  const nbits = parity === 'none' ? 8 : 9;
  const frames = [];
  const n = lv.length;
  let i = 1;
  while (i < n) {
    // falling edge out of idle (a high line)
    if (!(lv[i - 1] === 1 && lv[i] === 0)) {
      i += 1;
      continue;
    }
    const s = i;
    const stopAt = Math.round(s + bit * (nbits + 1.5));
    if (stopAt >= n) break;
    if (lv[Math.round(s + bit * 0.5)] !== 0) {   // glitch, not a start bit
      i += 1;
      continue;
    }
    let value = 0;
    let ones = 0;
    for (let k = 0; k < 8; k++) {
      const b = lv[Math.round(s + bit * (1.5 + k))];
      value |= b << k;
      ones += b;
    }
    let parityError = false;
    if (parity !== 'none') {
      const p = lv[Math.round(s + bit * 9.5)];
      parityError = (ones + p) % 2 !== (parity === 'even' ? 0 : 1);
    }
    const framingError = lv[stopAt] !== 1;
    frames.push({
      kind: 'data',
      value,
      start: s,
      end: Math.min(n - 1, Math.round(s + bit * (nbits + 2))),
      error: framingError ? 'framing' : parityError ? 'parity' : '',
    });
    // resume in the stop bit; on a framing error, at the next edge
    i = framingError ? stopAt : stopAt + 1;
  }
  return { baud: rate, frames };
}

// I²C: START / repeated START, address byte (7-bit + R/W), data bytes with
// ACK/NACK, STOP. Bits are sampled on SCL rising edges.
export function decodeI2c(scl, sda, { levels = null } = {}) {
  const c = levels?.[0] || digitize(scl);
  const d = levels?.[1] || digitize(sda);
  if (!c || !d) return { frames: [] };
  const frames = [];
  let inFrame = false;
  let bits = [];
  let byteStart = 0;
  let first = true;
  const n = Math.min(c.length, d.length);
  for (let i = 1; i < n; i++) {
    if (c[i] === 1 && c[i - 1] === 1 && d[i] !== d[i - 1]) {
      // SDA changes while SCL is high: START (falling) or STOP (rising)
      if (d[i] === 0) {
        frames.push({ kind: inFrame ? 'restart' : 'start', start: i, end: i });
        inFrame = true;
        first = true;
      } else if (inFrame) {
        frames.push({ kind: 'stop', start: i, end: i });
        inFrame = false;
      }
      bits = [];
      continue;
    }
    if (inFrame && c[i] === 1 && c[i - 1] === 0) {
      if (!bits.length) byteStart = i;
      bits.push(d[i]);
      if (bits.length === 9) {
        let value = 0;
        for (let k = 0; k < 8; k++) value = (value << 1) | bits[k];
        const ack = bits[8] === 0;
        if (first) {
          frames.push({ kind: 'addr', value: value >> 1, rw: value & 1 ? 'R' : 'W', ack, start: byteStart, end: i });
          first = false;
        } else {
          frames.push({ kind: 'data', value, ack, start: byteStart, end: i });
        }
        bits = [];
      }
    }
  }
  return { frames };
}

// SPI without chip select: CLK + MOSI, mode 0..3, 8 bits MSB first. A pause
// longer than four clock periods starts a new byte.
export function decodeSpi(clk, mosi, { cpol = 0, cpha = 0, lsbFirst = false, levels = null } = {}) {
  const c = levels?.[0] || digitize(clk);
  const d = levels?.[1] || digitize(mosi);
  if (!c || !d) return { frames: [] };
  const sampleRising = cpol === cpha;
  const sampleEdges = edges(c).filter((e) => e.rise === sampleRising).map((e) => e.i);
  if (sampleEdges.length < 8) return { frames: [] };
  const gaps = [];
  for (let k = 1; k < sampleEdges.length; k++) gaps.push(sampleEdges[k] - sampleEdges[k - 1]);
  const period = [...gaps].sort((a, b) => a - b)[Math.floor(gaps.length / 2)];
  const frames = [];
  let bits = [];
  let start = 0;
  for (let k = 0; k < sampleEdges.length; k++) {
    const i = sampleEdges[k];
    if (bits.length && i - sampleEdges[k - 1] > period * 4) bits = [];   // idle: framing restarts
    if (!bits.length) start = i;
    bits.push(d[i]);
    if (bits.length === 8) {
      let value = 0;
      for (let b = 0; b < 8; b++) value |= bits[b] << (lsbFirst ? b : 7 - b);
      frames.push({ kind: 'data', value, start, end: i });
      bits = [];
    }
  }
  return { frames, clockHz: null, periodSamples: period };
}

const hex = (v) => `0x${v.toString(16).toUpperCase().padStart(2, '0')}`;
const printable = (v) => (v >= 0x20 && v < 0x7f ? String.fromCharCode(v) : '');

// Short label for the scope annotation.
export function frameLabel(f) {
  switch (f.kind) {
    case 'start': return 'S';
    case 'restart': return 'Sr';
    case 'stop': return 'P';
    case 'addr': return `${hex(f.value).replace('0x', '@')}${f.rw}${f.ack ? '' : '!'}`;
    default: {
      const ch = printable(f.value);
      return `${hex(f.value)}${ch ? ` '${ch}'` : ''}${f.ack === false ? '!' : ''}${f.error ? ' ✗' : ''}`;
    }
  }
}

// Text of all data bytes (UART / SPI), non-printables as \xNN.
export function framesText(frames) {
  return frames
    .filter((f) => f.kind === 'data')
    .map((f) => (f.value === 10 ? '\\n' : f.value === 13 ? '\\r' : printable(f.value) || `\\x${f.value.toString(16).padStart(2, '0')}`))
    .join('');
}

export function framesCsv(frames, sampleNs) {
  const lines = ['index,time_us,kind,value_hex,char,ack,rw,error'];
  frames.forEach((f, k) => {
    lines.push([
      k,
      ((f.start * sampleNs) / 1000).toFixed(3),
      f.kind,
      f.value === undefined ? '' : hex(f.value),
      f.value === undefined ? '' : printable(f.value).replace(/[",]/g, ''),
      f.ack === undefined ? '' : f.ack ? 'ACK' : 'NACK',
      f.rw || '',
      f.error || '',
    ].join(','));
  });
  return `${lines.join('\n')}\n`;
}

// ---- signal synthesis (tests and the demo device) ----

// UART frames at `baud`, idle high, `hi`/`lo` millivolts; pads to `n` samples.
export function synthUart(bytes, { baud, sampleNs, n, hi = 3300, lo = 0, idleBits = 2, gapBits = 1 } = {}) {
  const bit = 1e9 / (baud * sampleNs);
  const out = new Float64Array(n).fill(hi);
  let t = idleBits * bit;
  for (const b of bytes) {
    const bitsOf = [0, ...Array.from({ length: 8 }, (_, k) => (b >> k) & 1), 1];
    bitsOf.forEach((v, k) => {
      const a = Math.round(t + k * bit);
      const z = Math.round(t + (k + 1) * bit);
      for (let i = a; i < z && i < n; i++) out[i] = v ? hi : lo;
    });
    t += (10 + gapBits) * bit;
  }
  return out;
}

// I²C transaction: START, address+rw, bytes, STOP; `bitSamples` per SCL period.
export function synthI2c({ addr, rw = 0, bytes = [], nack = [], bitSamples = 20, n, hi = 3300, lo = 0, lead = 20 }) {
  const scl = [];
  const sda = [];
  const push = (c, d, count) => {
    for (let k = 0; k < count; k++) {
      scl.push(c ? hi : lo);
      sda.push(d ? hi : lo);
    }
  };
  const q = bitSamples / 4;
  push(1, 1, lead);
  push(1, 0, q);   // START: SDA falls while SCL is high
  push(0, 0, q);
  const sendBit = (b) => {
    push(0, b, q);
    push(1, b, 2 * q);
    push(0, b, q);
  };
  const sendByte = (v, ackBit) => {
    for (let k = 7; k >= 0; k--) sendBit((v >> k) & 1);
    sendBit(ackBit);
  };
  sendByte((addr << 1) | rw, 0);
  bytes.forEach((v, k) => sendByte(v, nack.includes(k) ? 1 : 0));
  push(0, 0, q);
  push(1, 0, q);
  push(1, 1, lead);   // STOP: SDA rises while SCL is high
  const pad = (a) => {
    const out = new Float64Array(n).fill(hi);
    out.set(a.slice(0, n));
    return out;
  };
  return { scl: pad(scl), sda: pad(sda) };
}

// SPI bytes, mode 0..3, MSB first, `gap` idle clock periods between bytes.
export function synthSpi(bytes, { cpol = 0, cpha = 0, bitSamples = 16, n, hi = 3300, lo = 0, lead = 16, gap = 0 }) {
  const clk = [];
  const mosi = [];
  const idle = cpol ? hi : lo;
  const active = cpol ? lo : hi;
  const push = (c, d, count) => {
    for (let k = 0; k < count; k++) {
      clk.push(c);
      mosi.push(d ? hi : lo);
    }
  };
  const h = bitSamples / 2;
  push(idle, 0, lead);
  bytes.forEach((v, idx) => {
    for (let k = 7; k >= 0; k--) {
      const b = (v >> k) & 1;
      if (cpha === 0) {
        // data valid before the leading edge, sampled on it
        push(idle, b, h);
        push(active, b, h);
      } else {
        // data changes on the leading edge, sampled on the trailing one
        push(active, b, h);
        push(idle, b, h);
      }
    }
    if (gap && idx < bytes.length - 1) push(idle, 0, gap * bitSamples);
  });
  push(idle, 0, lead);
  const pad = (a, fill) => {
    const out = new Float64Array(n).fill(fill);
    out.set(a.slice(0, n));
    return out;
  };
  return { clk: pad(clk, idle), mosi: pad(mosi, lo) };
}
