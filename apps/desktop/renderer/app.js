// OpenScope Desktop — renderer. Talks to the meter over Web Serial using the
// firmware's text protocol (see src/remote.c): one command per line, one reply
// line per command, binary replies framed as #<n><len><data>\n.
'use strict';

const $ = (id) => document.getElementById(id);
const params = new URLSearchParams(location.search);

// ---------------------------------------------------------------- i18n
const STRINGS = {
  uk: {
    subtitle: 'F2C23T · ПУЛЬТ', tabDmm: 'МУЛЬТИМЕТР', tabScope: 'ОСЦИЛОГРАФ', tabGen: 'ГЕНЕРАТОР',
    disconnected: 'НЕМАЄ ПРИСТРОЮ', connecting: 'ПІДКЛЮЧЕННЯ…', connected: 'ПІДКЛЮЧЕНО', demo: 'ДЕМО',
    autoRange: 'АВТОДІАПАЗОН', lockedRange: 'ДІАПАЗОН ЗАФІКСОВАНО', perSecond: 'вим./с', trend: 'ТРЕНД', all: 'УСЕ',
    function: 'ФУНКЦІЯ', controls: 'КЕРУВАННЯ', hold: 'ФІКСАЦІЯ', rel: 'ВІДНОСНО', lock: 'ДІАПАЗОН',
    stats: 'СТАТИСТИКА', reset: 'СКИНУТИ', min: 'МІН', avg: 'СЕР', max: 'МАКС',
    logging: 'ЗАПИС', record: 'ЗАПИСАТИ', stop: 'ЗУПИНИТИ', samples: 'точок', exportCsv: 'ЕКСПОРТ CSV', clear: 'ОЧИСТИТИ',
    device: 'ПРИЛАД', screenshot: 'ЗНІМОК ЕКРАНА', bootloader: 'ЗАВАНТАЖУВАЧ',
    hvDanger: '⚠ НЕБЕЗПЕЧНА НАПРУГА', overload: 'ПЕРЕВАНТАЖЕННЯ', notDmm: 'Прилад не на екрані мультиметра — натисніть, щоб перейти',
    bootConfirm: 'Перезавантажити прилад у режим оновлення (bootloader)?\n\nПрограма буде стерта до наступної прошивки: після цього запустіть scripts/flash_macos.py.',
    bootDone: 'Прилад перейшов у bootloader. Прошийте: python3 scripts/flash_macos.py <образ>',
    shotSaved: 'Збережено', shotHint: 'Клацніть на знімок, щоб зберегти PNG', exported: 'CSV збережено',
    noData: 'Немає даних для експорту', lost: 'Зʼєднання втрачено', err: 'Помилка', connectHint: 'Натисніть, щоб підключити',
    pickPort: 'Підключіть OpenScope по USB',
    m_AUTO: 'авто', m_DCV: 'пост. U', m_ACV: 'змін. U', m_RES: 'опір', m_DIODE: 'діод', m_CAP: 'ємність', m_LIVE: 'фаза',
    m_TEMP: 'темп.', m_AC10A: 'змін. 10A', m_DC10A: 'пост. 10A', m_ACMA: 'змін. mA', m_DCMA: 'пост. mA', m_CONT: 'продзвін',
    d_short: 'КОРОТКЕ / ПРОДЗВІН', d_schottky: 'ШОТТКІ / Ge', d_si: 'КРЕМНІЄВИЙ', d_led: 'СВІТЛОДІОД', d_open: 'ОБРИВ / ЗВОРОТНО',
    d_zener: 'КІЛЬКА ПЕРЕХОДІВ', live_yes: 'ФАЗА ВИЯВЛЕНА', live_no: 'фази немає',
  },
  en: {
    subtitle: 'F2C23T · REMOTE', tabDmm: 'MULTIMETER', tabScope: 'SCOPE', tabGen: 'GENERATOR',
    disconnected: 'NO DEVICE', connecting: 'CONNECTING…', connected: 'CONNECTED', demo: 'DEMO',
    autoRange: 'AUTO RANGE', lockedRange: 'RANGE LOCKED', perSecond: 'rdg/s', trend: 'TREND', all: 'ALL',
    function: 'FUNCTION', controls: 'CONTROLS', hold: 'HOLD', rel: 'REL', lock: 'RANGE',
    stats: 'STATISTICS', reset: 'RESET', min: 'MIN', avg: 'AVG', max: 'MAX',
    logging: 'LOGGING', record: 'RECORD', stop: 'STOP', samples: 'samples', exportCsv: 'EXPORT CSV', clear: 'CLEAR',
    device: 'DEVICE', screenshot: 'SCREENSHOT', bootloader: 'BOOTLOADER',
    hvDanger: '⚠ HAZARDOUS VOLTAGE', overload: 'OVERLOAD', notDmm: 'The meter is not on the DMM screen — click to switch',
    bootConfirm: 'Reboot the device into the update mode (bootloader)?\n\nThe app is erased until you flash again: run scripts/flash_macos.py afterwards.',
    bootDone: 'Device is in the bootloader. Flash: python3 scripts/flash_macos.py <image>',
    shotSaved: 'Saved', shotHint: 'Click the screenshot to save it as PNG', exported: 'CSV saved',
    noData: 'Nothing to export', lost: 'Connection lost', err: 'Error', connectHint: 'Click to connect',
    pickPort: 'Plug OpenScope in over USB',
    m_AUTO: 'auto', m_DCV: 'DC volts', m_ACV: 'AC volts', m_RES: 'ohms', m_DIODE: 'diode', m_CAP: 'capacit.', m_LIVE: 'live wire',
    m_TEMP: 'temp.', m_AC10A: 'AC 10A', m_DC10A: 'DC 10A', m_ACMA: 'AC mA', m_DCMA: 'DC mA', m_CONT: 'continuity',
    d_short: 'SHORT / CONTINUITY', d_schottky: 'SCHOTTKY / Ge', d_si: 'SILICON', d_led: 'LED', d_open: 'OPEN / REVERSED',
    d_zener: 'STACKED JUNCTIONS', live_yes: 'LIVE WIRE DETECTED', live_no: 'no live wire',
  },
};
let lang = params.get('lang') || safeGet('lang') || 'uk';
const t = (key) => (STRINGS[lang] && STRINGS[lang][key]) || STRINGS.en[key] || key;

function safeGet(k) { try { return localStorage.getItem(k); } catch { return null; } }
function safeSet(k, v) { try { localStorage.setItem(k, v); } catch { /* ignore */ } }

function applyLang() {
  document.documentElement.lang = lang;
  document.querySelectorAll('[data-i18n]').forEach((el) => { el.textContent = t(el.dataset.i18n); });
  $('langBtn').textContent = lang === 'uk' ? 'EN' : 'UA';
  const win = $('windowSeg').querySelectorAll('button');
  win[0].textContent = lang === 'uk' ? '30 с' : '30 s';
  win[1].textContent = lang === 'uk' ? '2 хв' : '2 min';
  win[2].textContent = lang === 'uk' ? '10 хв' : '10 min';
  buildModeGrid();
  renderConn();
  renderLog();
  if (last) renderReading(last);
}

// ---------------------------------------------------------------- units
const MODES = [
  ['AUTO', 'AUTO'], ['DCV', 'V⎓'], ['ACV', 'V∿'], ['RES', 'Ω'],
  ['DIODE', '▶|'], ['CAP', '⊣⊢'], ['LIVE', 'L'], ['TEMP', '°C'],
  ['DCMA', 'mA⎓'], ['ACMA', 'mA∿'], ['DC10A', '10A⎓'], ['AC10A', '10A∿'],
];
const MODE_TITLE = {
  AUTO: 'AUTO', DCV: 'DC V', ACV: 'AC V', RES: 'Ω', DIODE: 'DIODE', CAP: 'CAP', LIVE: 'LIVE', CONT: 'CONT',
  TEMP: 'TEMP', AC10A: 'AC 10A', DC10A: 'DC 10A', ACMA: 'AC mA', DCMA: 'DC mA',
};
// Device unit token -> [pretty text, SI factor, base unit]
const UNITS = {
  V: ['V', 1, 'V'], MV: ['mV', 1e-3, 'V'],
  A: ['A', 1, 'A'], MA: ['mA', 1e-3, 'A'], UA: ['µA', 1e-6, 'A'],
  OHM: ['Ω', 1, 'Ω'], KOHM: ['kΩ', 1e3, 'Ω'], MOHM: ['MΩ', 1e6, 'Ω'],
  F: ['F', 1, 'F'], MF: ['mF', 1e-3, 'F'], UF: ['µF', 1e-6, 'F'], NF: ['nF', 1e-9, 'F'], PF: ['pF', 1e-12, 'F'],
  DEG: ['°C', 1, '°C'], C: ['°C', 1, '°C'], HZ: ['Hz', 1, 'Hz'], KHZ: ['kHz', 1e3, 'Hz'], '%': ['%', 1, '%'],
};
const unitInfo = (u) => UNITS[(u || '').toUpperCase()] || [u || '', 1, u || ''];

function siFormat(v, base, digits = 4) {
  if (v === null || !isFinite(v)) return '—';
  if (base === '°C' || base === '%' || base === '') return `${v.toFixed(2)} ${base}`.trim();
  const a = Math.abs(v);
  const pre = [[1e6, 'M'], [1e3, 'k'], [1, ''], [1e-3, 'm'], [1e-6, 'µ'], [1e-9, 'n'], [1e-12, 'p']];
  const [f, p] = a === 0 ? [1, ''] : (pre.find(([ff]) => a >= ff * 0.9999) || pre[pre.length - 1]);
  return `${parseFloat((v / f).toPrecision(digits))} ${p}${base}`;
}

const isNumeric = (s) => /^[-+]?\d*\.?\d+$/.test((s || '').trim());

// ---------------------------------------------------------------- serial link
class Link {
  constructor(port) {
    this.port = port;
    this.buf = new Uint8Array(0);
    this.waiters = [];
    this.queue = Promise.resolve();
    this.closed = false;
  }
  async open() {
    await this.port.open({ baudRate: 115200 });
    this.writer = this.port.writable.getWriter();
    this.reader = this.port.readable.getReader();
    this.readLoop();
    // Drop anything left over from an earlier session.
    await this.write('\n');
    await sleep(120);
    this.buf = new Uint8Array(0);
  }
  async readLoop() {
    try {
      for (;;) {
        const { value, done } = await this.reader.read();
        if (done) break;
        const next = new Uint8Array(this.buf.length + value.length);
        next.set(this.buf); next.set(value, this.buf.length);
        this.buf = next;
        this.pump();
      }
    } catch { /* port lost */ }
    this.fail(new Error('closed'));
  }
  fail(err) {
    this.closed = true;
    for (const w of this.waiters.splice(0)) w.reject(err);
    if (this.onclose) { const f = this.onclose; this.onclose = null; f(); }
  }
  pump() {
    while (this.waiters.length) {
      const w = this.waiters[0];
      const res = w.binary ? this.takeBlock() : this.takeLine();
      if (res === undefined) return;
      this.waiters.shift();
      clearTimeout(w.timer);
      if (res instanceof Error) w.reject(res); else w.resolve(res);
    }
  }
  takeLine() {
    const nl = this.buf.indexOf(10);
    if (nl < 0) return undefined;
    const line = new TextDecoder().decode(this.buf.subarray(0, nl)).replace(/\r$/, '');
    this.buf = this.buf.slice(nl + 1);
    return line;
  }
  takeBlock() {
    if (!this.buf.length) return undefined;
    if (this.buf[0] !== 0x23) { // '#'; anything else is an ERR line
      const line = this.takeLine();
      return line === undefined ? undefined : new Error(line);
    }
    if (this.buf.length < 2) return undefined;
    const n = this.buf[1] - 0x30;
    if (this.buf.length < 2 + n) return undefined;
    const len = parseInt(new TextDecoder().decode(this.buf.subarray(2, 2 + n)), 10);
    const end = 2 + n + len;
    if (this.buf.length < end + 1) return undefined;
    const data = this.buf.slice(2 + n, end);
    this.buf = this.buf.slice(end + (this.buf[end] === 10 ? 1 : 0));
    return data;
  }
  write(text) { return this.writer.write(new TextEncoder().encode(text)); }
  // Serialised request/response. Resolves with a line (string) or bytes.
  cmd(text, { binary = false, timeout = 2500 } = {}) {
    const run = () => new Promise((resolve, reject) => {
      if (this.closed) { reject(new Error('closed')); return; }
      const w = { binary, resolve, reject };
      w.timer = setTimeout(() => {
        const i = this.waiters.indexOf(w);
        if (i >= 0) this.waiters.splice(i, 1);
        reject(new Error(`timeout: ${text}`));
      }, timeout);
      this.waiters.push(w);
      this.write(`${text}\n`).catch(reject);
      this.pump();
    });
    const p = this.queue.then(run, run);
    this.queue = p.catch(() => {});
    return p;
  }
  async close() {
    this.closed = true;
    try { await this.reader.cancel(); } catch { /* ignore */ }
    try { this.reader.releaseLock(); this.writer.releaseLock(); await this.port.close(); } catch { /* ignore */ }
  }
}

// Fake device for screenshots and UI work without hardware (?demo=1).
class DemoLink {
  constructor() { this.mode = 'DCV'; this.flags = { H: false, R: false, L: false }; this.reset(); this.screen = 'DMM'; this.t0 = Date.now(); }
  reset() { this.n = 0; this.sum = 0; this.min = Infinity; this.max = -Infinity; }
  async open() {}
  async close() {}
  async cmd(text, opts = {}) {
    await sleep(15);
    const [c, a] = text.split(' ');
    if (c === '*IDN?') return 'OpenScope,F2C23T,HW4.0,v2026.10.1-u4 (demo)';
    if (c === 'SCREEN?') return this.screen;
    if (c === 'SCREEN') { this.screen = a; return 'OK'; }
    if (c === 'MEAS:MODE') { this.mode = a; this.reset(); this.screen = 'DMM'; return 'OK'; }
    if (c === 'MEAS:STAT:RESET') { this.reset(); return 'OK'; }
    if (c.startsWith('MEAS:') && a) { this.flags[c[5]] = a === 'ON'; return 'OK'; }
    if (c === 'BOOTLOADER') return 'OK entering bootloader';
    if (opts.binary) throw new Error('ERR not in demo mode');
    if (c !== 'MEAS:ALL?') return 'OK';
    const s = (Date.now() - this.t0) / 1000;
    const table = {
      AUTO: [12.0, 'V', 3], DCV: [12.0 + 0.35 * Math.sin(s / 3) + 0.04 * Math.sin(s * 2.7), 'V', 3],
      ACV: [229.4 + 1.8 * Math.sin(s / 5), 'V', 1], RES: [4.702 + 0.004 * Math.sin(s), 'KOHM', 3],
      DIODE: [0.612, 'V', 3], CAP: [47.3, 'UF', 1], TEMP: [24.6 + Math.sin(s / 20), 'DEG', 1],
      DCMA: [18.42 + Math.sin(s), 'MA', 2], ACMA: [3.1, 'MA', 2], DC10A: [1.284, 'A', 3], AC10A: [0.512, 'A', 3], LIVE: [0, '', 0],
    };
    const [v, unit, d] = table[this.mode] || table.DCV;
    if (this.mode === 'LIVE') return `L1UE;;LIVE;;;;;;0;${this.screen === 'DMM' ? 'DMM' : 'OTHER'}`;
    const val = v.toFixed(d);
    this.n += 1; this.sum += v; this.min = Math.min(this.min, v); this.max = Math.max(this.max, v);
    const fl = `${this.flags.H ? 'H' : ''}${this.flags.R ? 'R' : ''}${this.flags.L ? 'L' : ''}`;
    return `${val};${unit};${this.mode};${fl};${this.min.toFixed(d)};${(this.sum / this.n).toFixed(d)};${this.max.toFixed(d)};${unit};${this.n};${this.screen === 'DMM' ? 'DMM' : 'OTHER'}`;
  }
}

// ---------------------------------------------------------------- state
let link = null;
let connState = 'off'; // off | busy | on
let idn = '';
let screen = '';
let last = null;
let legacy = false;
let windowSec = 120;
let trend = [];          // {t, v} in base units; cleared when the unit family changes
let trendBase = '';
let recording = false;
let log = [];
let logStart = 0;
let rateTimes = [];
let shotBlob = null;

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

function toast(text, err = false) {
  const el = $('toast');
  el.textContent = text;
  el.className = `toast${err ? ' err' : ''}`;
  el.hidden = false;
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => { el.hidden = true; }, err ? 5000 : 3200);
}

function renderConn() {
  const btn = $('connBtn');
  btn.className = `conn${connState === 'on' ? ' ok' : connState === 'busy' ? ' busy' : ''}`;
  const demo = link instanceof DemoLink;
  $('connText').textContent = connState === 'on' ? (demo ? t('demo') : t('connected'))
    : connState === 'busy' ? t('connecting') : t('disconnected');
  btn.title = connState === 'off' ? t('connectHint') : idn;
  $('idn').textContent = idn ? idn.split(',').slice(2).join(' · ') : '';
  document.body.classList.toggle('disconnected', connState !== 'on');
  ['shotBtn', 'bootBtn', 'statsReset', 'holdBtn', 'relBtn', 'lockBtn'].forEach((id) => { $(id).disabled = connState !== 'on'; });
  document.querySelectorAll('#modeGrid button, #screenTabs button').forEach((b) => { b.disabled = connState !== 'on'; });
}

// ---------------------------------------------------------------- connect
async function connect(interactive) {
  if (connState !== 'off') return;
  if (params.get('demo')) {
    link = new DemoLink();
  } else {
    if (!navigator.serial) { toast('Web Serial unavailable', true); return; }
    let port = (await navigator.serial.getPorts())[0];
    if (!port && interactive) {
      try { port = await navigator.serial.requestPort(); } catch { toast(t('pickPort'), true); return; }
    }
    if (!port) return;
    link = new Link(port);
  }
  connState = 'busy'; renderConn();
  try {
    await link.open();
    idn = await link.cmd('*IDN?');
    if (!idn.startsWith('OpenScope')) throw new Error(`unexpected reply: ${idn}`);
  } catch (e) {
    try { await link.close(); } catch { /* ignore */ }
    link = null; connState = 'off'; renderConn();
    if (interactive) toast(`${t('err')}: ${e.message}`, true);
    return;
  }
  legacy = false;
  connState = 'on'; renderConn();
  link.onclose = () => disconnected(true);
  pollLoop(link);
}

function disconnected(lost) {
  if (connState === 'off') return;
  link = null; connState = 'off'; idn = ''; screen = '';
  renderConn(); renderScreen();
  if (lost) toast(t('lost'), true);
}

async function pollLoop(my) {
  let i = 0;
  while (link === my && !my.closed) {
    const started = performance.now();
    try {
      if (i % 8 === 0) { screen = await my.cmd('SCREEN?'); renderScreen(); }
      const reading = legacy ? await readLegacy(my) : await readAll(my);
      if (reading) onReading(reading);
    } catch (e) {
      if (my.closed) break;
      if (String(e.message).startsWith('timeout')) continue;
    }
    i += 1;
    await sleep(Math.max(0, 220 - (performance.now() - started)));
  }
}

async function readAll(my) {
  const line = await my.cmd('MEAS:ALL?');
  if (line.startsWith('ERR')) { legacy = true; return null; }
  const f = line.split(';');
  if (f.length < 10) return null;
  return {
    value: f[0], unit: f[1], mode: f[2], flags: f[3],
    stats: f[8] !== '0' ? { min: f[4], avg: f[5], max: f[6], unit: f[7], n: +f[8] } : null,
    dmm: f[9] === 'DMM',
  };
}

// Firmware older than u3: MEAS? + MEAS:STAT?.
async function readLegacy(my) {
  const m = await my.cmd('MEAS?');
  const s = await my.cmd('MEAS:STAT?');
  const r = { value: '', unit: '', mode: '', flags: '', stats: null, dmm: screen === 'DMM' };
  if (m !== 'NONE') {
    const p = m.split(' ');
    r.value = p.shift();
    if (p.length && !MODE_TITLE[p[0]]) r.unit = p.shift();
    r.mode = p.shift() || '';
    r.flags = `${p.includes('HOLD') ? 'H' : ''}${p.includes('REL') ? 'R' : ''}${p.includes('LOCK') ? 'L' : ''}`;
  } else {
    r.mode = await my.cmd('MEAS:MODE?');
  }
  if (s !== 'NONE') {
    const p = s.split(' ');
    r.stats = { min: p[0], avg: p[1], max: p[2], unit: p[3], n: +p[4] };
  }
  return r;
}

// ---------------------------------------------------------------- readings
function onReading(r) {
  last = r;
  const now = Date.now();
  rateTimes.push(now);
  while (rateTimes.length && now - rateTimes[0] > 3000) rateTimes.shift();

  if (r.dmm && isNumeric(r.value) && r.unit) {
    const [, factor, base] = unitInfo(r.unit);
    const v = parseFloat(r.value) * factor;
    if (base !== trendBase) { trend = []; trendBase = base; }
    trend.push({ t: now, v });
    if (trend.length > 40000) trend.splice(0, trend.length - 40000);
    if (recording) {
      log.push({ t: now, raw: r.value, unit: unitInfo(r.unit)[0], v, base, mode: r.mode, flags: r.flags });
    }
  }
  renderReading(r);
  renderLog();
  drawChart();
}

function diodeClass(volts) {
  if (volts < 0.05) return 'd_short';
  if (volts < 0.4) return 'd_schottky';
  if (volts < 0.95) return 'd_si';
  if (volts < 1.5) return 'd_zener';
  return 'd_led';
}

function renderReading(r) {
  const valueEl = $('value');
  const numeric = isNumeric(r.value);
  const [pretty, factor, base] = unitInfo(r.unit);
  const flags = r.flags || '';

  $('modeName').textContent = MODE_TITLE[r.mode] || r.mode || '—';
  $('flags').innerHTML = '';
  for (const [ch, cls, key] of [['H', 'hold', 'hold'], ['R', 'rel', 'rel'], ['L', 'lock', 'lock']]) {
    if (flags.includes(ch)) {
      const s = document.createElement('span');
      s.className = `tag ${cls}`; s.textContent = t(key);
      $('flags').appendChild(s);
    }
    $(`${cls}Btn`).classList.toggle('on', flags.includes(ch));
  }
  $('rangeText').textContent = flags.includes('L') ? t('lockedRange') : t('autoRange');

  let text = r.value || '----';
  if (r.mode === 'LIVE') text = r.value === 'L1UE' ? 'LIVE' : (r.value || '----');
  valueEl.textContent = r.dmm ? text : '----';
  valueEl.className = 'value';
  if (text.length > 7) valueEl.classList.add('small');
  if (flags.includes('H')) valueEl.classList.add('held');

  $('unit').textContent = r.dmm && numeric ? pretty : '';

  // Aux line + alerts
  let aux = '';
  let alert = null;
  const v = numeric ? parseFloat(r.value) * factor : null;
  if (r.dmm && v !== null) {
    if (base === 'V' && r.mode === 'ACV' && v > 0) {
      const dbv = 20 * Math.log10(v);
      const dbu = 20 * Math.log10(v / 0.7746);
      aux = `${dbv.toFixed(2)} dBV   ${dbu.toFixed(2)} dBu`;
    }
    if (r.mode === 'DIODE' && base === 'V') { aux = t(diodeClass(Math.abs(v))); if (Math.abs(v) < 0.05) valueEl.classList.add('ok'); }
    if (r.mode === 'DIODE' && base === 'Ω') { aux = v <= 50 ? t('d_short') : ''; if (v <= 50) valueEl.classList.add('ok'); }
    if (base === 'V' && ((r.mode === 'ACV' && Math.abs(v) >= 30) || Math.abs(v) >= 60)) {
      alert = [t('hvDanger'), ''];
      valueEl.classList.add('danger');
    }
  }
  if (r.dmm && /OL|0L/i.test(r.value || '')) {
    aux = r.mode === 'DIODE' ? t('d_open') : t('overload');
    if (r.mode !== 'DIODE') valueEl.classList.add('warn');
  }
  if (r.mode === 'LIVE' && r.dmm) {
    aux = r.value === 'L1UE' ? t('live_no') : t('live_yes');
    if (r.value !== 'L1UE' && r.value) { valueEl.classList.add('danger'); alert = [t('live_yes'), '']; }
  }
  if (!r.dmm && connState === 'on') alert = [t('notDmm'), 'warn'];
  $('aux').textContent = aux;
  const al = $('alert');
  al.hidden = !alert;
  if (alert) { al.textContent = alert[0]; al.className = `alert ${alert[1]}`; al.style.cursor = r.dmm ? 'default' : 'pointer'; }

  // Mode grid highlight
  document.querySelectorAll('#modeGrid button').forEach((b) => {
    b.classList.toggle('on', b.dataset.mode === r.mode || (r.mode === 'CONT' && b.dataset.mode === 'DIODE'));
  });

  // Stats
  const st = r.stats;
  const fmt = (x) => (x === undefined || x === '' ? '—' : `${x} ${unitInfo(st.unit)[0]}`.trim());
  $('statMin').textContent = st ? fmt(st.min) : '—';
  $('statAvg').textContent = st ? fmt(st.avg) : '—';
  $('statMax').textContent = st ? fmt(st.max) : '—';
  $('statN').textContent = st ? String(st.n) : '0';

  $('rate').textContent = rateTimes.length > 1
    ? ((rateTimes.length - 1) / ((rateTimes[rateTimes.length - 1] - rateTimes[0]) / 1000)).toFixed(1) : '0.0';
}

function renderScreen() {
  document.querySelectorAll('#screenTabs button').forEach((b) => b.classList.toggle('on', b.dataset.screen === screen));
}

function buildModeGrid() {
  const grid = $('modeGrid');
  grid.innerHTML = '';
  for (const [mode, sym] of MODES) {
    const b = document.createElement('button');
    b.dataset.mode = mode;
    b.innerHTML = `<span></span><small></small>`;
    b.firstChild.textContent = sym;
    b.lastChild.textContent = t(`m_${mode}`);
    b.addEventListener('click', () => send(`MEAS:MODE ${mode}`, () => { trend = []; }));
    grid.appendChild(b);
  }
  if (last) renderReading(last);
}

async function send(text, after) {
  if (!link) return null;
  try {
    const reply = await link.cmd(text);
    if (reply.startsWith('ERR')) { toast(reply.replace(/^ERR\s*/, `${t('err')}: `), true); return null; }
    if (after) after(reply);
    return reply;
  } catch (e) {
    toast(`${t('err')}: ${e.message}`, true);
    return null;
  }
}

// ---------------------------------------------------------------- chart
const chart = $('chart');
let hoverX = null;

function drawChart() {
  const dpr = window.devicePixelRatio || 1;
  const w = chart.clientWidth;
  const h = chart.clientHeight;
  if (!w || !h) return;
  if (chart.width !== Math.round(w * dpr) || chart.height !== Math.round(h * dpr)) {
    chart.width = Math.round(w * dpr); chart.height = Math.round(h * dpr);
  }
  const g = chart.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  const css = getComputedStyle(document.documentElement);
  const col = (n) => css.getPropertyValue(n).trim();
  const padL = 78; const padR = 12; const padT = 8; const padB = 22;
  const pw = w - padL - padR; const ph = h - padT - padB;

  const now = trend.length ? Math.max(Date.now(), trend[trend.length - 1].t) : Date.now();
  const t0 = windowSec ? now - windowSec * 1000 : (trend.length ? trend[0].t : now - 60000);
  const span = Math.max(1000, now - t0);
  const pts = trend.filter((p) => p.t >= t0);

  let lo = Infinity; let hi = -Infinity;
  for (const p of pts) { lo = Math.min(lo, p.v); hi = Math.max(hi, p.v); }
  if (!pts.length) { lo = 0; hi = 1; }
  if (hi - lo < Math.max(Math.abs(hi), Math.abs(lo)) * 1e-3 || hi === lo) {
    const m = (hi + lo) / 2;
    const half = Math.abs(m) * 0.01 || 1;
    lo = m - half; hi = m + half;
  }
  const pad = (hi - lo) * 0.12; lo -= pad; hi += pad;
  const step = niceStep((hi - lo) / 5);
  const X = (tt) => padL + ((tt - t0) / span) * pw;
  const Y = (v) => padT + (1 - (v - lo) / (hi - lo)) * ph;

  // grid
  g.font = '11px "PT Mono", Menlo, monospace';
  g.textBaseline = 'middle';
  g.lineWidth = 1;
  for (let v = Math.ceil(lo / step) * step; v <= hi; v += step) {
    const y = Math.round(Y(v)) + 0.5;
    g.strokeStyle = col('--line-soft'); g.beginPath(); g.moveTo(padL, y); g.lineTo(w - padR, y); g.stroke();
    g.fillStyle = col('--dim'); g.textAlign = 'right';
    g.fillText(siFormat(Math.abs(v) < step * 1e-6 ? 0 : v, trendBase, 4), padL - 8, y);
  }
  const tStep = niceTime(span / 6);
  g.textAlign = 'center'; g.textBaseline = 'top';
  for (let tt = Math.ceil(t0 / tStep) * tStep; tt <= now; tt += tStep) {
    const x = Math.round(X(tt)) + 0.5;
    g.strokeStyle = col('--line-soft'); g.beginPath(); g.moveTo(x, padT); g.lineTo(x, padT + ph); g.stroke();
    g.fillStyle = col('--dim'); g.fillText(clock(tt, tStep < 60000), x, padT + ph + 6);
  }
  g.strokeStyle = col('--line'); g.strokeRect(padL + 0.5, padT + 0.5, pw, ph);

  if (!pts.length) { $('chartLegend').textContent = ''; return; }

  // area + line
  const grad = g.createLinearGradient(0, padT, 0, padT + ph);
  grad.addColorStop(0, 'rgba(255,176,0,0.18)'); grad.addColorStop(1, 'rgba(255,176,0,0)');
  g.beginPath();
  pts.forEach((p, i) => (i ? g.lineTo(X(p.t), Y(p.v)) : g.moveTo(X(p.t), Y(p.v))));
  g.lineTo(X(pts[pts.length - 1].t), padT + ph); g.lineTo(X(pts[0].t), padT + ph); g.closePath();
  g.fillStyle = grad; g.fill();
  g.beginPath();
  pts.forEach((p, i) => (i ? g.lineTo(X(p.t), Y(p.v)) : g.moveTo(X(p.t), Y(p.v))));
  g.strokeStyle = col('--amber'); g.lineWidth = 1.6; g.stroke();
  const lp = pts[pts.length - 1];
  g.fillStyle = col('--amber'); g.beginPath(); g.arc(X(lp.t), Y(lp.v), 3, 0, Math.PI * 2); g.fill();

  let mn = Infinity; let mx = -Infinity;
  pts.forEach((p) => { mn = Math.min(mn, p.v); mx = Math.max(mx, p.v); });
  $('chartLegend').textContent = `${siFormat(mn, trendBase)} … ${siFormat(mx, trendBase)}  ·  Δ ${siFormat(mx - mn, trendBase)}`;

  // hover
  const tip = $('chartTip');
  if (hoverX !== null && hoverX >= padL && hoverX <= w - padR) {
    const tt = t0 + ((hoverX - padL) / pw) * span;
    let best = pts[0];
    for (const p of pts) if (Math.abs(p.t - tt) < Math.abs(best.t - tt)) best = p;
    const x = X(best.t); const y = Y(best.v);
    g.strokeStyle = col('--muted'); g.lineWidth = 1; g.setLineDash([3, 3]);
    g.beginPath(); g.moveTo(x, padT); g.lineTo(x, padT + ph); g.stroke(); g.setLineDash([]);
    g.fillStyle = col('--text'); g.beginPath(); g.arc(x, y, 3.5, 0, Math.PI * 2); g.fill();
    tip.hidden = false;
    tip.textContent = `${clock(best.t, true)}   ${siFormat(best.v, trendBase, 5)}`;
    tip.style.left = `${Math.min(x + 10, w - tip.offsetWidth - 4)}px`;
    tip.style.top = `${Math.max(4, y - 30)}px`;
  } else {
    tip.hidden = true;
  }
}

function niceStep(raw) {
  const p = 10 ** Math.floor(Math.log10(raw));
  const m = raw / p;
  return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}
function niceTime(raw) {
  const steps = [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600].map((s) => s * 1000);
  return steps.find((s) => s >= raw) || 7200000;
}
function clock(ms, secs) {
  const d = new Date(ms);
  const p = (n) => String(n).padStart(2, '0');
  return secs ? `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}` : `${p(d.getHours())}:${p(d.getMinutes())}`;
}

chart.addEventListener('mousemove', (e) => { hoverX = e.offsetX; drawChart(); });
chart.addEventListener('mouseleave', () => { hoverX = null; drawChart(); });
new ResizeObserver(() => drawChart()).observe(chart.parentElement);

// ---------------------------------------------------------------- logging
function renderLog() {
  $('recBtn').classList.toggle('on', recording);
  $('recText').textContent = recording ? t('stop') : t('record');
  $('logCount').textContent = String(log.length);
  const secs = log.length ? Math.round((log[log.length - 1].t - logStart) / 1000) : 0;
  $('logTime').textContent = `${String(Math.floor(secs / 60)).padStart(2, '0')}:${String(secs % 60).padStart(2, '0')}`;
}

$('recBtn').addEventListener('click', () => {
  recording = !recording;
  if (recording && !log.length) logStart = Date.now();
  renderLog();
});
$('clearBtn').addEventListener('click', () => { log = []; trend = []; logStart = Date.now(); renderLog(); drawChart(); });
$('exportBtn').addEventListener('click', async () => {
  if (!log.length) { toast(t('noData'), true); return; }
  const rows = ['time,elapsed_s,value,unit,value_si,unit_si,mode,flags'];
  for (const r of log) {
    rows.push([new Date(r.t).toISOString(), ((r.t - logStart) / 1000).toFixed(3), r.raw, r.unit,
      r.v.toPrecision(7), r.base, r.mode, r.flags].join(','));
  }
  const stamp = new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-');
  const path = await window.desktop.saveFile(`openscope-${stamp}.csv`, `${rows.join('\n')}\n`, [{ name: 'CSV', extensions: ['csv'] }]);
  if (path) toast(`${t('exported')}: ${path}`);
});

// ---------------------------------------------------------------- controls
document.querySelectorAll('.toggle').forEach((b) => {
  b.addEventListener('click', () => send(`MEAS:${b.dataset.flag} ${b.classList.contains('on') ? 'OFF' : 'ON'}`));
});
$('statsReset').addEventListener('click', () => send('MEAS:STAT:RESET'));
document.querySelectorAll('#screenTabs button').forEach((b) => {
  b.addEventListener('click', () => send(`SCREEN ${b.dataset.screen}`, () => { screen = b.dataset.screen; renderScreen(); }));
});
$('alert').addEventListener('click', () => {
  if (last && !last.dmm) send('SCREEN DMM', () => { screen = 'DMM'; renderScreen(); });
});
$('windowSeg').querySelectorAll('button').forEach((b) => {
  b.addEventListener('click', () => {
    windowSec = +b.dataset.window;
    $('windowSeg').querySelectorAll('button').forEach((x) => x.classList.toggle('on', x === b));
    drawChart();
  });
});
$('langBtn').addEventListener('click', () => { lang = lang === 'uk' ? 'en' : 'uk'; safeSet('lang', lang); applyLang(); });
$('connBtn').addEventListener('click', async () => {
  if (connState === 'on') { const l = link; link = null; disconnected(false); await l.close(); return; }
  connect(true);
});

$('shotBtn').addEventListener('click', async () => {
  if (!link) return;
  $('shotBtn').disabled = true;
  try {
    const bmp = await link.cmd('SCREENSHOT?', { binary: true, timeout: 15000 });
    shotBlob = new Blob([bmp], { type: 'image/bmp' });
    const img = $('shot');
    if (img.src) URL.revokeObjectURL(img.src);
    img.src = URL.createObjectURL(shotBlob);
    img.hidden = false;
    toast(t('shotHint'));
  } catch (e) {
    toast(`${t('err')}: ${e.message}`, true);
  } finally {
    $('shotBtn').disabled = connState !== 'on';
  }
});
$('shot').addEventListener('click', async () => {
  const img = $('shot');
  const c = document.createElement('canvas');
  c.width = img.naturalWidth; c.height = img.naturalHeight;
  c.getContext('2d').drawImage(img, 0, 0);
  const png = await new Promise((r) => c.toBlob(r, 'image/png'));
  const stamp = new Date().toISOString().slice(0, 19).replace(/[:T]/g, '-');
  const path = await window.desktop.saveFile(`openscope-${stamp}.png`, new Uint8Array(await png.arrayBuffer()), [{ name: 'PNG', extensions: ['png'] }]);
  if (path) toast(`${t('shotSaved')}: ${path}`);
});

$('bootBtn').addEventListener('click', async () => {
  if (!link || !window.confirm(t('bootConfirm'))) return;
  const reply = await send('BOOTLOADER CONFIRM');
  if (reply && reply.startsWith('OK')) {
    const l = link; link = null; disconnected(false);
    try { await l.close(); } catch { /* the port disappears on reset */ }
    toast(t('bootDone'));
  }
});

// ---------------------------------------------------------------- startup
if (window.desktop && window.desktop.onDeviceEvent) {
  window.desktop.onDeviceEvent((what) => {
    if (what === 'added') setTimeout(() => connect(false), 600);
  });
}
if (navigator.serial) {
  navigator.serial.addEventListener('connect', () => setTimeout(() => connect(false), 600));
}
setInterval(() => { if (connState === 'on') drawChart(); }, 1000);

applyLang();
renderScreen();
connect(false);
