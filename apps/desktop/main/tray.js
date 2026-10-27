// Menu-bar widget: the current reading next to an icon in the macOS menu bar
// (tray area elsewhere) and, on click, a small panel with the connection,
// battery, the reading and quick controls. The panel never talks to the meter
// itself: its commands go through the main window's session like the HTTP
// API's, and only the ones below are accepted.

// Commands the panel may send. Everything else (KEY, BOOTLOADER, ARB, ...) is refused.
const TRAY_COMMANDS = [
  /^SCREEN (DMM|SCOPE|GEN)$/,
  /^MEAS:MODE (AUTO|DCV|ACV|RES|DIODE|CAP|LIVE|TEMP|AC10A|DC10A|ACMA|DCMA)$/,
  /^MEAS:(HOLD|REL|LOCK) (ON|OFF)$/,
  /^MEAS:STAT:RESET$/,
  /^MEAS:TOL\?$/,
  /^GEN\?$/,
  /^GEN:WAVE (SINE|SQUARE|TRI|SAW|NOISE|DC|ARB)$/,
  /^GEN:FREQ \d{1,7}(\.\d{1,3})?[kKM]?$/,
  /^GEN:AMP \d(\.\d)?$/,
  /^GEN:DUTY \d{1,3}$/,
  /^GEN:OUT (ON|OFF)$/,
  /^SCOPE:(RUN|STOP)$/,
  /^SCOPE:RUN\?$/,
  /^LOG\?$/,
  /^LOG:(START( \d{1,4})?|STOP)$/,
  /^SYS\?$/,
];

function allowedTrayCommand(command) {
  return typeof command === 'string' && command.length <= 40 && TRAY_COMMANDS.some((re) => re.test(command));
}

// Short text for the menu bar: "12.35 V", "OPEN", "SCOPE", "—" (no device).
function trayTitle(state) {
  if (!state || !state.connected) return ' —';
  const r = state.reading;
  if (state.screen && state.screen !== 'DMM') return ` ${state.screen === 'SCOPE' ? 'OSC' : state.screen}`;
  if (!r || !r.value) return ' ···';
  let value = String(r.value);
  const n = Number(value);
  if (Number.isFinite(n) && /^-?\d+(\.\d+)?$/.test(value)) {
    // keep at most 4 significant digits so the menu bar text stays narrow
    const digits = value.replace(/^-/, '').replace('.', '').replace(/^0+/, '').length;
    if (digits > 4 && value.includes('.')) {
      const decimals = Math.max(0, value.split('.')[1].length - (digits - 4));
      value = n.toFixed(decimals);
    }
  }
  const unit = prettyUnit(r.unit);
  const flags = r.flags?.hold ? ' H' : '';
  return ` ${value}${unit ? ` ${unit}` : ''}${flags}`;
}

const UNITS = { MV: 'mV', V: 'V', OHM: 'Ω', KOHM: 'kΩ', MOHM: 'MΩ', UA: 'µA', MA: 'mA', A: 'A', NF: 'nF', UF: 'µF', MF: 'mF', F: 'F', C: '°C', DEGC: '°C' };
function prettyUnit(unit) {
  const u = String(unit || '').toUpperCase();
  return UNITS[u] || String(unit || '');
}

// Panel position: centred under the tray icon, kept inside the work area.
function panelPosition(trayBounds, workArea, size) {
  let x = Math.round(trayBounds.x + trayBounds.width / 2 - size.width / 2);
  let y = trayBounds.y + trayBounds.height + 4;
  if (y + size.height > workArea.y + workArea.height) {
    y = trayBounds.y - size.height - 4;   // tray at the bottom (Windows taskbar)
  }
  x = Math.min(Math.max(x, workArea.x + 8), workArea.x + workArea.width - size.width - 8);
  y = Math.max(y, workArea.y);
  return { x, y };
}

// 16x16 menu-bar icon: a scope trace in a frame, drawn as a template image
// (black + alpha; macOS tints it for light and dark menu bars).
function iconBitmap(scale = 1) {
  const n = 16 * scale;
  const buf = Buffer.alloc(n * n * 4);
  const put = (x, y) => {
    for (let dy = 0; dy < scale; ++dy) {
      for (let dx = 0; dx < scale; ++dx) {
        const i = ((y * scale + dy) * n + (x * scale + dx)) * 4;
        buf[i + 3] = 255;
      }
    }
  };
  for (let i = 1; i < 15; ++i) {
    put(i, 1);
    put(i, 14);
    put(1, i);
    put(14, i);
  }
  const wave = [9, 7, 5, 4, 5, 7, 9, 11, 12, 11, 9];
  for (let i = 0; i < wave.length; ++i) {
    put(3 + i, wave[i]);
  }
  return { buf, width: n, height: n };   // BGRA with only alpha set: black
}

function createTray({ Tray, BrowserWindow, nativeImage, screen, panelPath, preloadPath, lockDown, getState }) {
  const image = nativeImage.createEmpty();
  for (const scale of [1, 2]) {
    const { buf, width, height } = iconBitmap(scale);
    image.addRepresentation({ scaleFactor: scale, width, height, buffer: buf });
  }
  image.setTemplateImage(true);
  const tray = new Tray(image);
  tray.setToolTip('OpenScope');
  let panel = null;
  const size = { width: 340, height: 470 };

  const send = (extra) => panel?.webContents.send('state', { ...getState(), ...extra });

  const createPanel = () => {
    panel = new BrowserWindow({
      ...size,
      show: false,
      frame: false,
      resizable: false,
      movable: false,
      fullscreenable: false,
      skipTaskbar: true,
      alwaysOnTop: true,
      transparent: false,
      backgroundColor: '#0d1015',
      webPreferences: { preload: preloadPath, contextIsolation: true, nodeIntegration: false, sandbox: true, webviewTag: false },
    });
    panel.setVisibleOnAllWorkspaces(true, { visibleOnFullScreen: true });
    lockDown(panel);
    panel.loadFile(panelPath);
    panel.on('blur', () => {
      if (!panel?.webContents.isDevToolsOpened()) panel?.hide();
    });
    panel.on('closed', () => { panel = null; });
    panel.webContents.on('did-finish-load', () => send({ refresh: true }));
  };

  const toggle = () => {
    if (!panel) createPanel();
    if (panel.isVisible()) {
      panel.hide();
      return;
    }
    const bounds = tray.getBounds();
    const display = screen.getDisplayNearestPoint({ x: bounds.x, y: bounds.y });
    const pos = panelPosition(bounds, display.workArea, size);
    panel.setPosition(pos.x, pos.y, false);
    send({ refresh: true });   // the panel re-reads GEN? / LOG? when it opens
    panel.show();
    panel.focus();
  };

  tray.on('click', toggle);
  tray.on('right-click', toggle);

  return {
    update(state) {
      tray.setTitle(trayTitle(state), { fontType: 'monospacedDigit' });
      tray.setToolTip(state.connected ? `OpenScope · ${state.idn?.version || ''}` : 'OpenScope · прилад не підключено');
      if (panel?.isVisible()) send();
    },
    isPanel(webContents) {
      return !!panel && webContents === panel.webContents;
    },
    hidePanel() { panel?.hide(); },
    // Visual check (--tray-snapshot): the panel as PNG bytes.
    async capture() {
      if (!panel) createPanel();
      await new Promise((resolve) => (panel.webContents.isLoading() ? panel.webContents.once('did-finish-load', resolve) : resolve()));
      send({ refresh: true });
      panel.showInactive();
      await new Promise((resolve) => setTimeout(resolve, 1500));
      return (await panel.webContents.capturePage()).toPNG();
    },
    destroy() {
      panel?.destroy();
      tray.destroy();
    },
  };
}

module.exports = { allowedTrayCommand, trayTitle, panelPosition, iconBitmap, createTray, prettyUnit };
