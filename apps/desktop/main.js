// OpenScope Desktop — Electron main process.
// The renderer talks to the meter through the Web Serial API; this process
// grants serial access to the OpenScope device only, picks it without a
// chooser, and provides native save dialogs, the always-on-top mini window,
// the local HTTP API (main/api.js) and the hand-over to the flasher
// (main/firmware.js).
const { app, BrowserWindow, ipcMain, dialog, session, screen } = require('electron');
const childProcess = require('child_process');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { createApiServer } = require('./main/api');
const { inspectImage, launchFlash } = require('./main/firmware');

const OPENSCOPE_VID = 0x2e3c;
const OPENSCOPE_PID = 0x5720;
const RENDERER = path.join(__dirname, 'renderer', 'index.html');
const RENDERER_URL = require('url').pathToFileURL(RENDERER).href;
const MINI = path.join(__dirname, 'renderer', 'mini.html');
const MINI_URL = require('url').pathToFileURL(MINI).href;
const REPO_ROOT = path.resolve(__dirname, '..', '..');
const MAX_SAVE_BYTES = 256 * 1024 * 1024;

const argValue = (name) => {
  const a = process.argv.find((x) => x.startsWith(`--${name}=`));
  return a ? a.slice(name.length + 3) : null;
};
const snapshotPath = argValue('snapshot') ? path.resolve(argValue('snapshot')) : null;
const lang = argValue('lang');
const view = argValue('view');
const demo = process.argv.includes('--demo');

function isOpenScopePort(port) {
  const vid = parseInt(port.vendorId || '0', 10);
  const pid = parseInt(port.productId || '0', 10);
  return vid === OPENSCOPE_VID && pid === OPENSCOPE_PID;
}

const fromOurPage = (url) => typeof url === 'string' && url.split('?')[0] === RENDERER_URL;
const fromMini = (url) => typeof url === 'string' && url.split('?')[0] === MINI_URL;

let mainWindow = null;
let miniWindow = null;
let lastState = { connected: false, reading: null, idn: null, system: null, screen: '' };
let pickedFirmware = null;   // only an image the user picked in the dialog can be flashed
const pendingApi = new Map();

const api = createApiServer({
  getState: () => lastState,
  runCommand: (command) => new Promise((resolve, reject) => {
    if (!mainWindow) {
      reject(new Error('app window closed'));
      return;
    }
    const id = crypto.randomUUID();
    const timer = setTimeout(() => {
      pendingApi.delete(id);
      reject(new Error('timeout'));
    }, 10000);
    pendingApi.set(id, { resolve, reject, timer });
    mainWindow.webContents.send('api-command', { id, command });
  }),
});
const isFileOrigin = (origin) => String(origin || '').startsWith('file://');

function secureSession(ses) {
  // Pick the OpenScope port without showing a chooser; nothing else is offered.
  ses.on('select-serial-port', (event, portList, _webContents, callback) => {
    event.preventDefault();
    const port = portList.find(isOpenScopePort);
    callback(port ? port.portId : '');
  });
  // Serial for the meter, notifications for the alarms; nothing else.
  const allowed = (permission) => permission === 'serial' || permission === 'notifications';
  ses.setPermissionCheckHandler((_wc, permission, origin) => allowed(permission) && isFileOrigin(origin));
  ses.setPermissionRequestHandler((wc, permission, callback) => callback(allowed(permission) && isFileOrigin(wc.getURL())));
  ses.setDevicePermissionHandler(
    (details) => details.deviceType === 'serial' && isFileOrigin(details.origin) && isOpenScopePort(details.device),
  );
}

function lockDown(win, allowed) {
  // The window only ever shows our page: no navigation (e.g. a dropped
  // .html file, which would inherit the preload API), no pop-ups.
  win.webContents.on('will-navigate', (event, url) => {
    if (!allowed(url)) event.preventDefault();
  });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-attach-webview', (event) => event.preventDefault());
}

function toggleMini() {
  if (miniWindow) {
    miniWindow.close();
    return false;
  }
  const area = screen.getPrimaryDisplay().workArea;
  miniWindow = new BrowserWindow({
    width: 300,
    height: 128,
    x: area.x + area.width - 320,
    y: area.y + 20,
    alwaysOnTop: true,
    frame: false,
    resizable: true,
    minWidth: 220,
    minHeight: 96,
    skipTaskbar: true,
    backgroundColor: '#090b0f',
    title: 'OpenScope',
    webPreferences: {
      preload: path.join(__dirname, 'preload-mini.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webviewTag: false,
    },
  });
  miniWindow.setAlwaysOnTop(true, 'floating');
  miniWindow.setVisibleOnAllWorkspaces(true);
  lockDown(miniWindow, fromMini);
  miniWindow.loadFile(MINI);
  miniWindow.webContents.once('did-finish-load', () => miniWindow?.webContents.send('state', lastState));
  miniWindow.on('closed', () => {
    miniWindow = null;
    mainWindow?.webContents.send('mini-closed');
  });
  return true;
}

function createWindow() {
  const win = new BrowserWindow({
    width: 1240,
    height: 800,
    minWidth: 1040,
    minHeight: 680,
    backgroundColor: '#090b0f',
    title: 'OpenScope Desktop',
    titleBarStyle: process.platform === 'darwin' ? 'hiddenInset' : 'default',
    show: !snapshotPath,
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webviewTag: false,
    },
  });

  lockDown(win, fromOurPage);
  mainWindow = win;
  win.on('closed', () => {
    mainWindow = null;
    miniWindow?.close();
  });

  const query = {};
  if (lang) query.lang = lang;
  if (demo) query.demo = '1';
  if (view) query.view = view;
  win.loadFile(RENDERER, { query });

  if (snapshotPath) {
    // Headless visual check: render for a while, capture, quit.
    win.webContents.once('did-finish-load', () => {
      setTimeout(async () => {
        const image = await win.webContents.capturePage();
        fs.writeFileSync(snapshotPath, image.toPNG());
        app.quit();
      }, Number(process.env.SNAPSHOT_DELAY || 6000));
    });
  }
}

ipcMain.handle('save-file', async (event, { defaultName, data, filters }) => {
  if (!fromOurPage(event.senderFrame?.url)) throw new Error('refused');
  const isText = typeof data === 'string';
  if (!isText && !(data instanceof Uint8Array)) throw new TypeError('data must be text or bytes');
  if ((isText ? Buffer.byteLength(data) : data.length) > MAX_SAVE_BYTES) throw new RangeError('file too large');
  const safeFilters = Array.isArray(filters)
    ? filters
        .filter((f) => f && typeof f.name === 'string' && Array.isArray(f.extensions))
        .map((f) => ({ name: f.name, extensions: f.extensions.filter((x) => /^[a-z0-9]{1,8}$/i.test(x)) }))
    : [];
  const parent = BrowserWindow.fromWebContents(event.sender);
  const { canceled, filePath } = await dialog.showSaveDialog(parent, {
    defaultPath: path.basename(String(defaultName || 'openscope')),
    filters: safeFilters,
  });
  if (canceled || !filePath) return null;
  await fs.promises.writeFile(filePath, isText ? data : Buffer.from(data));
  return filePath;
});

// ---- state published by the main window: mini window and API ----
ipcMain.on('publish', (event, state) => {
  if (!fromOurPage(event.senderFrame?.url) || !state || typeof state !== 'object') return;
  const prev = lastState.reading;
  lastState = {
    connected: !!state.connected,
    reading: state.reading || null,
    idn: state.idn || null,
    system: state.system || null,
    screen: String(state.screen || ''),
  };
  miniWindow?.webContents.send('state', lastState);
  if (lastState.reading && lastState.reading !== prev) api.broadcast(lastState.reading);
});

ipcMain.handle('mini-toggle', (event) => {
  if (!fromOurPage(event.senderFrame?.url)) throw new Error('refused');
  return toggleMini();
});
ipcMain.on('mini-close', (event) => {
  if (fromMini(event.senderFrame?.url)) miniWindow?.close();
});

ipcMain.handle('api-configure', async (event, { enabled, port, allowControl }) => {
  if (!fromOurPage(event.senderFrame?.url)) throw new Error('refused');
  if (!enabled) {
    await api.stop();
    return { running: false };
  }
  const p = Number(port);
  if (!Number.isInteger(p) || p < 1024 || p > 65535) throw new RangeError('port must be 1024..65535');
  return { running: true, ...(await api.start(p, { allowControl: !!allowControl })) };
});
ipcMain.on('api-command-result', (event, { id, reply, error }) => {
  if (!fromOurPage(event.senderFrame?.url)) return;
  const p = pendingApi.get(id);
  if (!p) return;
  pendingApi.delete(id);
  clearTimeout(p.timer);
  if (error) p.reject(new Error(error));
  else p.resolve(reply);
});

// ---- firmware update ----
ipcMain.handle('firmware-pick', async (event) => {
  if (!fromOurPage(event.senderFrame?.url)) throw new Error('refused');
  const parent = BrowserWindow.fromWebContents(event.sender);
  const dist = path.join(REPO_ROOT, 'dist');
  const { canceled, filePaths } = await dialog.showOpenDialog(parent, {
    defaultPath: fs.existsSync(dist) ? dist : undefined,
    filters: [{ name: 'Firmware', extensions: ['bin'] }],
    properties: ['openFile'],
  });
  pickedFirmware = null;
  if (canceled || !filePaths[0]) return null;
  const info = inspectImage(await fs.promises.readFile(filePaths[0]));
  if (info.ok) pickedFirmware = filePaths[0];
  return { ...info, name: path.basename(filePaths[0]) };
});
ipcMain.handle('firmware-flash', (event) => {
  if (!fromOurPage(event.senderFrame?.url)) throw new Error('refused');
  if (!pickedFirmware) throw new Error('pick an image first');
  const file = launchFlash({ repoRoot: REPO_ROOT, imagePath: pickedFirmware, spawn: childProcess.spawn });
  pickedFirmware = null;
  return file;
});

app.whenReady().then(() => {
  secureSession(session.defaultSession);
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => app.quit());
app.on('before-quit', () => {
  api.stop();
});
