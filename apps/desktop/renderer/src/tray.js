// Menu-bar panel: connection, reading and quick controls. State comes from
// the main window (which owns the serial port); commands go back through the
// main process, which only passes the ones in main/tray.js.
import { describeReading } from './meter.js';
import { parseGen, parseLog } from './protocol/replies.js';

const $ = (id) => document.getElementById(id);

const TEXT = {
  uk: {
    on: 'Прилад підключено', off: 'Прилад не підключено', demo: 'Демо-прилад',
    screen: 'Екран приладу', dmm: 'МУЛЬТИМЕТР', scope: 'ОСЦИЛОГРАФ', gen: 'ГЕНЕРАТОР',
    meter: 'Мультиметр', lock: 'ДІАПАЗОН', reset: 'СКИНУТИ', generator: 'Генератор', output: 'ВИХІД',
    quick: 'Швидко', log: 'ЗАПИС', open: 'ВІДКРИТИ', mini: 'МІНІ', quit: 'ВИЙТИ',
    noReading: 'немає показань', battery: 'батарея', charging: 'заряджається',
    logOff: 'журнал вимкнено', logOn: (n, s) => `пише: ${n} вим., ${s} с`, otherScreen: 'на приладі інший екран',
    badFreq: 'частота: 1…2000000, можна 1k, 2.5M',
  },
  en: {
    on: 'Meter connected', off: 'Meter not connected', demo: 'Demo meter',
    screen: 'Meter screen', dmm: 'MULTIMETER', scope: 'SCOPE', gen: 'GENERATOR',
    meter: 'Multimeter', lock: 'RANGE', reset: 'RESET', generator: 'Generator', output: 'OUTPUT',
    quick: 'Quick', log: 'LOG', open: 'OPEN', mini: 'MINI', quit: 'QUIT',
    noReading: 'no reading', battery: 'battery', charging: 'charging',
    logOff: 'logger off', logOn: (n, s) => `recording: ${n} samples, ${s} s`, otherScreen: 'another screen on the meter',
    badFreq: 'frequency: 1…2000000, 1k, 2.5M allowed',
  },
};
const MODES = ['DCV', 'ACV', 'RES', 'DIODE', 'CAP', 'TEMP', 'DCMA', 'AUTO'];
const MODE_LABEL = { DCV: 'V⎓', ACV: 'V~', RES: 'Ω', DIODE: '▶|', CAP: '⊣⊢', TEMP: '°C', DCMA: 'mA', AUTO: 'AUTO' };

let state = { connected: false };
let lang = 'uk';
let gen = null;
let log = null;
let scopeRunning = null;
const t = (key, ...args) => {
  const v = (TEXT[lang] || TEXT.uk)[key];
  return typeof v === 'function' ? v(...args) : v;
};

function message(text, ok = false) {
  $('msg').textContent = text || '';
  $('msg').classList.toggle('ok', ok);
}

async function command(text) {
  try {
    const reply = await window.tray.command(text);
    message('');
    return reply;
  } catch (e) {
    message(String(e.message || e).replace(/^Error invoking remote method 'tray-command': (Error: )?/, ''));
    return null;
  }
}

async function refreshDevice() {
  if (!state.connected) return;
  const g = parseGen(await command('GEN?') || '');
  if (g) gen = g;
  const l = parseLog(await command('LOG?') || '');
  if (l) log = l;
  const run = await command('SCOPE:RUN?');
  scopeRunning = run === null ? null : run.trim() === '1';
  render();
}

function translate() {
  document.documentElement.lang = lang;
  document.querySelectorAll('[data-t]').forEach((el) => { el.textContent = t(el.dataset.t); });
}

function renderReading() {
  const r = state.connected ? state.reading?.raw : null;
  if (!r) {
    $('mode').textContent = '—';
    $('value').textContent = '----';
    $('value').className = 'value';
    $('unit').textContent = '';
    $('flags').textContent = '';
    $('aux').textContent = state.connected ? t('noReading') : '';
    return;
  }
  const d = describeReading(r);
  $('mode').textContent = d.title;
  $('value').textContent = d.text;
  $('value').className = `value ${d.tone || ''}`;
  $('unit').textContent = d.unit;
  $('flags').textContent = [r.flags.hold && 'HOLD', r.flags.rel && 'REL', r.flags.lock && 'LOCK'].filter(Boolean).join(' ');
  $('aux').textContent = !r.dmm ? t('otherScreen')
    : d.aux?.key === 'db' ? `${d.aux.args.dbv.toFixed(2)} dBV` : (state.reading?.alarm || '');
}

function render() {
  const connected = !!state.connected;
  const conn = $('conn');
  conn.classList.toggle('on', connected && !state.demo);
  conn.classList.toggle('demo', connected && !!state.demo);
  $('connText').textContent = !connected ? t('off') : state.demo ? t('demo') : t('on');
  const sys = state.system;
  const parts = [];
  if (connected && state.idn) parts.push(`${state.idn.model || 'F2C23T'} ${state.idn.hw || ''} ${state.idn.version || ''}`.trim());
  if (connected && sys?.batteryPct != null) parts.push(`${t('battery')} ${sys.batteryPct}%${sys.charging ? ` ⚡ ${t('charging')}` : ''}`);
  $('device').textContent = parts.join(' · ') || '—';

  renderReading();
  document.querySelectorAll('#screens button').forEach((b) => {
    b.classList.toggle('on', connected && state.screen === b.dataset.screen);
    b.disabled = !connected;
  });
  const flags = state.reading?.raw?.flags || {};
  document.querySelectorAll('#dmmBox [data-flag]').forEach((b) => {
    b.classList.toggle('on', !!flags[b.dataset.flag.toLowerCase()]);
  });
  document.querySelectorAll('#modes button').forEach((b) => {
    b.classList.toggle('on', state.reading?.raw?.mode === b.dataset.mode);
  });
  document.querySelectorAll('button:not([data-action])').forEach((b) => {
    if (b.closest('#screens') === null) b.disabled = !connected;
  });
  document.querySelectorAll('select, input').forEach((el) => { el.disabled = !connected; });

  $('genOut').classList.toggle('on', !!gen?.output);
  $('genInfo').textContent = gen ? `${gen.wave} · ${formatHz(gen.freqHz)} · ${gen.ampVolts} V` : '';
  if (gen && document.activeElement !== $('genWave')) $('genWave').value = gen.wave;
  $('scopeRun').classList.toggle('on', !!scopeRunning);
  $('scopeRun').textContent = scopeRunning ? 'OSC ▶ RUN' : 'OSC ■ STOP';   // state; a click toggles it
  $('logBtn').classList.toggle('on', !!log?.active);
  $('logInfo').textContent = !log ? '' : log.active ? t('logOn', log.samples, log.intervalS) : t('logOff');
}

function formatHz(hz) {
  if (hz >= 1e6) return `${+(hz / 1e6).toFixed(3)} MHz`;
  if (hz >= 1e3) return `${+(hz / 1e3).toFixed(3)} kHz`;
  return `${hz} Hz`;
}

// ---------------------------------------------------------------- controls

$('modes').append(...MODES.map((mode) => {
  const b = document.createElement('button');
  b.dataset.mode = mode;
  b.textContent = MODE_LABEL[mode];
  b.title = mode;
  b.addEventListener('click', () => command(`MEAS:MODE ${mode}`));
  return b;
}));
document.querySelectorAll('#screens button').forEach((b) => {
  b.addEventListener('click', () => command(`SCREEN ${b.dataset.screen}`));
});
document.querySelectorAll('#dmmBox [data-flag]').forEach((b) => {
  b.addEventListener('click', () => command(`MEAS:${b.dataset.flag} ${b.classList.contains('on') ? 'OFF' : 'ON'}`));
});
$('statsReset').addEventListener('click', () => command('MEAS:STAT:RESET'));
$('genOut').addEventListener('click', async () => {
  await command(`GEN:OUT ${gen?.output ? 'OFF' : 'ON'}`);
  refreshDevice();
});
$('genApply').addEventListener('click', async () => {
  const f = $('genFreq').value.trim();
  if (f && !/^\d{1,7}(\.\d{1,3})?[kKM]?$/.test(f)) {
    message(t('badFreq'));
    return;
  }
  await command(`GEN:WAVE ${$('genWave').value}`);
  if (f) await command(`GEN:FREQ ${f}`);
  refreshDevice();
});
$('genFreq').addEventListener('keydown', (e) => {
  if (e.key === 'Enter') $('genApply').click();
});
$('scopeRun').addEventListener('click', async () => {
  await command(scopeRunning ? 'SCOPE:STOP' : 'SCOPE:RUN');
  refreshDevice();
});
$('logBtn').addEventListener('click', async () => {
  await command(log?.active ? 'LOG:STOP' : 'LOG:START');
  refreshDevice();
});
document.querySelectorAll('[data-action]').forEach((b) => {
  b.addEventListener('click', () => window.tray.action(b.dataset.action));
});
window.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') window.tray.action('hide');
});

let wasConnected = false;
let lastScreen = '';
window.tray.onState((s) => {
  state = s || { connected: false };
  if (state.lang && state.lang !== lang) {
    lang = state.lang === 'en' ? 'en' : 'uk';
    translate();
  }
  if (!state.connected) {
    gen = null;
    log = null;
    scopeRunning = null;
  } else if (!wasConnected || state.screen !== lastScreen || state.refresh) {
    refreshDevice();
  }
  wasConnected = !!state.connected;
  lastScreen = state.screen;
  render();
});

translate();
render();
