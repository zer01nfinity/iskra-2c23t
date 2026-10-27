const { contextBridge, ipcRenderer } = require('electron');

// The menu-bar panel: state from the main window, a short list of commands
// (checked again in the main process) and window actions.
contextBridge.exposeInMainWorld('tray', {
  onState: (fn) => ipcRenderer.on('state', (_e, state) => fn(state)),
  command: (text) => ipcRenderer.invoke('tray-command', String(text)),
  action: (name) => ipcRenderer.send('tray-action', String(name)),
});
