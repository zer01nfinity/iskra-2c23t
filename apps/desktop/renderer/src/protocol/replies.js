// Parsers for the firmware's text replies (formats in docs/REMOTE.md and
// tests/fixtures/remote_replies.txt).

export const isError = (line) => typeof line === 'string' && line.startsWith('ERR');

// "OpenScope,F2C23T,HW4.0,v2026.10.1-u7" -> {model, hw, version, build: [2026,10,1,7]}
export function parseIdn(line) {
  const f = (line || '').split(',');
  if (f[0] !== 'OpenScope' || f.length < 4) return null;
  const m = /^v?(\d+)\.(\d+)\.(\d+)(?:-u(\d+))?/.exec(f[3]);
  return {
    model: f[1],
    hw: f[2],
    version: f.slice(3).join(','),
    build: m ? [+m[1], +m[2], +m[3], m[4] ? +m[4] : 0] : [0, 0, 0, 0],
  };
}

const atLeast = (a, b) => {
  for (let i = 0; i < 4; i++) if (a[i] !== b[i]) return a[i] > b[i];
  return true;
};

// What this firmware supports, decided from *IDN? rather than from errors.
export function capabilities(idn) {
  const b = idn ? idn.build : [0, 0, 0, 0];
  return {
    measAll: atLeast(b, [2026, 10, 1, 3]),
    bootloader: atLeast(b, [2026, 10, 1, 4]) && idn?.hw === 'HW4.0',
    rawAndSys: atLeast(b, [2026, 10, 1, 6]),
    // MEAS:STREAM, SCREENSHOT:RLE?, BODE?, LOG:*
    u8: atLeast(b, [2026, 10, 1, 8]),
    // ARB:LOAD / ARB:DATA / ARB:END / ARB:SAVE / ARB?
    u9: atLeast(b, [2026, 10, 1, 9]),
  };
}

const flagsOf = (s) => ({
  hold: s.includes('H'),
  rel: s.includes('R'),
  lock: s.includes('L'),
  hazard: s.includes('D') ? 2 : s.includes('W') ? 1 : 0,
});

// MEAS:ALL?  value;unit;mode;flags;min;avg;max;statunit;count;DMM|OTHER
export function parseMeasAll(line) {
  if (typeof line !== 'string' || isError(line)) return null;
  const f = line.split(';');
  if (f.length < 10) return null;
  const count = parseInt(f[8], 10) || 0;
  return {
    value: f[0],
    unit: f[1],
    mode: f[2],
    flags: flagsOf(f[3]),
    stats: count ? { min: f[4], avg: f[5], max: f[6], unit: f[7], count } : null,
    dmm: f[9] === 'DMM',
  };
}

const MODES = new Set(['AUTO', 'DCV', 'ACV', 'RES', 'DIODE', 'CAP', 'LIVE', 'CONT', 'TEMP', 'AC10A', 'DC10A', 'ACMA', 'DCMA']);

// MEAS?  "<value>[ <unit>] <MODE>[ HOLD][ REL][ LOCK]" or "NONE"
export function parseMeas(line) {
  if (typeof line !== 'string' || isError(line)) return null;
  if (line === 'NONE') return { value: '', unit: '', mode: '', flags: flagsOf('') };
  const p = line.split(' ');
  const value = p.shift();
  const unit = p.length && !MODES.has(p[0]) ? p.shift() : '';
  const mode = p.shift() || '';
  return {
    value,
    unit,
    mode,
    flags: { hold: p.includes('HOLD'), rel: p.includes('REL'), lock: p.includes('LOCK'), hazard: 0 },
  };
}

// MEAS:STAT?  "<min> <avg> <max> <unit> <count>" or "NONE"
export function parseStats(line) {
  if (typeof line !== 'string' || line === 'NONE' || isError(line)) return null;
  const p = line.split(' ');
  if (p.length < 5) return null;
  return { min: p[0], avg: p[1], max: p[2], unit: p[3], count: parseInt(p[4], 10) || 0 };
}

// "K=V K=V ..." replies (GEN?, SYS?)
export function parseKeyValues(line) {
  if (typeof line !== 'string' || isError(line)) return null;
  const out = {};
  for (const part of line.trim().split(/\s+/)) {
    const eq = part.indexOf('=');
    if (eq > 0) out[part.slice(0, eq)] = part.slice(eq + 1);
  }
  return out;
}

// GEN?  WAVE=SINE FREQ=1000 DUTY=50 AMP=3.3 OUT=OFF SWEEP=0 FM=0
export function parseGen(line) {
  const kv = parseKeyValues(line);
  if (!kv || !kv.WAVE) return null;
  return {
    wave: kv.WAVE,
    freqHz: +kv.FREQ,
    dutyPercent: +kv.DUTY,
    ampVolts: +kv.AMP,
    output: kv.OUT === 'ON',
    sweep: +kv.SWEEP,
    fm: +kv.FM,
  };
}

// SYS?  LOAD=37 PEAK=52 RENDER=12.3 FRAME=45.0 BATT=3950 PCT=80 CHG=0
export function parseSys(line) {
  const kv = parseKeyValues(line);
  if (!kv || kv.LOAD === undefined) return null;
  return {
    loadPct: +kv.LOAD,
    peakPct: +kv.PEAK,
    renderMs: +kv.RENDER,
    frameMs: +kv.FRAME,
    batteryMv: +kv.BATT,
    batteryPct: +kv.PCT,
    charging: kv.CHG === '1',
  };
}

// LOG?  REC=1 INT=1 N=123 FILES=0
export function parseLog(line) {
  const kv = parseKeyValues(line);
  if (!kv || kv.REC === undefined) return null;
  return { active: kv.REC === '1', intervalS: +kv.INT, samples: +kv.N, files: +kv.FILES };
}

// ARB?  N=1024 SRC=USB|FILE|NONE
export function parseArb(line) {
  const kv = parseKeyValues(line);
  if (!kv || kv.N === undefined) return null;
  return { samples: +kv.N, source: kv.SRC || 'NONE' };
}

const csvRows = (text) => text.split(/\r?\n/).filter((l) => l && !l.startsWith('#'));

// WAVE? CSV: "# sample_ns=20 ch1_mV_div=500 ..." then index,time_us,ch1_mV,ch2_mV
export function parseWave(text) {
  const meta = {};
  for (const m of text.matchAll(/(\w+)=(-?\d+)/g)) meta[m[1]] = +m[2];
  const rows = csvRows(text);
  if (!rows.length || !/^index,/.test(rows[0])) return null;
  const n = rows.length - 1;
  const ch1 = new Float64Array(n);
  const ch2 = new Float64Array(n);
  for (let i = 0; i < n; i++) {
    const f = rows[i + 1].split(',');
    ch1[i] = +f[2];
    ch2[i] = +f[3];
  }
  return {
    sampleNs: meta.sample_ns || 1,
    vdivMv: [meta.ch1_mV_div || 0, meta.ch2_mV_div || 0],
    ch1,
    ch2,
  };
}

// BODE? CSV: freq_hz,gain_db,phase_deg
export function parseBode(text) {
  const rows = csvRows(text);
  if (!rows.length || !/^freq_hz,/.test(rows[0])) return null;
  return rows.slice(1).map((r) => {
    const [f, g, p] = r.split(',').map((x) => +x.trim());
    return { hz: f, db: g, deg: p };
  });
}
