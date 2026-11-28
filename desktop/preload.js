// ================= Jessper · desktop/preload.js =================
// Puente seguro para nki.js: en el programa de Windows, al elegir un .nki se conoce su ruta real
// y se buscan sus muestras en el disco (como en Android), sin pedir la carpeta.
const { contextBridge, ipcRenderer, webUtils } = require('electron');

contextBridge.exposeInMainWorld('JessperPC', {
  // Ruta en disco de un File elegido con <input type="file"> ('' si no se puede)
  rutaDe: file => { try { return webUtils.getPathForFile(file) || ''; } catch (e) { return ''; } },
  // Audio (.wav/.ncw/.aif) y marcas de protección alrededor del instrumento
  listarMuestras: rutaInstrumento => ipcRenderer.invoke('jessper:listar', rutaInstrumento),
  // Bytes de una muestra listada
  leer: ruta => ipcRenderer.invoke('jessper:leer', ruta),
});
