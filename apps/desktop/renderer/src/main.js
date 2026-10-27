// OpenScope Desktop — wiring of session, state and views.

import { Session } from './session.js';
import { createDemoPort } from './transport/demo.js';
import { cmd } from './protocol/commands.js';
import { describeReading, sampleOf } from './meter.js';
import { TrendBuffer } from './trend.js';
import { Recorder, fileStamp, toCsv } from './logger.js';
import { createI18n } from './i18n.js';
import { $, translateStatic } from './ui/dom.js';
import { toast } from './ui/toast.js';
import { renderConnection } from './ui/connection.js';
import { RateMeter, renderReadout } from './ui/readout.js';
import { buildModeGrid, highlightMode } from './ui/modes.js';
import { renderStats, renderToggles } from './ui/controls.js';
import { renderLog } from './ui/logPanel.js';
import { ChartView } from './ui/chartView.js';
import { Views } from './ui/views.js';
import { AlarmsPanel, beep } from './ui/alarmsPanel.js';
import { ScopeView } from './ui/scopeView.js';
import { GenView } from './ui/genView.js';
import { PanelView } from './ui/panelView.js';
import { TestsView } from './ui/testsView.js';
import { SystemView } from './ui/systemView.js';
import { StatsView } from './ui/statsView.js';
import { ServoPanel } from './ui/servoPanel.js';
import { ArbPanel } from './ui/arbPanel.js';
import { BatteryPanel } from './ui/batteryPanel.js';

const params = new URLSearchParams(location.search);
const storage = (() => {
  try {
    return window.localStorage;
  } catch {
    return null;
  }
})();
const i18n = createI18n({ storage, preferred: params.get('lang') });
const t = (key) => i18n.t(key);
const desktop = window.desktop || {
  saveFile: async () => null, publish: () => {}, toggleMini: async () => false, apiConfigure: async () => ({ running: false }),
  scpiConfigure: async () => ({ running: false }), mqttConfigure: async () => ({ state: 'off' }), onMqttStatus: () => {},
  onApiCommand: () => {}, pickFirmware: async () => null, flashFirmware: async () => null,
};

const session = new Session({
  serial: navigator.serial || null,
  demoPort: params.get('demo') ? () => createDemoPort() : null,
});
const trend = new TrendBuffer();
const recorder = new Recorder();
const rate = new RateMeter();
const chart = new ChartView($('chart'), trend);

let last = null;          // last reading of this session
let lastSample = null;
let lastSystem = null;
let startViewSent = false;   // --view=...: move the meter there once connected

async function send(text) {
  try {
    return await session.send(text);
  } catch (e) {
    toast(`${t('err')}: ${e.message}`, { error: true });
    return null;
  }
}

async function save(name, data, filters) {
  try {
    return await desktop.saveFile(name, data, filters);
  } catch (e) {
    toast(`${t('saveFailed')}: ${e.message}`, { error: true });
    return null;
  }
}

const shared = { session, t, toast, save, storage };
const alarms = new AlarmsPanel({ t, toast, storage });
const scope = new ScopeView(shared);
const gen = new GenView(shared);
const panel = new PanelView(shared);
const tests = new TestsView(shared);
const system = new SystemView({ ...shared, desktop, onBeforeFlash: () => session.disconnect() });
const stats = new StatsView({ trend, chart, t });
const servo = new ServoPanel({ gen, t, toast });
const arb = new ArbPanel({ gen, session, t, toast });
const battery = new BatteryPanel({ t, toast, save, beep: () => beep(false) });

const views = new Views({
  setScreen: (screen) => send(cmd.setScreen(screen)),
  onShow: (view) => {
    scope.show(view === 'SCOPE');
    panel.show(view === 'PANEL');
    system.show(view === 'SYSTEM');
    if (view === 'GEN') gen.refresh();
    if (view === 'DMM') stats.request();
    if (view === 'GEN') arb.render();
  },
});

// ---------------------------------------------------------------- render

function publish() {
  desktop.publish({
    connected: session.state === 'on',
    demo: !!session.demo,
    lang: i18n.lang,
    idn: session.idn,
    system: lastSystem,
    screen: session.screen,
    reading: last ? {
      t: lastSample?.t ?? Date.now(),
      value: last.value,
      unit: last.unit,
      mode: last.mode,
      flags: last.flags,
      dmm: last.dmm,
      v: lastSample?.v ?? null,
      base: lastSample?.base ?? '',
      alarm: alarms.alarm.config.enabled ? alarms.alarm.state : '',
      raw: last,
    } : null,
  });
}

function renderDmm() {
  const desc = last ? describeReading(last) : null;
  renderReadout(desc, last, rate.rate, t);
  highlightMode(last?.mode);
  renderToggles(last?.flags);
  renderStats(last?.stats);
  renderLog(recorder, t);
}

function renderAll() {
  renderConnection({ state: session.state, idn: session.idn, demo: session.demo }, t);
  renderDmm();
  tests.renderButtons();
  system.render();
  arb.render();
}

function applyLang() {
  document.documentElement.lang = i18n.lang;
  translateStatic(document, t);
  $('langBtn').textContent = i18n.lang === 'uk' ? 'EN' : 'UA';
  buildModeGrid(t, (mode) => send(cmd.setMode(mode)));
  scope.renderTable();
  gen.renderOut();
  alarms.render();
  servo.render();
  scope.renderAnalysis();
  scope.renderRefs();
  system.renderApi();
  renderAll();
}

// ---------------------------------------------------------------- session events

session
  .on('state', (state) => {
    if (state !== 'on') {
      last = null;          // never show a stale value or alert
      lastSample = null;
      lastSystem = null;
      rate.reset();
      scope.setLive(false);
      panel.setLive(false);
    } else {
      if (params.get('view') && !startViewSent) {
        startViewSent = true;
        views.select(params.get('view'));
      }
      if (views.current === 'GEN') gen.refresh();
      if (views.current === 'PANEL') panel.show(true);
      scope.syncDemoSignal();
    }
    renderAll();
    publish();
  })
  .on('lost', () => toast(t('lost'), { error: true }))
  .on('error', (e) => toast(`${t('err')}: ${e.message}`, { error: true }))
  .on('screen', (screen) => {
    views.deviceChanged(screen);
    publish();
  })
  .on('system', (sys) => {
    lastSystem = sys;
    system.setSystem(sys);
  })
  .on('reading', (r, now) => {
    last = r;
    rate.tick(now);
    const sample = sampleOf(r, now);
    lastSample = sample;
    if (sample) {
      trend.push(sample.t, sample.v, sample.base);
      recorder.add(sample);
    }
    alarms.update(sample);
    tests.onReading(r);
    if (sample) battery.onSample(sample);
    if (views.current === 'DMM') {
      renderDmm();
      stats.request();
    }
    publish();
  });

// Commands from local programs: the HTTP API and the SCPI socket (enabled
// in the System tab). Block replies (WAVE? ...) are passed on as bytes.
desktop.onApiCommand(async (command, { binary = false } = {}) => {
  if (!binary) return session.send(command);
  try {
    return await session.block(command);
  } catch (e) {
    throw new Error(String(e.message).replace(/^ERR\s*/, ''));
  }
});

// ---------------------------------------------------------------- multimeter controls

document.querySelectorAll('.toggle').forEach((b) => {
  b.addEventListener('click', () => send(cmd.flag(b.dataset.flag, !b.classList.contains('on'))));
});
$('statsReset').addEventListener('click', () => send(cmd.statsReset()));
$('alert').addEventListener('click', () => {
  if (last && !last.dmm) send(cmd.setScreen('DMM'));
});
$('windowSeg').querySelectorAll('button').forEach((b) => {
  b.addEventListener('click', () => {
    $('windowSeg').querySelectorAll('button').forEach((x) => x.classList.toggle('on', x === b));
    chart.setWindow(+b.dataset.window);
    stats.request();
  });
});
$('langBtn').addEventListener('click', () => {
  i18n.setLang(i18n.lang === 'uk' ? 'en' : 'uk');
  applyLang();
});
$('connBtn').addEventListener('click', () => {
  if (session.state === 'on') session.disconnect();
  else session.connect({ interactive: true });
});
$('miniBtn').addEventListener('click', () => desktop.toggleMini());

$('recBtn').addEventListener('click', () => {
  recorder.toggle(Date.now());
  renderLog(recorder, t);
});
$('markBtn').addEventListener('click', () => {
  const note = $('markText').value.trim() || `#${recorder.marks + 1}`;
  if (!recorder.mark(note)) {
    toast(t('notRecording'), { error: true });
    return;
  }
  trend.mark(Date.now(), note);
  $('markText').value = '';
  toast(`${t('markAdded')}: ${note}`);
});
$('markText').addEventListener('keydown', (e) => {
  if (e.key === 'Enter') $('markBtn').click();
});
$('clearBtn').addEventListener('click', () => {
  recorder.clear(Date.now());
  trend.clear(trend.base);
  renderLog(recorder, t);
  stats.request();
});
$('exportBtn').addEventListener('click', async () => {
  if (!recorder.count) {
    toast(t('noData'), { error: true });
    return;
  }
  const path = await save(`openscope-${fileStamp()}.csv`, toCsv(recorder.rows, recorder.start), [{ name: 'CSV', extensions: ['csv'] }]);
  if (path) toast(`${t('exported')}: ${path}`);
});

$('bootBtn').addEventListener('click', async () => {
  if (!session.caps.bootloader) {
    toast(t('bootUnsupported'), { error: true });
    return;
  }
  if (!window.confirm(t('bootConfirm'))) return;
  try {
    await session.enterBootloader();
    toast(t('bootDone'));
  } catch (e) {
    toast(`${t('err')}: ${e.message}`, { error: true });
  }
});

// ---------------------------------------------------------------- startup

// Reconnect when the meter is plugged in (or switched on) again.
navigator.serial?.addEventListener('connect', () => setTimeout(() => session.connect(), 600));
setInterval(() => {
  if (session.state === 'on' && views.current === 'DMM') stats.request();
}, 1000);

views.show(params.get('view') || 'DMM');
if (params.get('smode')) scope.setMode(params.get('smode'));
if (params.get('cmode')) stats.setMode(params.get('cmode'));
applyLang();
session.connect();
