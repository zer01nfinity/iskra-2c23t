// OpenScope Desktop — Electron main process.
// The renderer talks to the device through the Web Serial API; this process
// only picks the OpenScope port automatically, grants serial permission and
// provides native save dialogs.
const { app, BrowserWindow, ipcMain, dialog, session } = require('electron');
const fs = require('fs');
const path = require('path');

const OPENSCOPE_VID = 0x2e3c;
const OPENSCOPE_PID = 0x5720;

const snapshotArg = process.argv.find((a) => a.startsWith('--snapshot='));
const snapshotPath = snapshotArg ? path.resolve(snapshotArg.split('=')[1]) : null;
const langArg = process.argv.find((a) => a.startsWith('--lang='));
const demo = process.argv.includes('--demo');

function isOpenScopePort(port) {
  const vid = parseInt(port.vendorId || '0', 10);
  const pid = parseInt(port.productId || '0', 10);
  const serial = port.serialNumber || '';
  return (vid === OPENSCOPE_VID && pid === OPENSCOPE_PID) || serial.startsWith('OS0');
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
    },
  });

  const ses = win.webContents.session;

  // Choose the OpenScope port without showing a chooser.
  ses.on('select-serial-port', (event, portList, _webContents, callback) => {
    event.preventDefault();
    const port = portList.find(isOpenScopePort);
    callback(port ? port.portId : '');
  });
  ses.on('serial-port-added', (_e, port) => {
    if (isOpenScopePort(port)) win.webContents.send('device-event', 'added');
  });
  ses.on('serial-port-removed', (_e, port) => {
    if (isOpenScopePort(port)) win.webContents.send('device-event', 'removed');
  });
  ses.setPermissionCheckHandler((_wc, permission) => permission === 'serial');
  ses.setDevicePermissionHandler((details) => details.deviceType === 'serial');

  const query = {};
  if (langArg) query.lang = langArg.split('=')[1];
  if (demo) query.demo = '1';
  win.loadFile(path.join(__dirname, 'renderer', 'index.html'), { query });

  if (snapshotPath) {
    // Headless visual check: render for a few seconds, capture, quit.
    win.webContents.once('did-finish-load', () => {
      setTimeout(async () => {
        const image = await win.webContents.capturePage();
        fs.writeFileSync(snapshotPath, image.toPNG());
        app.quit();
      }, Number(process.env.SNAPSHOT_DELAY || 6000));
    });
  }
}

ipcMain.handle('save-file', async (_e, { defaultName, data, filters }) => {
  const { canceled, filePath } = await dialog.showSaveDialog({ defaultPath: defaultName, filters });
  if (canceled || !filePath) return null;
  fs.writeFileSync(filePath, typeof data === 'string' ? data : Buffer.from(data));
  return filePath;
});

app.whenReady().then(() => {
  createWindow();
  app.on('activate', () => {
    if (BrowserWindow.getAllWindows().length === 0) createWindow();
  });
});

app.on('window-all-closed', () => app.quit());
