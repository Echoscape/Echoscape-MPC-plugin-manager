const { contextBridge, ipcRenderer } = require('electron');
const path = require('path');
contextBridge.exposeInMainWorld('echoscapeNative', {
  bundledBase: 'app://store/',
  join: (...p) => path.join(...p),
  pickFolder: () => ipcRenderer.invoke('pick'),
  resolveDrive: p => ipcRenderer.invoke('resolve', p),
  drives: () => ipcRenderer.invoke('drives'),
  exists: p => ipcRenderer.invoke('exists', p),
  list: p => ipcRenderer.invoke('list', p),
  readText: p => ipcRenderer.invoke('readText', p),
  readBytes: p => ipcRenderer.invoke('readBytes', p),
  pickTarget: title => ipcRenderer.invoke('pickTarget', title),
  write: (p, bytes) => ipcRenderer.invoke('write', p, bytes),
  mkdir: p => ipcRenderer.invoke('mkdir', p),
  remove: p => ipcRenderer.invoke('remove', p),
});
