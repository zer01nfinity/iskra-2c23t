// A simulated meter behind a Web Serial-like port, for `--demo`, screenshots
// of the UI and tests. It speaks the same byte protocol as the firmware, so
// the real Link, framing and parsers are exercised end to end.

import { encodeRle565 } from '../protocol/image.js';
import { WAVES } from '../protocol/commands.js';
import { synthI2c, synthSpi, synthUart } from '../scope/decode.js';

const MODES = ['AUTO', 'DCV', 'ACV', 'RES', 'DIODE', 'CAP', 'LIVE', 'TEMP', 'AC10A', 'DC10A', 'ACMA', 'DCMA'];
const STREAM_MS = 330;
const SCREENS = ['DMM', 'SCOPE', 'GEN', 'MENU', 'SETTINGS'];
// What the demo probes see (DEMO:SIGNAL, sent by the app only in demo mode).
export const DEMO_SIGNALS = ['WAVE', 'VI', 'POWER', 'UART', 'I2C', 'SPI'];

// value(seconds) -> [number, unit token, decimals]
const SIGNALS = {
  AUTO: (s) => [12.0 + 0.02 * Math.sin(s), 'V', 3],
  DCV: (s) => [12.0 + 0.35 * Math.sin(s / 3) + 0.04 * Math.sin(s * 2.7), 'V', 3],
  ACV: (s) => [229.4 + 1.8 * Math.sin(s / 5), 'V', 1],
  RES: (s) => [4.702 + 0.004 * Math.sin(s), 'KOHM', 3],
  DIODE: () => [0.612, 'V', 3],
  CAP: () => [47.3, 'UF', 1],
  TEMP: (s) => [24.6 + Math.sin(s / 20), 'DEG', 1],
  DCMA: (s) => [18.42 + Math.sin(s), 'MA', 2],
  ACMA: () => [3.1, 'MA', 2],
  DC10A: () => [1.284, 'A', 3],
  AC10A: () => [0.512, 'A', 3],
};

export class DemoFirmware {
  constructor({ now = () => Date.now() } = {}) {
    this.now = now;
    this.t0 = now();
    this.screen = 'DMM';
    this.mode = 'DCV';
    this.flags = { HOLD: false, REL: false, LOCK: false };
    this.held = null;
    this.ref = 0;
    this.gen = { WAVE: 'SINE', FREQ: 1000, DUTY: 50, AMP: 3.3, OUT: true };
    this.streamOn = false;
    this.scopeRun = true;
    this.log = { active: false, interval: 1, started: 0, files: 0 };
    this.signal = 'WAVE';
    this.arb = { samples: null, source: 'NONE', pending: null, expected: 0, saved: 0 };
    this.resetStats();
  }

  resetStats() {
    this.stats = { n: 0, sum: 0, min: Infinity, max: -Infinity };
  }

  reading() {
    const [v, unit, d] = (SIGNALS[this.mode] || SIGNALS.DCV)((this.now() - this.t0) / 1000);
    return { v, unit, d };
  }

  // One command line -> reply string (with "\n") or Uint8Array.
  execute(line) {
    const [cmd, ...rest] = line.trim().split(/\s+/);
    const arg = rest.join(' ');
    const C = (cmd || '').toUpperCase();
    if (!C) return '';
    switch (C) {
      case '*IDN?':
        return 'OpenScope,F2C23T,HW4.0,v2026.10.1-u9 (demo)\n';
      case 'DEMO:SIGNAL':
        if (!DEMO_SIGNALS.includes(arg.toUpperCase())) return 'ERR unknown signal\n';
        this.signal = arg.toUpperCase();
        return 'OK\n';
      case 'ARB:LOAD': {
        const v = /^\d+$/.test(arg) ? +arg : NaN;
        if (!(v >= 2 && v <= 2048)) return 'ERR out of range\n';
        this.arb.pending = [];
        this.arb.expected = v;
        return 'OK\n';
      }
      case 'ARB:DATA': {
        const a = this.arb;
        if (!a.pending) return 'ERR not available now\n';
        if (!/^([0-9A-F]{2}){1,40}$/i.test(arg)) return 'ERR bad number\n';
        if (a.pending.length + arg.length / 2 > a.expected) return 'ERR out of range\n';
        for (let k = 0; k < arg.length; k += 2) a.pending.push(parseInt(arg.slice(k, k + 2), 16));
        return 'OK\n';
      }
      case 'ARB:END': {
        const a = this.arb;
        if (!a.pending) return 'ERR not available now\n';
        if (a.pending.length !== a.expected) {
          a.pending = null;
          return 'ERR out of range\n';
        }
        a.samples = Uint8Array.from(a.pending);
        a.pending = null;
        a.source = 'USB';
        this.gen.WAVE = 'ARB';
        return 'OK\n';
      }
      case 'ARB:SAVE':
        if (!this.arb.samples) return 'ERR not available now\n';
        this.arb.saved += 1;
        return `OK ARB_${String(this.arb.saved).padStart(2, '0')}.CSV\n`;
      case 'ARB?':
        return `N=${this.arb.samples ? this.arb.samples.length : 0} SRC=${this.arb.source}\n`;
      case 'MEAS:STREAM':
        if (!/^(ON|OFF|1|0)$/i.test(arg)) return 'ERR expected ON or OFF\n';
        this.streamOn = /^(ON|1)$/i.test(arg);
        return 'OK\n';
      case 'MEAS:STREAM?':
        return this.streamOn ? '1\n' : '0\n';
      case 'SCREENSHOT:RLE?':
        return block(demoScreen(this));
      case 'WAVE?':
        if (this.screen !== 'SCOPE') return 'ERR no captured frame (open the scope screen)\n';
        return block(new TextEncoder().encode(this.waveCsv()));
      case 'BODE?':
        return block(new TextEncoder().encode(demoBode()));
      case 'SCOPE:RUN':
      case 'SCOPE:STOP':
        if (this.screen !== 'SCOPE') return 'ERR not available now\n';
        this.scopeRun = C === 'SCOPE:RUN';
        return 'OK\n';
      case 'SCOPE:RUN?':
        return this.screen === 'SCOPE' && this.scopeRun ? '1\n' : '0\n';
      case 'GEN:WAVE':
        if (!WAVES.includes(arg.toUpperCase())) return 'ERR unknown wave\n';
        this.gen.WAVE = arg.toUpperCase();
        return 'OK\n';
      case 'GEN:FREQ': {
        const v = parseSiArg(arg, 'HZ');
        if (v === null) return 'ERR bad number\n';
        if (v < 1 || v > 2e6) return 'ERR out of range\n';
        this.gen.FREQ = Math.round(v);
        return 'OK\n';
      }
      case 'GEN:DUTY': {
        const v = parseSiArg(arg, '%');
        if (v === null) return 'ERR bad number\n';
        if (v < 1 || v > 100) return 'ERR out of range\n';
        this.gen.DUTY = Math.round(v);
        return 'OK\n';
      }
      case 'GEN:AMP': {
        const v = parseSiArg(arg, 'V');
        if (v === null) return 'ERR bad number\n';
        if (v < 0.1 || v > 3.3) return 'ERR out of range\n';
        this.gen.AMP = Math.round(v * 10) / 10;
        return 'OK\n';
      }
      case 'GEN:OUT':
        if (!/^(ON|OFF|1|0)$/i.test(arg)) return 'ERR expected ON or OFF\n';
        this.gen.OUT = /^(ON|1)$/i.test(arg);
        return 'OK\n';
      case 'KEY':
        return this.key(arg.toUpperCase());
      case 'LOG?': {
        const l = this.log;
        const n = l.active ? Math.floor((this.now() - l.started) / 1000 / l.interval) + 1 : 0;
        return `REC=${l.active ? 1 : 0} INT=${l.interval} N=${n} FILES=${l.files}\n`;
      }
      case 'LOG:START': {
        const v = arg ? parseSiArg(arg, 'S') : 1;
        if (v === null) return 'ERR bad number\n';
        if (v < 1 || v > 3600) return 'ERR out of range\n';
        if (this.screen !== 'DMM') return 'ERR not available now\n';
        this.log = { ...this.log, active: true, interval: Math.round(v), started: this.now() };
        return 'OK\n';
      }
      case 'LOG:STOP':
        if (this.log.active) this.log.files += 1;
        this.log.active = false;
        return 'OK\n';
      case 'SCREEN?':
        return `${this.screen}\n`;
      case 'SCREEN':
        if (!SCREENS.includes(arg.toUpperCase())) return 'ERR unknown screen\n';
        this.screen = arg.toUpperCase();
        return 'OK\n';
      case 'MEAS:MODE':
        if (!MODES.includes(arg.toUpperCase())) return 'ERR unknown mode\n';
        this.mode = arg.toUpperCase();
        this.screen = 'DMM';
        this.flags = { HOLD: false, REL: false, LOCK: false };
        this.resetStats();
        return 'OK\n';
      case 'MEAS:MODE?':
        return `${this.mode}\n`;
      case 'MEAS:HOLD':
      case 'MEAS:REL':
      case 'MEAS:LOCK': {
        if (this.screen !== 'DMM') return 'ERR not available now\n';
        const on = /^(ON|1)$/i.test(arg);
        const name = C.slice(5);
        if (name === 'HOLD' && on) this.held = this.reading();
        if (name === 'REL' && on) this.ref = this.reading().v;
        this.flags[name] = on;
        return 'OK\n';
      }
      case 'MEAS:STAT:RESET':
        this.resetStats();
        return 'OK\n';
      case 'MEAS:ALL?':
        return `${this.measAll()}\n`;
      case 'GEN?': {
        const g = this.gen;
        return `WAVE=${g.WAVE} FREQ=${g.FREQ} DUTY=${g.DUTY} AMP=${g.AMP.toFixed(1)} OUT=${g.OUT ? 'ON' : 'OFF'} SWEEP=0 FM=0\n`;
      }
      case 'SYS?':
        return 'LOAD=41 PEAK=58 RENDER=11.8 FRAME=0.0 BATT=3920 PCT=76 CHG=0\n';
      case 'SCREENSHOT?':
        return block(demoBmp());
      case 'BOOTLOADER':
        return arg.toUpperCase() === 'CONFIRM' ? 'OK entering bootloader\n' : 'ERR this erases the app start; send: BOOTLOADER CONFIRM\n';
      default:
        return 'ERR unknown command, try HELP\n';
    }
  }

  key(spec) {
    const [name, mod] = spec.split(/\s+/);
    const long = mod === 'LONG';
    if (long && ['F1', 'F2', 'F3', 'F4'].includes(name)) {
      this.screen = ['DMM', 'SCOPE', 'GEN', 'SETTINGS'][+name[1] - 1];
    } else if (name === 'MENU') {
      this.screen = this.screen === 'MENU' ? 'DMM' : 'MENU';
    } else if (name === 'OK' && this.screen === 'DMM') {
      this.flags.HOLD = !this.flags.HOLD;
      if (this.flags.HOLD) this.held = this.reading();
    } else if (!['OK', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'F1', 'F2', 'F3', 'F4', 'AUTO', 'SAVE', 'CH1', 'CH2'].includes(name)) {
      return 'ERR unknown key\n';
    }
    return 'OK\n';
  }

  // The generator output looped back into CH1, a 1 kHz square on CH2; other
  // DEMO:SIGNAL settings show a diode under the curve tracer, a load drawing
  // current, or serial buses for the decoders.
  waveCsv() {
    const n = 2048;
    const digital = { UART: 1000, I2C: 500, SPI: 250 }[this.signal];
    const f = this.gen.FREQ;
    const sampleNs = digital || Math.max(20, Math.round(1e9 / (f * 200)));
    const amp = (this.gen.AMP * 1000) / 2;
    const phase0 = ((this.now() - this.t0) / 1000) * 0.7;
    const noise = (i) => 6 * Math.sin(i * 12.9898);
    let ch1 = new Float64Array(n);
    let ch2 = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      const t = (i * sampleNs) / 1e9;
      const ph = 2 * Math.PI * f * t + phase0;
      ch1[i] = (this.gen.OUT ? this.genSample(ph, amp) : 0) + noise(i);
      ch2[i] = Math.sin(2 * Math.PI * 1000 * t) >= 0 ? 1650 : -1650;
      if (this.signal === 'VI') {
        // 1N4148 behind a 100 Ω shunt: CH2 = I · 100 Ω
        const v = ch1[i] / 1000;
        ch2[i] = v > 0.55 ? (v - 0.55) * 1000 * 0.9 : v * 2;
      } else if (this.signal === 'POWER') {
        ch2[i] = amp * 0.6 * Math.sin(ph - Math.PI / 6) + noise(i + 7);
      }
    }
    const shift = Math.floor(((this.now() - this.t0) / 700) % 300);
    if (this.signal === 'UART') {
      ch1 = synthUart([...new TextEncoder().encode('OpenScope\r\n')], { baud: 115200, sampleNs, n, idleBits: 3 + (shift % 5) });
    } else if (this.signal === 'I2C') {
      const s = synthI2c({ addr: 0x48, rw: 0, bytes: [0x01, 0x60 + (shift % 16)], bitSamples: 20, n });
      ch1 = s.scl;
      ch2 = s.sda;
    } else if (this.signal === 'SPI') {
      const s = synthSpi([0x9f, 0xef, 0x40, 0x18, shift & 0xff], { bitSamples: 16, n, gap: 2 });
      ch1 = s.clk;
      ch2 = s.mosi;
    }
    const lines = [
      '# OpenScope F2C23T waveform v2026.10.1-u9 (demo)',
      `# sample_ns=${sampleNs} ch1_mV_div=${digital ? 1000 : 500} ch2_mV_div=1000 window_start=0`,
      'index,time_us,ch1_mV,ch2_mV',
    ];
    for (let i = 0; i < n; i++) lines.push(`${i},${(i * sampleNs / 1000).toFixed(3)},${Math.round(ch1[i])},${Math.round(ch2[i])}`);
    return `${lines.join('\r\n')}\r\n`;
  }

  genSample(ph, amp) {
    switch (this.gen.WAVE) {
      case 'SQUARE': {
        const frac = ((ph / (2 * Math.PI)) % 1 + 1) % 1;
        return frac < this.gen.DUTY / 100 ? amp : -amp;
      }
      case 'TRI': return (2 * amp / Math.PI) * Math.asin(Math.sin(ph));
      case 'SAW': return amp * (((ph / Math.PI) % 2) - 1);
      case 'DC': return amp;
      case 'ARB': {
        const a = this.arb.samples;
        if (!a) return 0;
        const frac = ((ph / (2 * Math.PI)) % 1 + 1) % 1;
        return ((a[Math.floor(frac * a.length)] - 127.5) / 127.5) * amp;
      }
      default: return amp * Math.sin(ph);
    }
  }

  measAll() {
    const other = this.screen !== 'DMM';
    if (other) return `;;${this.mode};;;;;;0;OTHER`;
    if (this.mode === 'LIVE') return 'L1UE;;LIVE;;;;;;0;DMM';
    const r = this.flags.HOLD && this.held ? this.held : this.reading();
    const shown = this.flags.REL ? r.v - this.ref : r.v;
    if (!this.flags.HOLD) {
      const s = this.stats;
      s.n += 1;
      s.sum += r.v;
      s.min = Math.min(s.min, r.v);
      s.max = Math.max(s.max, r.v);
    }
    const s = this.stats;
    const live = this.reading();
    const hazard = live.unit === 'V' && ((this.mode === 'ACV' && live.v >= 30) || live.v >= 60) ? 'D' : live.unit === 'V' && live.v >= 30 ? 'W' : '';
    const flags = `${this.flags.HOLD ? 'H' : ''}${this.flags.REL ? 'R' : ''}${this.flags.LOCK ? 'L' : ''}${hazard}`;
    const stats = s.n ? `${s.min.toFixed(r.d)};${(s.sum / s.n).toFixed(r.d)};${s.max.toFixed(r.d)};${r.unit};${s.n}` : ';;;;0';
    return `${shown.toFixed(r.d)};${r.unit};${this.mode};${flags};${stats};DMM`;
  }
}

// "2.5k", "1M", "3.3V", "25%" -> number or null (like remote_parse_number).
function parseSiArg(arg, unit) {
  const m = new RegExp(`^(\\d+(?:[.,]\\d+)?)([kKMm]?)(${unit})?$`, 'i').exec((arg || '').trim());
  if (!m) return null;
  const mult = { k: 1e3, K: 1e3, M: 1e6, m: 1e-3, '': 1 }[m[2]];
  return parseFloat(m[1].replace(',', '.')) * mult;
}

// A first-order low-pass with a 5 kHz corner, 100 Hz .. 100 kHz.
function demoBode() {
  const rows = ['# OpenScope F2C23T Bode plot v2026.10.1-u8 (demo), points 40', 'freq_hz,gain_db,phase_deg'];
  for (let i = 0; i < 40; i++) {
    const f = Math.round(100 * 1000 ** (i / 39));
    const r = f / 5000;
    rows.push(`${f},${(-10 * Math.log10(1 + r * r)).toFixed(2)},${((-Math.atan(r) * 180) / Math.PI).toFixed(1)}`);
  }
  return `${rows.join('\r\n')}\r\n`;
}

// A plausible device screen (header, big reading, chips) as R565.
function demoScreen(fw) {
  const w = 320;
  const h = 240;
  const px = new Uint16Array(w * h);
  const rgb = (r, g, b) => ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  const rect = (x, y, rw, rh, c) => {
    for (let yy = y; yy < y + rh; yy++) for (let xx = x; xx < x + rw; xx++) px[yy * w + xx] = c;
  };
  rect(0, 0, w, h, rgb(9, 11, 15));
  rect(0, 0, w, 22, rgb(4, 6, 9));
  const accent = { DMM: rgb(255, 176, 0), SCOPE: rgb(47, 211, 230), GEN: rgb(179, 136, 255) }[fw.screen] || rgb(255, 122, 69);
  rect(0, 0, 40, 21, accent);
  rect(6, 30, 308, 150, rgb(17, 21, 27));
  rect(6, 30, 2, 150, accent);
  // seven-segment-ish digits of the reading
  const text = fw.screen === 'DMM' ? fw.reading().v.toFixed(3) : fw.screen;
  let x = 40;
  for (const ch of text.slice(0, 8)) {
    if (ch === '.') {
      rect(x, 140, 6, 6, rgb(232, 236, 241));
      x += 14;
      continue;
    }
    rect(x, 70, 26, 4, rgb(232, 236, 241));
    rect(x, 106, 26, 4, rgb(232, 236, 241));
    rect(x, 142, 26, 4, rgb(232, 236, 241));
    rect(x, 70, 4, 76, rgb(232, 236, 241));
    rect(x + 22, 70, 4, 76, rgb(232, 236, 241));
    x += 34;
  }
  for (let i = 0; i < 4; i++) rect(6 + i * 78, 200, 72, 34, i === 0 ? accent : rgb(26, 32, 40));
  return encodeRle565(w, h, px);
}

function block(bytes) {
  const len = String(bytes.length);
  const head = new TextEncoder().encode(`#${len.length}${len}`);
  const out = new Uint8Array(head.length + bytes.length + 1);
  out.set(head);
  out.set(bytes, head.length);
  out[out.length - 1] = 0x0a;
  return out;
}

// 320x240 24-bit BMP with a dark gradient and a fake trace.
function demoBmp() {
  const w = 320;
  const h = 240;
  const row = w * 3;
  const data = new Uint8Array(54 + row * h);
  const dv = new DataView(data.buffer);
  data[0] = 0x42;
  data[1] = 0x4d;
  dv.setUint32(2, data.length, true);
  dv.setUint32(10, 54, true);
  dv.setUint32(14, 40, true);
  dv.setInt32(18, w, true);
  dv.setInt32(22, h, true);
  dv.setUint16(26, 1, true);
  dv.setUint16(28, 24, true);
  for (let y = 0; y < h; y++) {
    for (let x = 0; x < w; x++) {
      const i = 54 + y * row + x * 3;
      const on = Math.abs(Math.round(h / 2 + 50 * Math.sin(x / 25)) - y) < 2;
      data[i] = on ? 230 : 20 + (x >> 4);        // B
      data[i + 1] = on ? 200 : 14 + (y >> 4);    // G
      data[i + 2] = on ? 60 : 10;                // R
    }
  }
  return data;
}

// Web Serial-like port around DemoFirmware.
export function createDemoPort(options = {}) {
  const fw = new DemoFirmware(options);
  const enc = new TextEncoder();
  let rx = '';
  let controller = null;
  let streamTimer = null;
  const deliver = (bytes) => {
    try {
      controller?.enqueue(bytes);
    } catch {
      /* closed while the reply was on its way */
    }
  };
  const port = {
    firmware: fw,
    readable: null,
    writable: null,
    getInfo: () => ({ usbVendorId: 0x2e3c, usbProductId: 0x5720 }),
    async open() {
      port.readable = new ReadableStream({
        start(c) {
          controller = c;
        },
      });
      fw.streamOn = false;   // like the firmware: a new session starts without the stream
      streamTimer = setInterval(() => {
        if (fw.streamOn && fw.screen === 'DMM') deliver(enc.encode(`=${fw.measAll()}\n`));
      }, STREAM_MS);
      port.writable = new WritableStream({
        write(chunk) {
          rx += new TextDecoder().decode(chunk);
          let nl;
          while ((nl = rx.search(/[\r\n]/)) >= 0) {
            const line = rx.slice(0, nl);
            rx = rx.slice(nl + 1);
            if (!line.trim()) continue;
            const reply = fw.execute(line);
            const bytes = typeof reply === 'string' ? enc.encode(reply) : reply;
            if (bytes.length) setTimeout(() => deliver(bytes), 5);
          }
        },
      });
    },
    async close() {
      clearInterval(streamTimer);
      streamTimer = null;
      fw.streamOn = false;
      try {
        controller?.close();
      } catch {
        /* closed */
      }
      port.readable = null;
      port.writable = null;
    },
  };
  return port;
}
