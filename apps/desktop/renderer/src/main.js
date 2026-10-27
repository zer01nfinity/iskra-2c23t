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
import { renderConnection, renderScreenTabs } from './ui/connection.js';
import { RateMeter, renderReadout } from './ui/readout.js';
import { buildModeGrid, highlightMode } from './ui/modes.js';
import { renderStats, renderToggles } from './ui/controls.js';
import { renderLog } from './ui/logPanel.js';
import { renderSystem, showScreenshot } from './ui/device.js';
import { ChartView } from './ui/chartView.js';

const params = new URLSearchParams(location.search);
const i18n = createI18n({ storage: window.localStorage, preferred: params.get('lang') });
const t = (key) => i18n.t(key);

const session = new Session({
  serial: navigator.serial || null,
  demoPort: params.get('demo') ? () => createDemoPort() : null,
});
const trend = new TrendBuffer();
const recorder = new Recorder();
const rate = new RateMeter();
const chart = new ChartView($('chart'), trend);

let last = null;          // last reading of this session
let lastSystem = null;
let toPng = null;         // renders the shown screenshot as PNG

// ---------------------------------------------------------------- render

function renderAll() {
  renderConnection({ state: session.state, idn: session.idn, demo: session.demo }, t);
  renderScreenTabs(session.screen);
  const desc = last ? describeReading(last) : null;
  renderReadout(desc, last, rate.rate, t);
  highlightMode(last?.mode);
  renderToggles(last?.flags);
  renderStats(last?.stats);
  renderLog(recorder, t);
  renderSystem(lastSystem, t);
}

function applyLang() {
  document.documentElement.lang = i18n.lang;
  translateStatic(document, t);
  $('langBtn').textContent = i18n.lang === 'uk' ? 'EN' : 'UA';
  buildModeGrid(t, (mode) => send(cmd.setMode(mode)));
  renderAll();
}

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
    const path = await window.desktop.saveFile(name, data, filters);
    return path;
  } catch (e) {
    toast(`${t('saveFailed')}: ${e.message}`, { error: true });
    return null;
  }
}

// ---------------------------------------------------------------- session events

session
  .on('state', (state) => {
    if (state !== 'on') {
      last = null;          // never show a stale value or alert
      lastSystem = null;
      rate.reset();
    }
    renderAll();
  })
  .on('lost', () => toast(t('lost'), { error: true }))
  .on('error', (e) => toast(`${t('err')}: ${e.message}`, { error: true }))
  .on('screen', () => renderAll())
  .on('system', (sys) => {
    lastSystem = sys;
    renderSystem(sys, t);
  })
  .on('reading', (r, now) => {
    last = r;
    rate.tick(now);
    const sample = sampleOf(r, now);
    if (sample) {
      trend.push(sample.t, sample.v, sample.base);
      recorder.add(sample);
    }
    renderAll();
    chart.request();
  });

// ---------------------------------------------------------------- controls

document.querySelectorAll('.toggle').forEach((b) => {
  b.addEventListener('click', () => send(cmd.flag(b.dataset.flag, !b.classList.contains('on'))));
});
$('statsReset').addEventListener('click', () => send(cmd.statsReset()));
document.querySelectorAll('#screenTabs button').forEach((b) => {
  b.addEventListener('click', () => send(cmd.setScreen(b.dataset.screen)));
});
$('alert').addEventListener('click', () => {
  if (last && !last.dmm) send(cmd.setScreen('DMM'));
});
$('windowSeg').querySelectorAll('button').forEach((b) => {
  b.addEventListener('click', () => {
    $('windowSeg').querySelectorAll('button').forEach((x) => x.classList.toggle('on', x === b));
    chart.setWindow(+b.dataset.window);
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

$('recBtn').addEventListener('click', () => {
  recorder.toggle(Date.now());
  renderLog(recorder, t);
});
$('clearBtn').addEventListener('click', () => {
  recorder.clear(Date.now());
  trend.clear(trend.base);
  renderLog(recorder, t);
  chart.request();
});
$('exportBtn').addEventListener('click', async () => {
  if (!recorder.count) {
    toast(t('noData'), { error: true });
    return;
  }
  const path = await save(`openscope-${fileStamp()}.csv`, toCsv(recorder.rows, recorder.start), [{ name: 'CSV', extensions: ['csv'] }]);
  if (path) toast(`${t('exported')}: ${path}`);
});

$('shotBtn').addEventListener('click', async () => {
  $('shotBtn').disabled = true;
  try {
    toPng = showScreenshot(await session.screenshot());
    toast(t('shotHint'));
  } catch (e) {
    toast(`${t('err')}: ${e.message}`, { error: true });
  } finally {
    $('shotBtn').disabled = session.state !== 'on';
  }
});
$('shot').addEventListener('click', async () => {
  if (!toPng) return;
  const png = await toPng().catch(() => null);
  if (!png) return;
  const path = await save(`openscope-${fileStamp()}.png`, png, [{ name: 'PNG', extensions: ['png'] }]);
  if (path) toast(`${t('shotSaved')}: ${path}`);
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
  if (session.state === 'on') chart.request();
}, 1000);

applyLang();
session.connect();
