const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('diaryAPI', {
  chooseDirectory: () => ipcRenderer.invoke('diary:choose-directory'),
  getStatus: () => ipcRenderer.invoke('diary:get-status'),
  getConfig: () => ipcRenderer.invoke('diary:get-config'),
  updateConfig: (patch) => ipcRenderer.invoke('diary:update-config', patch),
  listEntries: () => ipcRenderer.invoke('diary:list'),
  listImages: () => ipcRenderer.invoke('diary:list-images'),
  listTrash: () => ipcRenderer.invoke('diary:list-trash'),
  importImage: (date) => ipcRenderer.invoke('diary:import-image', date),
  readEntry: (date) => ipcRenderer.invoke('diary:read', date),
  readImage: (date, source) => ipcRenderer.invoke('diary:read-image', date, source),
  writeEntry: (date, content) => ipcRenderer.invoke('diary:write', date, content),
  deleteEntry: (date) => ipcRenderer.invoke('diary:delete', date),
  restoreTrash: (id) => ipcRenderer.invoke('diary:restore-trash', id),
  searchEntries: (query) => ipcRenderer.invoke('diary:search', query),
  openDirectory: () => ipcRenderer.invoke('diary:open-directory')
});
