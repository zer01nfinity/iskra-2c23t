// Command builders. The firmware takes one command per line of at most 95
// bytes; anything else would desynchronise replies.

export const MAX_LINE = 95;

export function checkCommand(text) {
  if (typeof text !== 'string' || !text.trim()) throw new TypeError('empty command');
  if (/[\r\n]/.test(text)) throw new TypeError('command must be a single line');
  if (new TextEncoder().encode(text).length > MAX_LINE) throw new RangeError('command longer than 95 bytes');
  return text;
}

const onOff = (on) => (on ? 'ON' : 'OFF');

export const cmd = {
  idn: () => '*IDN?',
  screen: () => 'SCREEN?',
  setScreen: (name) => `SCREEN ${name}`,
  measAll: () => 'MEAS:ALL?',
  meas: () => 'MEAS?',
  stats: () => 'MEAS:STAT?',
  statsReset: () => 'MEAS:STAT:RESET',
  mode: () => 'MEAS:MODE?',
  setMode: (mode) => `MEAS:MODE ${mode}`,
  flag: (name, on) => `MEAS:${name} ${onOff(on)}`,   // HOLD | REL | LOCK
  gen: () => 'GEN?',
  sys: () => 'SYS?',
  screenshot: () => 'SCREENSHOT?',
  wave: () => 'WAVE?',
  key: (name, long) => (long ? `KEY ${name} LONG` : `KEY ${name}`),
  bootloader: () => 'BOOTLOADER CONFIRM',
  stream: (on) => `MEAS:STREAM ${onOff(on)}`,
  screenshotRle: () => 'SCREENSHOT:RLE?',
  bode: () => 'BODE?',
  log: () => 'LOG?',
  logStart: (seconds) => `LOG:START ${Math.max(1, Math.round(seconds))}`,
  logStop: () => 'LOG:STOP',
  genWave: (name) => `GEN:WAVE ${name}`,
  genFreq: (hz) => `GEN:FREQ ${Math.round(hz)}`,
  genDuty: (pct) => `GEN:DUTY ${Math.round(pct)}`,
  genAmp: (volts) => `GEN:AMP ${(+volts).toFixed(1)}`,
  genOut: (on) => `GEN:OUT ${onOff(on)}`,
  scopeRun: (run) => (run ? 'SCOPE:RUN' : 'SCOPE:STOP'),
  arb: () => 'ARB?',
  arbLoad: (n) => `ARB:LOAD ${n}`,
  arbData: (bytes) => `ARB:DATA ${hexBytes(bytes)}`,
  arbEnd: () => 'ARB:END',
  arbSave: () => 'ARB:SAVE',
};

// Up to 40 samples per ARB:DATA line (80 hex digits: 89 bytes with the name).
export const ARB_CHUNK = 40;

const hexBytes = (bytes) => {
  if (bytes.length > ARB_CHUNK) throw new RangeError('at most 40 samples per ARB:DATA');
  return Array.from(bytes, (b) => b.toString(16).toUpperCase().padStart(2, '0')).join('');
};

// The whole upload of an arbitrary waveform (firmware u9): ARB:LOAD n, the
// samples in ARB:DATA lines, ARB:END (the generator then plays it).
export function arbUpload(bytes) {
  if (bytes.length < 2 || bytes.length > 2048) throw new RangeError('ARB needs 2..2048 samples');
  const out = [cmd.arbLoad(bytes.length)];
  for (let k = 0; k < bytes.length; k += ARB_CHUNK) out.push(cmd.arbData(bytes.subarray(k, k + ARB_CHUNK)));
  out.push(cmd.arbEnd());
  return out;
}

export const WAVES = ['SINE', 'SQUARE', 'SAW', 'HALF', 'FULL', 'STEPUP', 'STEPDN', 'EXPUP', 'EXPDN', 'DC', 'MULTI',
  'SINK', 'LORENTZ', 'TRI', 'NOISE', 'ARB'];
export const KEYS = ['MENU', 'OK', 'UP', 'DOWN', 'LEFT', 'RIGHT', 'F1', 'F2', 'F3', 'F4', 'AUTO', 'SAVE', 'CH1', 'CH2'];
// Keys with a long-press function (src/remote.c).
export const LONG_KEYS = new Set(['F1', 'F2', 'F3', 'F4', 'AUTO', 'SAVE', 'CH1']);
