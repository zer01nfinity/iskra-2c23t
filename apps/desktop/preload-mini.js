const { contextBridge, ipcRenderer } = require('electron');

// The mini window only receives readings.
contextBridge.exposeInMainWorld('mini', {
  onState: (fn) => ipcRenderer.on('state', (_e, state) => fn(state)),
  close: () => ipcRenderer.send('mini-close'),
});
