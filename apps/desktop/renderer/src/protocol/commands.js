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
};
