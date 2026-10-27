const { contextBridge, ipcRenderer } = require('electron');

// Native capabilities of the main window: save dialogs, the mini window,
// the local API and firmware flashing. Nothing else reaches Node.
contextBridge.exposeInMainWorld('desktop', {
  saveFile: (defaultName, data, filters) => ipcRenderer.invoke('save-file', { defaultName, data, filters }),
  publish: (state) => ipcRenderer.send('publish', state),
  toggleMini: () => ipcRenderer.invoke('mini-toggle'),
  apiConfigure: (config) => ipcRenderer.invoke('api-configure', config),
  onApiCommand: (fn) => {
    ipcRenderer.on('api-command', (_e, { id, command }) => {
      Promise.resolve(fn(command)).then(
        (reply) => ipcRenderer.send('api-command-result', { id, reply }),
        (err) => ipcRenderer.send('api-command-result', { id, error: String(err?.message || err) }),
      );
    });
  },
  pickFirmware: () => ipcRenderer.invoke('firmware-pick'),
  flashFirmware: () => ipcRenderer.invoke('firmware-flash'),
});
