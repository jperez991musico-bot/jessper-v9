// ================= Jessper · biblioteca.js =================
// Instrumentos SF2 / NKI (Kontakt 1–8) / NKM por CARPETAS, con carga perezosa.
//   · "+ Carpeta" → selector nativo de carpetas (permiso persistente) → escaneo recursivo en Kotlin/C++
//   · "+ SF2"     → selector nativo de archivo (.sf2 / .nki monolito / .nkm)
//   · Importar = solo metadatos (nombres, zonas, rutas). El audio se decodifica al ACTIVAR el patch
//     (asegurarPatch) y se libera con liberarNoUsados() como el resto de samples.
// Requiere window.AndroidLib (LibraryBridge.kt). En navegador normal no hace nada.
// Se carga DESPUÉS de app.js (usa patches, buffers, asegurarPatch, persistir, renderPatches, toast…).
(() => {
  const L = window.AndroidLib;
  if (!L) return;

  // ---------------------------------------------------------------------------------------------
  // Utilidades
  // ---------------------------------------------------------------------------------------------
  const fnv = (s, seed) => {                                  // hash estable → ids de patch/sample iguales tras re-escanear
    let h = seed >>> 0;
    for (let i = 0; i < s.length; i++) { h ^= s.charCodeAt(i); h = Math.imul(h, 16777619) >>> 0; }
    return h.toString(36);
  };
  const idDe = (pref, s) => pref + fnv(s, 2166136261) + fnv(s, 0x9747b28c);
  const base = p => String(p || '').split(/[\\/:]/).pop();
  const sinExt = n => n.replace(/\.[^.]+$/, '');
  const ESTADO = { ok: '✓', parcial: '◐', aproximado: '≈', encriptado: '🔒', monolito: '▣', no_soportado: '✗', error: '✗' };

  let indice = { archivos: {} };                              // uri → { raiz, treeUri, rel, nombre, status, message, version, n }
  db.get('datos', 'biblioteca').then(v => { if (v && v.archivos) indice = v; }).catch(() => {});
  const guardarIndice = () => db.put('datos', indice, 'biblioteca').catch(console.error);

  // ---------------------------------------------------------------------------------------------
  // Importación: un evento "archivo" por cada .sf2/.nki/.nkm indexado
  // ---------------------------------------------------------------------------------------------
  let sesion = null;

  function agregarArchivo(e) {
    const rep = e.rep || {};
    const ruta = e.rel.split('/').slice(0, -1).join('/');
    indice.archivos[e.uri] = {
      raiz: e.raiz, treeUri: e.treeUri, rel: e.rel, nombre: e.nombre, status: rep.status,
      message: rep.message, version: rep.version, n: (rep.instruments || []).length,
    };
    const previos = new Set(patches.filter(p => p.origen && p.origen.uri === e.uri).map(p => p.id));
    const nuevos = [];
    (rep.instruments || []).forEach((ins, i) => {
      const zonas = (ins.zones || []).map(z => {
        const s = rep.samples[z.s];
        if (!s) return null;
        return {
          sampleId: idDe('lib:', (s.uri || s.path) + '|' + s.off + '|' + s.offR + '|' + s.len),
          ref: { uri: s.uri || '', codec: s.codec, off: s.off, offR: s.offR, frames: s.frames, rate: s.rate, len: s.len },
          nombre: base(s.path),
          root: z.root, lo: z.lo, hi: z.hi, vlo: z.vlo, vhi: z.vhi,
          loop: !!z.loop, ls: z.ls, le: z.le,
          tune: z.tune || 0, gain: z.gain || 0,
          env: z.env || ins.env || undefined,
        };
      }).filter(Boolean);
      if (!zonas.length) return;
      // Respaldo traído de otro dispositivo: mismo instrumento (librería + ruta + índice) → conserva su id
      const previo = patches.find(p => p.lazy && p.origen && p.origen.uri !== e.uri && p.lib === e.raiz && p.origen.rel === e.rel && p.origen.i === i);
      const id = previo ? previo.id : idDe('patch:', e.uri + '#' + i);
      nuevos.push({
        id, nombre: ins.name || sinExt(e.nombre), lib: e.raiz, ruta,
        origen: { uri: e.uri, rel: e.rel, i, formato: rep.format, version: rep.version, estado: rep.status },
        lazy: true, aprox: !!ins.approx, avisos: ins.warnings || [], zonas,
      });
    });
    // Reemplaza en su sitio (mismos ids → las COMBIs que ya los usan siguen funcionando)
    for (const p of nuevos) {
      const k = patches.findIndex(x => x.id === p.id);
      if (k >= 0) patches[k] = p; else patches.push(p);
      previos.delete(p.id);
    }
    if (previos.size) patches = patches.filter(p => !previos.has(p.id));
    if (sesion) {
      sesion.patches += nuevos.length;
      if (rep.status === 'encriptado') sesion.encriptados.push(e.nombre);
      else if (rep.status === 'error' || rep.status === 'no_soportado') sesion.fallos.push(`${e.nombre}: ${rep.message}`);
    }
  }

  function finSesion(e) {
    guardarIndice();
    persistir();
    renderPatches();
    const s = sesion || { patches: 0, encriptados: [], fallos: [] };
    let txt = `✓ ${e.raiz}: ${e.total} archivo(s) · ${s.patches} patch(es)`;
    if (e.aprox) txt += ` · ${e.aprox} con mapeo aproximado (≈)`;
    if (s.encriptados.length) txt += ` · 🔒 ${s.encriptados.length} encriptado(s) de Native Access, omitidos`;
    if (s.fallos.length) txt += ` · ✗ ${s.fallos.length} no se pudieron leer`;
    if (s.fallos.length === 1 && !s.patches) txt = `✗ ${s.fallos[0]}`;          // un solo archivo: muestra el motivo
    else if (s.encriptados.length && !s.patches && !s.fallos.length)
      txt = `🔒 ${s.encriptados[0]}: protegido por Native Access (encriptado). Solo abre en Kontakt`;
    toast(txt, 12000);
    if (s.fallos.length || s.encriptados.length)
      console.warn('[Biblioteca] Omitidos:\n' + [...s.encriptados.map(n => n + ': encriptado'), ...s.fallos].join('\n'));
    sesion = null;
  }

  // ---------------------------------------------------------------------------------------------
  // Carga perezosa de muestras al activar un patch
  // ---------------------------------------------------------------------------------------------
  let reqSig = 1;
  const pendientes = new Map();

  function bufferDesdePcm(e) {                               // Web Audio sin motor nativo
    const bin = atob(e.b64), n = bin.length >> 1, i16 = new Int16Array(n);
    for (let i = 0; i < n; i++) i16[i] = (bin.charCodeAt(2 * i) | (bin.charCodeAt(2 * i + 1) << 8)) << 16 >> 16;
    const ch = e.ch, fr = Math.max(1, e.frames);
    const buf = new AudioBuffer({ length: fr, sampleRate: e.sr, numberOfChannels: ch });
    for (let c = 0; c < ch; c++) {
      const d = buf.getChannelData(c);
      for (let i = 0; i < fr && i * ch + c < n; i++) d[i] = i16[i * ch + c] / 32768;
    }
    return buf;
  }

  function recibirMuestra(e) {
    const pend = pendientes.get(e.req);
    if (!pend) return;
    if (!e.ok) { pend.errores.push(e.err || 'error'); return; }
    const buf = e.b64 ? bufferDesdePcm(e)
      : { nativo: true, sampleRate: e.sr, numberOfChannels: e.ch, length: e.frames, duration: e.frames / e.sr };
    buffers.set(e.id, buf);
    pend.bytes += e.frames * e.ch * 4;
    pend.ok++;
    if (pend.p.aprox && e.le > e.ls && e.ls >= 0)            // mapeo aproximado: usa el loop del propio WAV
      for (const z of pend.p.zonas) if (z.sampleId === e.id && !z.loop) { z.loop = true; z.ls = e.ls; z.le = e.le; }
    if (pend.ok % 8 === 0) toast(`Cargando ${pend.p.nombre}… ${pend.ok}/${pend.total}`, 0);
  }

  async function cargarPerezoso(p) {
    const vistos = new Set(), lista = [];
    const nativo = AudioBridge.nativeActive;
    for (const z of p.zonas) {
      if (!z.ref || buffers.has(z.sampleId) || vistos.has(z.sampleId)) continue;
      vistos.add(z.sampleId);
      lista.push({ id: z.sampleId, num: nativo ? AudioBridge.numeroDe(z.sampleId) : 0, ...z.ref });
    }
    if (!lista.length) return;
    const req = reqSig++;
    await new Promise(res => {
      pendientes.set(req, { res, p, total: lista.length, ok: 0, bytes: 0, errores: [] });
      toast(`Cargando ${p.nombre} (${lista.length} muestras)…`, 0);
      L.loadSamples(JSON.stringify(lista), req, !nativo);
    });
    const pend = pendientes.get(req);
    pendientes.delete(req);
    const mb = (pend.bytes / 1048576).toFixed(1);
    if (pend.errores.length) {
      console.warn('[Biblioteca] ' + p.nombre + ':\n' + pend.errores.join('\n'));
      toast(`⚠️ ${p.nombre}: ${pend.ok}/${pend.total} muestras (${mb} MB) · ${pend.errores[0]}`, 7000);
    } else {
      toast(`✓ ${p.nombre}: ${pend.ok} muestras · ${mb} MB en RAM${p.aprox ? ' · mapeo aproximado' : ''}`);
    }
  }

  const asegurarAnterior = asegurarPatch;
  asegurarPatch = async function (pid) {                      // app.js la llama al asignar patch / cambiar de canción
    const p = patchPorId(pid);
    if (p && p.lazy) return cargarPerezoso(p);
    return asegurarAnterior(pid);
  };

  // ---------------------------------------------------------------------------------------------
  // Eventos que envía LibraryBridge.kt
  // ---------------------------------------------------------------------------------------------
  window.JessperLib = {
    onEvent(txt) {
      let e;
      try { e = JSON.parse(txt); } catch (err) { console.error('[Biblioteca] evento ilegible', err); return; }
      switch (e.tipo) {
        case 'inicio': sesion = { patches: 0, encriptados: [], fallos: [] }; toast(`Buscando instrumentos en ${e.raiz}…`, 0); break;
        case 'progreso': toast(`Indexando ${e.hechos + 1}/${e.total}: ${base(e.archivo)}`, 0); break;
        case 'archivo': agregarArchivo(e); break;
        case 'fin': finSesion(e); break;
        case 'muestra': recibirMuestra(e); break;
        case 'cargado': { const p = pendientes.get(e.req); if (p) p.res(); break; }
        case 'error': toast('⚠️ ' + e.msg, 7000); sesion = null; break;
        case 'cancelado': toast('Importación cancelada'); break;
        case 'aviso': toast(e.msg, e.ms ?? 6000); break;
        case 'permiso':
          if (esperandoPermiso) { esperandoPermiso = false; if (e.ok) abrirExplorador(''); else toast('Sin permiso de archivos: usa el selector de Android', 7000); }
          break;
        case 'xml': console.log('[Biblioteca] XML de ' + e.uri + '\n' + e.xml); toast('XML en la consola (chrome://inspect)'); break;
      }
    },
    abrir: () => abrirPanel(),
  };

  // ---------------------------------------------------------------------------------------------
  // Botones: "+ Carpeta" y "+ SF2" usan los selectores nativos (SAF) en vez de <input type=file>
  // ---------------------------------------------------------------------------------------------
  function interceptar(inputId, fn, texto) {
    const inp = $(inputId);
    const lab = inp && inp.closest('label');
    if (!lab) return;
    if (texto) lab.firstChild.nodeValue = texto;
    lab.addEventListener('click', ev => { ev.preventDefault(); ev.stopPropagation(); fn(); }, true);
  }
  interceptar('inCarpeta', () => abrirExplorador(''));
  interceptar('inSf2', () => L.pickFile(ajustes.oct ?? 1), '+ SF2/NKI');

  // Cualquier otro selector de SF2/NKI de la página (p. ej. el "+ SF2/NKI" de panel.js) se desvía al
  // selector nativo, aunque se abra con input.click() desde un botón.
  const esSelectorInstrumento = inp => {
    if (!inp || inp.type !== 'file' || inp.webkitdirectory) return false;
    const txt = (inp.accept + ' ' + inp.id + ' ' + (inp.closest('label')?.textContent || '')).toLowerCase();
    return /nki|nkm|sf2|kontakt/.test(txt);
  };
  document.addEventListener('click', ev => {
    const t = ev.target;
    const inp = t instanceof HTMLInputElement ? t : t.closest?.('label')?.querySelector('input[type=file]');
    if (!esSelectorInstrumento(inp)) return;
    ev.preventDefault();
    ev.stopPropagation();
    L.pickFile(ajustes.oct ?? 1);
  }, true);

  // Respaldo: si algún código llama a importarSF2(File) con un NKI/NKM, se envía al lector nativo.
  const importarSF2Viejo = importarSF2;
  importarSF2 = async function (file) {
    if (!file || !/\.(nki|nkm)$/i.test(file.name)) return importarSF2Viejo(file);
    if (file.size > 60 * 1048576) { toast('Archivo muy grande para este botón: usa + Carpeta', 7000); return; }
    toast('Leyendo ' + file.name + '…', 0);
    const url = String(await new Promise((ok, err) => {
      const r = new FileReader();
      r.onload = () => ok(r.result);
      r.onerror = () => err(r.error);
      r.readAsDataURL(file);
    }));
    L.importBytes(file.name, url.slice(url.indexOf(',') + 1), ajustes.oct ?? 1);
  };

  const fila = document.querySelector('.importar');
  if (fila) {
    const b = document.createElement('button');
    b.className = 'btn';
    b.textContent = '📚 Biblioteca';
    b.title = 'Carpetas importadas, re-escanear y estado de cada archivo';
    b.onclick = () => abrirPanel();
    fila.append(b);
  }

  // ---------------------------------------------------------------------------------------------
  // Panel: Carpeta → subcarpeta → archivo → presets (con estado de cada archivo)
  // ---------------------------------------------------------------------------------------------
  const css = document.createElement('style');
  css.textContent = `
    #bibPanel{position:fixed;inset:0;z-index:9999;background:rgba(0,0,0,.6);display:flex;align-items:center;justify-content:center}
    #bibPanel .caja{background:#1e2126;color:#eee;width:min(720px,96vw);max-height:90vh;overflow:auto;border-radius:10px;padding:12px;font:14px sans-serif}
    #bibPanel h3{margin:4px 0 8px;display:flex;gap:8px;align-items:center}
    #bibPanel h3 span{flex:1}
    #bibPanel button{background:#2b3038;color:#eee;border:1px solid #3a404a;border-radius:6px;padding:6px 10px;margin-left:4px}
    #bibPanel details{margin:4px 0 4px 6px;border-left:2px solid #333;padding-left:8px}
    #bibPanel summary{cursor:pointer;padding:3px 0}
    #bibPanel .arch{display:flex;gap:6px;align-items:baseline;padding:3px 0}
    #bibPanel .arch small{color:#9aa;display:block}
    #bibPanel .pre{padding:4px 8px;margin:2px 0 2px 18px;background:#262a31;border-radius:5px;cursor:pointer}
    #bibPanel .pre:active{background:#f0a35e;color:#000}`;
  document.head.append(css);

  function asignar(p) {                                        // mismo flujo que tocar un patch en la lista
    if (!selCelda) { toast('Primero toca una celda (CH) de la cuadrícula'); return; }
    const { c, ch } = selCelda, s = cancion();
    guardarHist();
    while (s.combis.length <= c) s.combis.push(nuevaCombi());
    const prev = s.combis[c].capas[ch];
    s.combis[c].capas[ch] = { patchId: p.id, lo: prev?.lo ?? 0, hi: prev?.hi ?? 127, vol: prev?.vol ?? 0.8, tr: prev?.tr ?? 0 };
    persistir(); renderCombis(); renderEditor();
    asegurarPatch(p.id).then(() => { activarCombi(c); toast(`✓ ${p.nombre} en CH${ch + 1}`); });
  }

  // ---------------------------------------------------------------------------------------------
  // Explorador de carpetas propio: navega el almacenamiento (incluida la carpeta compartida de
  // Windows en BlueStacks) y escanea la carpeta elegida. Requiere "Acceso a todos los archivos".
  // ---------------------------------------------------------------------------------------------
  let esperandoPermiso = false;

  function abrirExplorador(ruta) {
    document.getElementById('bibPanel')?.remove();
    const panel = document.createElement('div');
    panel.id = 'bibPanel';
    const sel = '<button data-acc="saf">Usar el selector de Android</button>';
    if (!L.hasFileAccess()) {
      panel.innerHTML = `<div class="caja"><h3><span>Elegir carpeta</span><button data-acc="cerrar">✕</button></h3>
        <p>Para ver tus carpetas (también las de Windows en BlueStacks), Jessper necesita el permiso
        <b>"Acceso a todos los archivos"</b>. Se pide una sola vez.</p>
        <p><button data-acc="permiso">Activar permiso</button> ${sel}</p></div>`;
    } else {
      let info;
      try { info = JSON.parse(L.listDir(ruta)); } catch (err) { info = { ok: false, err: String(err) }; }
      let cuerpo;
      if (!info.ok) cuerpo = `<p>⚠️ ${esc(info.err || 'No se pudo abrir')}</p><p><button data-ir="">Volver al inicio</button></p>`;
      else if (info.raices) cuerpo = info.raices.map(r => `<div class="pre" data-ir="${esc(r.ruta)}">${esc(r.nombre)}<br><small>${esc(r.ruta)}</small></div>`).join('')
        || '<p>No se encontró almacenamiento accesible.</p>';
      else cuerpo = `<p><small>${esc(info.ruta)}</small></p>
        <p><button data-ir="${esc(info.padre)}">⬆ Subir</button> <button data-ir="">🏠 Inicio</button>
        <button data-acc="usar" data-ruta="${esc(info.ruta)}">✓ Usar "${esc(info.nombre)}"${info.instrumentos ? ` (${info.instrumentos} aquí)` : ''}</button></p>
        ${info.dirs.map(d => `<div class="pre" data-ir="${esc(info.ruta + '/' + d)}">📁 ${esc(d)}</div>`).join('') || '<p><small>Sin subcarpetas</small></p>'}`;
      panel.innerHTML = `<div class="caja"><h3><span>Elegir carpeta de la librería</span>${sel}<button data-acc="cerrar">✕</button></h3>
        <small>Entra a la carpeta de tu librería (la que tiene los .nki y Samples) y toca ✓ Usar.</small>${cuerpo}</div>`;
    }
    panel.addEventListener('click', ev => {
      if (ev.target === panel) { panel.remove(); return; }
      const ir = ev.target.closest('[data-ir]');
      if (ir) { abrirExplorador(ir.dataset.ir); return; }
      const b = ev.target.closest('button');
      if (!b) return;
      if (b.dataset.acc === 'cerrar') panel.remove();
      else if (b.dataset.acc === 'permiso') { esperandoPermiso = true; L.requestFileAccess(); }
      else if (b.dataset.acc === 'saf') { panel.remove(); L.pickFolder(ajustes.oct ?? 1); }
      else if (b.dataset.acc === 'usar') { panel.remove(); L.scanPath(b.dataset.ruta, ajustes.oct ?? 1); }
    });
    document.body.append(panel);
  }

  function abrirPanel() {
    document.getElementById('bibPanel')?.remove();
    let carpetas = [];
    try { carpetas = JSON.parse(L.folders()); } catch (err) { carpetas = []; }
    const porRaiz = new Map();
    for (const [uri, a] of Object.entries(indice.archivos)) {
      if (!porRaiz.has(a.raiz)) porRaiz.set(a.raiz, []);
      porRaiz.get(a.raiz).push({ uri, ...a });
    }
    const presetsDe = uri => patches.filter(p => p.origen && p.origen.uri === uri);
    const arbol = lista => {                                  // agrupa por subcarpeta
      const dirs = new Map();
      for (const a of lista) {
        const d = a.rel.split('/').slice(0, -1).join('/') || '·';
        if (!dirs.has(d)) dirs.set(d, []);
        dirs.get(d).push(a);
      }
      return [...dirs.entries()].sort((x, y) => x[0].localeCompare(y[0])).map(([d, as]) => `
        <details ${dirs.size < 4 ? 'open' : ''}><summary>📁 ${esc(d)} <small>(${as.length})</small></summary>
          ${as.sort((x, y) => x.nombre.localeCompare(y.nombre)).map(a => `
            <div class="arch"><b>${ESTADO[a.status] || '?'}</b><div>${esc(a.nombre)}
              <small>${esc(a.version || '')} · ${esc(a.message || '')}</small></div></div>
            ${presetsDe(a.uri).map(p => `<div class="pre" data-id="${esc(p.id)}">${p.aprox ? '≈ ' : ''}${esc(p.nombre)} · ${p.zonas.length} zonas</div>`).join('')}
          `).join('')}
        </details>`).join('');
    };
    const raices = new Set([...carpetas.map(c => c.nombre), ...porRaiz.keys()]);
    const html = [...raices].sort().map(r => {
      const c = carpetas.find(x => x.nombre === r);
      return `<details open><summary><b>📚 ${esc(r)}</b>
          ${c ? `<button data-acc="scan" data-uri="${esc(c.uri)}">Re-escanear</button><button data-acc="quitar" data-uri="${esc(c.uri)}" data-raiz="${esc(r)}">Quitar</button>` : ''}
        </summary>${arbol(porRaiz.get(r) || [])}</details>`;
    }).join('') || '<p>Aún no hay carpetas. Usa <b>+ Carpeta</b> y elige la carpeta de tu librería (por ejemplo "Cumbia Norteña").</p>';

    const panel = document.createElement('div');
    panel.id = 'bibPanel';
    panel.innerHTML = `<div class="caja"><h3><span>Biblioteca · SF2 / NKI / NKM</span>
        <button data-acc="carpeta">+ Carpeta</button><button data-acc="cerrar">✕</button></h3>
        <small>✓ completo · ◐ parcial · ≈ mapeo aproximado (Kontakt 4.2.2–8) · 🔒 encriptado (Native Access) · ✗ no legible</small>
        ${html}</div>`;
    panel.addEventListener('click', ev => {
      if (ev.target === panel) { panel.remove(); return; }
      const pre = ev.target.closest('.pre');
      if (pre) { const p = patchPorId(pre.dataset.id); if (p) { panel.remove(); asignar(p); } return; }
      const b = ev.target.closest('button');
      if (!b) return;
      ev.preventDefault();
      if (b.dataset.acc === 'cerrar') panel.remove();
      else if (b.dataset.acc === 'carpeta') { panel.remove(); abrirExplorador(''); }
      else if (b.dataset.acc === 'scan') { panel.remove(); L.rescan(b.dataset.uri, ajustes.oct ?? 1); }
      else if (b.dataset.acc === 'quitar') {
        if (!confirm(`¿Quitar "${b.dataset.raiz}" y sus patches?`)) return;
        L.forget(b.dataset.uri);
        const uris = new Set(Object.entries(indice.archivos).filter(([, a]) => a.treeUri === b.dataset.uri).map(([u]) => u));
        uris.forEach(u => delete indice.archivos[u]);
        const fuera = patches.filter(p => p.origen && uris.has(p.origen.uri));
        fuera.forEach(p => songs.forEach(s => s.combis.forEach(cb => { for (const ch in cb.capas) if (cb.capas[ch].patchId === p.id) delete cb.capas[ch]; })));
        patches = patches.filter(p => !(p.origen && uris.has(p.origen.uri)));
        guardarIndice(); persistir(); renderPatches(); renderCombis(); liberarNoUsados();
        panel.remove();
        toast(`Quitada ${b.dataset.raiz}`);
      }
    });
    document.body.append(panel);
  }
})();
