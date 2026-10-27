const { contextBridge, ipcRenderer } = require('electron');

// The only native capability the page gets: a save dialog for exports.
contextBridge.exposeInMainWorld('desktop', {
  saveFile: (defaultName, data, filters) => ipcRenderer.invoke('save-file', { defaultName, data, filters }),
});
