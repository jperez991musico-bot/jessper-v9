// ================= Jessper · desktop/main.js (Electron) =================
// Abre la app web de Jessper (assets/Jessper, copiada a ./web) como programa de Windows.
//   · Protocolo propio app:// con origen seguro → IndexedDB, Web Audio y Web MIDI funcionan
//     igual que en Chrome; los datos quedan en %APPDATA%/Jessper.
//   · Permisos de MIDI concedidos sin preguntar; audio sin bloqueo de autoplay.
//   · En PC los NKI los lee nki.js (no hay módulo Android).
const { app, BrowserWindow, protocol, net, session, Menu, shell, ipcMain } = require('electron');
const fs = require('fs');
const path = require('path');
const { pathToFileURL } = require('url');

const WEB = path.join(__dirname, 'web');
const PERMITIDOS = new Set(['midi', 'midiSysex', 'media', 'fullscreen', 'clipboard-sanitized-write', 'clipboard-read']);

protocol.registerSchemesAsPrivileged([
  { scheme: 'app', privileges: { standard: true, secure: true, supportFetchAPI: true, stream: true, corsEnabled: true } },
]);
app.commandLine.appendSwitch('autoplay-policy', 'no-user-gesture-required');

let ventana = null;

// ---------- Muestras de Kontakt: búsqueda en disco junto al .nki ----------
const ES_AUDIO = /\.(wav|ncw|aiff?)$/i, ES_PROT = /\.(nicnt|nkx|nkc|nkr)$/i;
const permitidas = new Set();                          // solo se leen rutas que se listaron antes

async function listar(raiz, max = 40000) {
  const out = [];
  const pila = [[raiz, 0]];
  let vistos = 0;
  while (pila.length && vistos < max) {
    const [dir, prof] = pila.pop();
    let ents;
    try { ents = await fs.promises.readdir(dir, { withFileTypes: true }); } catch (e) { continue; }
    for (const e of ents) {
      vistos++;
      if (e.name.startsWith('.') || e.name === '__MACOSX') continue;
      const full = path.join(dir, e.name);
      if (e.isDirectory()) { if (prof < 10) pila.push([full, prof + 1]); continue; }
      if (ES_AUDIO.test(e.name) || ES_PROT.test(e.name)) out.push({ ruta: full, nombre: e.name, rel: path.relative(raiz, full).split(path.sep).join('/') });
    }
  }
  return out;
}

ipcMain.handle('jessper:listar', async (e, rutaInstrumento) => {
  if (typeof rutaInstrumento !== 'string' || !rutaInstrumento) return { raiz: '', archivos: [] };
  const dir = path.dirname(rutaInstrumento);
  // La librería suele ser: <Librería>/Instruments/x.nki + <Librería>/Samples/…
  let raiz = /^instrument/i.test(path.basename(dir)) ? path.dirname(dir) : dir;
  let archivos = await listar(raiz);
  if (!archivos.some(a => ES_AUDIO.test(a.nombre)) && path.dirname(raiz) !== raiz && raiz.split(path.sep).length > 3) {
    raiz = path.dirname(raiz);
    archivos = await listar(raiz);
  }
  for (const a of archivos) permitidas.add(a.ruta);
  return { raiz: path.basename(raiz), archivos: archivos.map(a => ({ ruta: a.ruta, nombre: a.nombre, rel: path.basename(raiz) + '/' + a.rel })) };
});

ipcMain.handle('jessper:leer', async (e, ruta) => {
  if (!permitidas.has(ruta)) throw new Error('Ruta no permitida');
  return fs.promises.readFile(ruta);
});

function crearVentana() {
  ventana = new BrowserWindow({
    width: 1366,
    height: 820,
    minWidth: 900,
    minHeight: 560,
    backgroundColor: '#15171b',
    title: 'Jessper',
    icon: path.join(__dirname, 'build', 'icon.png'),
    autoHideMenuBar: true,
    webPreferences: { contextIsolation: true, sandbox: true, backgroundThrottling: false, preload: path.join(__dirname, 'preload.js') },
  });
  ventana.loadURL('app://jessper/index.html');
  // Enlaces externos (licencia, ayuda) en el navegador del sistema
  ventana.webContents.setWindowOpenHandler(({ url }) => {
    if (/^https?:\/\//i.test(url)) shell.openExternal(url);
    return { action: 'deny' };
  });
  ventana.webContents.on('will-navigate', (e, url) => {
    if (!url.startsWith('app://')) { e.preventDefault(); if (/^https?:\/\//i.test(url)) shell.openExternal(url); }
  });
  // F11 pantalla completa · Ctrl+Shift+I herramientas (para ver los avisos [NKI] de la consola)
  ventana.webContents.on('before-input-event', (e, input) => {
    if (input.type !== 'keyDown') return;
    if (input.key === 'F11') { ventana.setFullScreen(!ventana.isFullScreen()); e.preventDefault(); }
    else if (input.control && input.shift && input.key.toLowerCase() === 'i') { ventana.webContents.toggleDevTools(); e.preventDefault(); }
  });
  ventana.on('closed', () => { ventana = null; });
}

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  app.on('second-instance', () => {
    if (!ventana) return;
    if (ventana.isMinimized()) ventana.restore();
    ventana.focus();
  });

  app.whenReady().then(() => {
    // app://jessper/<ruta> → archivo dentro de ./web (sin salir de la carpeta)
    protocol.handle('app', req => {
      let rel = decodeURIComponent(new URL(req.url).pathname);
      if (rel === '/' || rel === '') rel = '/index.html';
      const archivo = path.normalize(path.join(WEB, rel));
      if (archivo !== WEB && !archivo.startsWith(WEB + path.sep)) return new Response('Prohibido', { status: 403 });
      return net.fetch(pathToFileURL(archivo).toString());
    });
    session.defaultSession.setPermissionRequestHandler((wc, permiso, responder) => responder(PERMITIDOS.has(permiso)));
    session.defaultSession.setPermissionCheckHandler((wc, permiso) => PERMITIDOS.has(permiso));
    Menu.setApplicationMenu(null);
    crearVentana();
    app.on('activate', () => { if (!ventana) crearVentana(); });
  });

  app.on('window-all-closed', () => app.quit());
}
