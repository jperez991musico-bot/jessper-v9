// ================= Jessper · respaldo.js =================
// ⚙️ Ajustes → RESPALDO: guarda TODA tu programación en un archivo .jessper y la carga en otro
// dispositivo (celular, tablet o PC). Mismo formato en todas las versiones.
//
//   · "Programación": canciones, COMBIs, capas, patches, pads, setlist, ajustes y biblioteca (pocos KB).
//   · "Todo con sonidos": además, todas las muestras guardadas en la app (WAV, SF2, NKI importados en PC).
//
// Formato .jessper:  "JESSPER-RESPALDO-1\n" · u32 LE tamaño del JSON · JSON (UTF-8) · bloque binario de muestras
// Los instrumentos de Kontakt/SF2 escaneados desde una CARPETA en Android no copian su audio (viven en
// esa carpeta): en el otro dispositivo se re-escanea la misma librería y se vuelven a enlazar solos.
(() => {
  'use strict';
  const MAGIA = 'JESSPER-RESPALDO-1\n';
  // Datos del propio equipo que NO se copian (calibración de latencia del hardware, licencia/prueba)
  const NO_COPIAR = /(\.lat$|licen|trial|prueba|activ)/i;

  // ---------------------------------------------------------------------------------------------
  // IndexedDB directo (lectura completa de las tablas)
  // ---------------------------------------------------------------------------------------------
  const abrirDB = () => new Promise((ok, err) => { const r = indexedDB.open('stageloop'); r.onsuccess = () => ok(r.result); r.onerror = () => err(r.error); });
  async function leerTodo(store, conClaves) {
    const d = await abrirDB();
    return new Promise((ok, err) => {
      const out = [];
      const req = d.transaction(store, 'readonly').objectStore(store).openCursor();
      req.onsuccess = () => { const c = req.result; if (c) { out.push(conClaves ? [c.key, c.value] : c.value); c.continue(); } else ok(out); };
      req.onerror = () => err(req.error);
    });
  }
  async function escribir(store, pares, limpiar) {
    const d = await abrirDB();
    return new Promise((ok, err) => {
      const t = d.transaction(store, 'readwrite'), st = t.objectStore(store);
      if (limpiar) st.clear();
      for (const [k, v] of pares) k === undefined ? st.put(v) : st.put(v, k);
      t.oncomplete = () => ok();
      t.onerror = t.onabort = () => err(t.error);
    });
  }

  // ---------------------------------------------------------------------------------------------
  // Exportar
  // ---------------------------------------------------------------------------------------------
  async function crearRespaldo(conSonidos) {
    await guardarAhora();
    const datos = {};
    for (const [k, v] of await leerTodo('datos', true)) if (!NO_COPIAR.test(String(k))) datos[k] = v;
    const local = {};
    for (let i = 0; i < localStorage.length; i++) {
      const k = localStorage.key(i);
      if (k && !NO_COPIAR.test(k)) local[k] = localStorage.getItem(k);
    }
    const partes = [], muestras = [];
    let off = 0, bytes = 0;
    if (conSonidos) {
      const todas = await leerTodo('samples', false);
      for (const s of todas) {
        let bin, meta;
        if (s.kind === 'pcm' && s.pcm) { bin = new Uint8Array(s.pcm.buffer, s.pcm.byteOffset, s.pcm.byteLength); meta = { id: s.id, kind: 'pcm', sr: s.sr }; }
        else if (s.datos) { bin = new Uint8Array(s.datos); meta = { id: s.id, kind: s.kind || 'enc' }; }
        else continue;
        meta.off = off; meta.len = bin.byteLength;
        off += bin.byteLength;
        muestras.push(meta);
        partes.push(bin);
      }
      bytes = off;
    }
    const lazy = (datos.patches || []).filter(p => p.lazy).length;
    const json = new TextEncoder().encode(JSON.stringify({
      app: 'Jessper', version: 1, fecha: new Date().toISOString(), conSonidos, datos, local, muestras, lazy,
      dispositivo: window.AndroidLib ? 'android' : 'pc',
    }));
    const cab = new Uint8Array(MAGIA.length + 4);
    for (let i = 0; i < MAGIA.length; i++) cab[i] = MAGIA.charCodeAt(i);
    new DataView(cab.buffer).setUint32(MAGIA.length, json.byteLength, true);
    return { blob: new Blob([cab, json, ...partes], { type: 'application/octet-stream' }), muestras: muestras.length, bytes, lazy };
  }

  const fecha = () => { const d = new Date(), z = n => String(n).padStart(2, '0'); return `${d.getFullYear()}-${z(d.getMonth() + 1)}-${z(d.getDate())}_${z(d.getHours())}${z(d.getMinutes())}`; };
  const mb = n => (n / 1048576).toFixed(1) + ' MB';

  async function exportar(conSonidos) {
    toast(conSonidos ? 'Preparando respaldo con sonidos…' : 'Preparando respaldo…', 0);
    let r;
    try { r = await crearRespaldo(conSonidos); } catch (e) { console.error(e); toast('⚠️ No se pudo crear el respaldo: ' + e.message, 8000); return; }
    const nombre = `Jessper-${conSonidos ? 'completo' : 'programacion'}_${fecha()}.jessper`;
    const extra = (conSonidos ? ` · ${r.muestras} muestras (${mb(r.bytes)})` : '') +
      (r.lazy ? ` · ${r.lazy} instrumento(s) de carpeta: re-escanea su librería en el otro equipo` : '');
    if (window.AndroidLib && AndroidLib.saveBegin) return guardarAndroid(r.blob, nombre, extra);
    const url = URL.createObjectURL(r.blob), a = document.createElement('a');
    a.href = url; a.download = nombre;
    document.body.append(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 60000);
    toast(`✓ Respaldo descargado: ${nombre}${extra}`, 10000);
  }

  // Android: el WebView no descarga blobs → el usuario elige dónde guardar y se envía por partes
  let pendienteAndroid = null;
  function guardarAndroid(blob, nombre, extra) {
    pendienteAndroid = { blob, nombre, extra };
    AndroidLib.saveBegin(nombre);
  }
  async function enviarAndroid(ok) {
    const p = pendienteAndroid;
    pendienteAndroid = null;
    if (!p) return;
    if (!ok) { toast('Respaldo cancelado'); return; }
    const TROZO = 768 * 1024;
    try {
      for (let o = 0; o < p.blob.size; o += TROZO) {
        const u8 = new Uint8Array(await p.blob.slice(o, o + TROZO).arrayBuffer());
        let bin = '';
        for (let i = 0; i < u8.length; i += 0x8000) bin += String.fromCharCode.apply(null, u8.subarray(i, i + 0x8000));
        if (!AndroidLib.saveChunk(btoa(bin))) throw new Error('error de escritura');
        if (p.blob.size > 4 * TROZO) toast(`Guardando respaldo… ${Math.min(100, Math.round((o + TROZO) * 100 / p.blob.size))}%`, 0);
      }
      if (!AndroidLib.saveEnd()) throw new Error('no se pudo cerrar el archivo');
      toast(`✓ Respaldo guardado: ${p.nombre}${p.extra}`, 10000);
    } catch (e) {
      AndroidLib.saveEnd();
      toast('⚠️ No se pudo guardar el respaldo: ' + e.message, 8000);
    }
  }

  // ---------------------------------------------------------------------------------------------
  // Importar
  // ---------------------------------------------------------------------------------------------
  async function leerRespaldo(file) {
    const cab = new Uint8Array(await file.slice(0, MAGIA.length + 4).arrayBuffer());
    let magia = '';
    for (let i = 0; i < MAGIA.length; i++) magia += String.fromCharCode(cab[i]);
    if (magia !== MAGIA) throw new Error('No es un respaldo de Jessper (.jessper)');
    const n = new DataView(cab.buffer).getUint32(MAGIA.length, true);
    const ini = MAGIA.length + 4;
    const meta = JSON.parse(new TextDecoder().decode(await file.slice(ini, ini + n).arrayBuffer()));
    if (meta.app !== 'Jessper' || !meta.datos) throw new Error('Respaldo dañado');
    return { meta, base: ini + n };
  }

  async function importar(file) {
    let r;
    try { r = await leerRespaldo(file); } catch (e) { toast('⚠️ ' + e.message, 8000); return; }
    const { meta, base } = r;
    const nCanciones = (meta.datos.songs || []).length, nPatches = (meta.datos.patches || []).length;
    const fechaTxt = new Date(meta.fecha).toLocaleString();
    if (!confirm(`Cargar respaldo del ${fechaTxt}\n\n· ${nCanciones} canción(es)\n· ${nPatches} patch(es)\n· ${meta.conSonidos ? meta.muestras.length + ' muestras incluidas' : 'sin sonidos (solo programación)'}\n\nReemplaza la programación actual de este dispositivo. ¿Continuar?`)) return;
    try {
      if (meta.muestras && meta.muestras.length) {
        let hechas = 0, lote = [];
        for (const m of meta.muestras) {
          const buf = await file.slice(base + m.off, base + m.off + m.len).arrayBuffer();
          lote.push([undefined, m.kind === 'pcm' ? { id: m.id, kind: 'pcm', pcm: new Float32Array(buf), sr: m.sr } : { id: m.id, kind: m.kind, datos: buf }]);
          if (lote.length >= 20) { await escribir('samples', lote, false); lote = []; }
          if (++hechas % 20 === 0) toast(`Cargando sonidos… ${hechas}/${meta.muestras.length}`, 0);
        }
        if (lote.length) await escribir('samples', lote, false);
      }
      // Patches sin audio en este equipo (respaldo ligero o instrumentos de carpeta)
      const ids = new Set((await leerTodo('samples', false)).map(s => s.id));
      const sinAudio = (meta.datos.patches || []).filter(p => !p.lazy && (p.zonas || []).some(z => !ids.has(z.sampleId))).length;
      const lazy = (meta.datos.patches || []).filter(p => p.lazy).length;
      await escribir('datos', Object.entries(meta.datos), true);
      for (const [k, v] of Object.entries(meta.local || {})) try { localStorage.setItem(k, v); } catch (e) { console.warn(e); }
      let aviso = `✓ Respaldo cargado: ${nCanciones} canción(es), ${nPatches} patch(es).`;
      if (sinAudio) aviso += ` ⚠️ ${sinAudio} patch(es) sin sonido: carga el respaldo "completo" o vuelve a importar sus muestras.`;
      if (lazy) aviso += ` 📚 ${lazy} instrumento(s) de carpeta: en 📚 Biblioteca usa + Carpeta con la misma librería y se enlazan solos.`;
      sessionStorage.setItem('jessper.avisoRespaldo', aviso);
      location.reload();
    } catch (e) {
      console.error(e);
      toast('⚠️ Error al cargar el respaldo: ' + e.message, 9000);
    }
  }

  // ---------------------------------------------------------------------------------------------
  // Interfaz: sección en ⚙️ Ajustes
  // ---------------------------------------------------------------------------------------------
  const dlg = document.getElementById('dlgAjustes');
  if (dlg) {
    const sec = document.createElement('fieldset');
    sec.id = 'ajRespaldo';
    sec.style.cssText = 'border:1px solid #3a404a;border-radius:8px;margin:10px 0;padding:8px 10px';
    sec.innerHTML = `<legend><b>💾 RESPALDO · llevar a otro dispositivo</b></legend>
      <small>Guarda canciones, COMBIs, capas, patches, pads, setlist y ajustes en un archivo <b>.jessper</b>.
      Ábrelo en el celular, tablet o PC con "Cargar respaldo".</small>
      <div style="display:flex;flex-wrap:wrap;gap:6px;margin-top:8px">
        <button type="button" data-r="prog">⬇ Guardar programación</button>
        <button type="button" data-r="todo">⬇ Guardar todo con sonidos</button>
        <label class="btn" style="cursor:pointer">⬆ Cargar respaldo<input type="file" hidden></label>
      </div>`;
    sec.addEventListener('click', ev => {
      const b = ev.target.closest('button[data-r]');
      if (b) exportar(b.dataset.r === 'todo');
    });
    sec.querySelector('input').onchange = e => { const f = e.target.files[0]; e.target.value = ''; if (f) importar(f); };
    const cerrar = document.getElementById('ajCerrar');
    cerrar ? dlg.insertBefore(sec, cerrar) : dlg.append(sec);
  }

  window.JessperRespaldo = { exportar, importar, onGuardar: ok => enviarAndroid(ok) };

  const aviso = sessionStorage.getItem('jessper.avisoRespaldo');
  if (aviso) { sessionStorage.removeItem('jessper.avisoRespaldo'); setTimeout(() => toast(aviso, 15000), 800); }
})();
