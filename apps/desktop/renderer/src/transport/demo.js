// A simulated meter behind a Web Serial-like port, for `--demo`, screenshots
// of the UI and tests. It speaks the same byte protocol as the firmware, so
// the real Link, framing and parsers are exercised end to end.

const MODES = ['AUTO', 'DCV', 'ACV', 'RES', 'DIODE', 'CAP', 'LIVE', 'TEMP', 'AC10A', 'DC10A', 'ACMA', 'DCMA'];
const SCREENS = ['DMM', 'SCOPE', 'GEN', 'MENU', 'SETTINGS'];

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
    this.gen = { WAVE: 'SINE', FREQ: 1000, DUTY: 50, AMP: 3.3, OUT: false };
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
        return 'OpenScope,F2C23T,HW4.0,v2026.10.1-u7 (demo)\n';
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
