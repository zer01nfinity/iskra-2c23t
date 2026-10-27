// OpenScope Desktop — Electron main process.
// The renderer talks to the meter through the Web Serial API; this process
// grants serial access to the OpenScope device only, picks it without a
// chooser, and provides native save dialogs.
const { app, BrowserWindow, ipcMain, dialog, session } = require('electron');
const fs = require('fs');
const path = require('path');

const OPENSCOPE_VID = 0x2e3c;
const OPENSCOPE_PID = 0x5720;
const RENDERER = path.join(__dirname, 'renderer', 'index.html');
const RENDERER_URL = require('url').pathToFileURL(RENDERER).href;
const MAX_SAVE_BYTES = 256 * 1024 * 1024;

const argValue = (name) => {
  const a = process.argv.find((x) => x.startsWith(`--${name}=`));
  return a ? a.slice(name.length + 3) : null;
};
const snapshotPath = argValue('snapshot') ? path.resolve(argValue('snapshot')) : null;
const lang = argValue('lang');
const demo = process.argv.includes('--demo');

function isOpenScopePort(port) {
  const vid = parseInt(port.vendorId || '0', 10);
  const pid = parseInt(port.productId || '0', 10);
  return vid === OPENSCOPE_VID && pid === OPENSCOPE_PID;
}

const fromOurPage = (url) => typeof url === 'string' && url.split('?')[0] === RENDERER_URL;
const isFileOrigin = (origin) => String(origin || '').startsWith('file://');

function secureSession(ses) {
  // Pick the OpenScope port without showing a chooser; nothing else is offered.
  ses.on('select-serial-port', (event, portList, _webContents, callback) => {
    event.preventDefault();
    const port = portList.find(isOpenScopePort);
    callback(port ? port.portId : '');
  });
  ses.setPermissionCheckHandler((_wc, permission, origin) => permission === 'serial' && isFileOrigin(origin));
  ses.setPermissionRequestHandler((_wc, permission, callback) => callback(permission === 'serial'));
  ses.setDevicePermissionHandler(
    (details) => details.deviceType === 'serial' && isFileOrigin(details.origin) && isOpenScopePort(details.device),
  );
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

  // The window only ever shows our page: no navigation (e.g. a dropped
  // .html file, which would inherit the preload API), no pop-ups.
  win.webContents.on('will-navigate', (event, url) => {
    if (!fromOurPage(url)) event.preventDefault();
  });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-attach-webview', (event) => event.preventDefault());

  const query = {};
  if (lang) query.lang = lang;
  if (demo) query.demo = '1';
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

app.whenReady().then(() => {
  secureSession(session.defaultSession);
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => app.quit());
