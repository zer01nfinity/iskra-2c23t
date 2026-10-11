const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('desktop', {
  saveFile: (defaultName, data, filters) => ipcRenderer.invoke('save-file', { defaultName, data, filters }),
  onDeviceEvent: (handler) => ipcRenderer.on('device-event', (_e, what) => handler(what)),
});
