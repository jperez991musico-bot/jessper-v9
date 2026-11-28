// ================= Jessper · pads.js =================
// Botón naranja (▦) de la barra: muestra/oculta una columna con 10 PADS de muestras WAV a la derecha.
//  · Toca un pad para disparar su muestra. Toca ⚙ y luego un pad (o mantenlo pulsado) para configurarlo:
//    nombre, color, archivo WAV, modo (disparo / mantener / bucle) y volumen.
//  · Los pads suenan por el canal 9 (fuera del mixer), así no dependen del volumen ni los efectos de CH1–CH8.
// Se carga DESPUÉS de app.js. Config en ajustes.pads; los WAV en IndexedDB ('datos' → padwav:N).
(() => {
  if (window.__padsListo) return;
  window.__padsListo = true;

  const CANAL = 8;                                       // canal 9 del motor (índice 8)
  const N = 10;
  const COLORES = ['#c9a227', '#3fae4e', '#1fa59a', '#2f6fd0', '#8e44c9', '#e0407a', '#e08a2b', '#c4423f', '#3fd3c6', '#5c5fd6'];
  const MODOS = { one: 'Disparo', hold: 'Mantener', loop: 'Bucle (on/off)' };

  const main = document.querySelector('main'), btn = document.getElementById('btnPads');
  if (!main || !btn) return;

  // ---------- Estado ----------
  const porDefecto = i => ({ n: '', c: i % COLORES.length, m: 'one', v: 0.9, wav: false, f: '' });
  function pads() {
    if (!Array.isArray(ajustes.pads)) ajustes.pads = [];
    for (let i = 0; i < N; i++) ajustes.pads[i] = Object.assign(porDefecto(i), ajustes.pads[i]);
    return ajustes.pads;
  }
  const guardar = () => { if (typeof persistir === 'function') persistir(); };
  const voz = Array(N).fill(null);
  let editando = false;

  // ---------- Audio: canal propio ----------
  let salida = null;
  function canal() {
    if (salida) return salida;
    salida = new GainNode(ctx, { gain: 1 });
    salida.connect(master);
    AudioBridge.setCanalExtra(CANAL, salida);
    return salida;
  }
  const idBuf = i => 'pad:' + i;

  async function cargarWav(i) {                            // lee de IndexedDB y decodifica
    try {
      const reg = await db.get('datos', 'padwav:' + i);
      if (!reg || !reg.data) return false;
      const buf = await ctx.decodeAudioData(reg.data.slice(0));
      buffers.set(idBuf(i), buf);
      return true;
    } catch (e) { console.error('[pads] no pude cargar el WAV del pad', i + 1, e); return false; }
  }
  async function ponerWav(i, file) {
    const ab = await file.arrayBuffer();
    const buf = await ctx.decodeAudioData(ab.slice(0));
    await db.put('datos', { nombre: file.name, data: ab }, 'padwav:' + i);
    quitarVoz(i, 0.02);
    buffers.set(idBuf(i), buf);
    const p = pads()[i];
    p.wav = true; p.f = file.name;
    if (!p.n) p.n = file.name.replace(/\.[^.]+$/, '').slice(0, 24);
    guardar(); pintar();
  }
  async function quitarWav(i) {
    quitarVoz(i, 0.02);
    buffers.delete(idBuf(i));
    await db.del('datos', 'padwav:' + i).catch(() => {});
    const p = pads()[i]; p.wav = false; p.f = '';
    guardar(); pintar();
  }

  // ---------- Disparo ----------
  function quitarVoz(i, r = 0.05) {
    const v = voz[i];
    if (v) { AudioBridge.stopSample(v, r); voz[i] = null; marcar(i, false); }
  }
  function iniciar(i) {
    const p = pads()[i], buf = buffers.get(idBuf(i));
    if (!p.wav || !buf) { abrirCfg(i); return false; }
    canal();
    if (p.m === 'loop' && voz[i]) { quitarVoz(i, 0.12); return false; }   // segundo toque = parar
    quitarVoz(i, 0.02);                                                    // re-disparo limpio
    const v = AudioBridge.playSample(idBuf(i), {
      rate: 1, gain: p.v, ch: CANAL,
      loop: p.m === 'loop', ls: 0, le: buf.length,
      onEnd: () => { todas.delete(v); if (voz[i] === v) { voz[i] = null; marcar(i, false); } },
    });
    if (!v) return false;
    todas.add(v);
    voz[i] = v;
    marcar(i, true);
    return true;
  }
  const soltar = i => { if (pads()[i].m === 'hold') quitarVoz(i, 0.15); };

  // ---------- Interfaz ----------
  const css = document.createElement('style');
  css.textContent = `
    #padsCol{flex:0 0 auto;width:clamp(86px,15vw,124px);display:flex;flex-direction:column;gap:6px;padding:6px 6px 6px 0;min-height:0}
    #padsCol.oculto{display:none!important}
    #padsCfg{height:42px;flex:0 0 auto;font-size:18px;padding:0;background:#2a2d34}
    #padsCfg.activo{background:var(--naranja);color:#1b1d21;border-color:var(--naranja)}
    #padsLista{flex:1;min-height:0;overflow-y:auto;display:flex;flex-direction:column;gap:6px;scrollbar-width:none;-webkit-overflow-scrolling:touch}
    #padsLista::-webkit-scrollbar{display:none}
    .pad{position:relative;flex:0 0 auto;height:clamp(54px,10.5vh,74px);min-height:54px;width:100%;display:block;text-align:left;padding:6px 8px;
      background:var(--c);border:2px solid transparent;border-radius:7px;color:#fff;overflow:hidden;touch-action:none;
      -webkit-user-select:none;user-select:none;-webkit-touch-callout:none}
    .pad.vacio{background:#2a2d34;color:#8d929c;border:2px dashed #3a3e46}
    .pad i{position:absolute;top:4px;left:7px;font-style:normal;font-size:11px;font-weight:800;opacity:.9}
    .pad em{position:absolute;top:4px;right:6px;font-style:normal;font-size:9px;opacity:.8}
    .pad b{position:absolute;left:8px;right:6px;bottom:6px;font-size:clamp(10px,1.5vw,12.5px);line-height:1.1;font-weight:700;text-align:left;
      white-space:normal;overflow:hidden;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical}
    .pad.on{border-color:#fff;filter:brightness(1.35)}
    #padsCol.editando .pad{border-color:var(--naranja);border-style:dashed}
    #dlgPad{width:min(92vw,380px)}
    #dlgPad h3{margin-bottom:8px}
    #dlgPad .fila{display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin:8px 0}
    #dlgPad .fila>*{flex:1}
    #dlgPad .arch{font-size:11.5px;color:var(--sub);word-break:break-all;flex:1 1 100%}
    #dlgPad .col{display:flex;gap:6px;flex-wrap:wrap}
    #dlgPad .col button{width:30px;height:30px;padding:0;border-radius:50%;flex:0 0 auto;border:2px solid transparent}
    #dlgPad .col button.sel{border-color:#fff}
    #dlgPad input[type=range]{accent-color:var(--naranja);padding:0;height:28px}
  `;
  document.head.appendChild(css);

  const col = document.createElement('aside');
  col.id = 'padsCol'; col.className = 'oculto';
  col.innerHTML = '<button id="padsCfg" title="Configurar pads">⚙</button><div id="padsLista"></div>';
  main.appendChild(col);
  const lista = col.querySelector('#padsLista'), cfgBtn = col.querySelector('#padsCfg');

  function pintar() {
    const P = pads();
    lista.innerHTML = P.map((p, i) => `
      <button class="pad${p.wav ? '' : ' vacio'}${voz[i] ? ' on' : ''}" data-i="${i}" style="--c:${COLORES[p.c % COLORES.length]}">
        <i>${i + 1}</i><em>${p.wav ? (p.m === 'loop' ? '⟲' : '▶') : '+'}</em>
        <b>${(p.n || (p.wav ? p.f : 'Vacío')).replace(/[<>&]/g, '')}</b></button>`).join('');
  }
  function marcar(i, on) {
    const el = lista.querySelector(`.pad[data-i="${i}"]`);
    if (el) el.classList.toggle('on', on);
  }

  // Disparo inmediato al tocar (pointerdown); pulsación larga = configurar
  let largo = null, ignorarSoltar = false;
  lista.addEventListener('pointerdown', ev => {
    const el = ev.target.closest('.pad');
    if (!el) return;
    const i = +el.dataset.i;
    ev.preventDefault();
    ignorarSoltar = false;
    if (editando) { abrirCfg(i); ignorarSoltar = true; return; }
    clearTimeout(largo);
    largo = setTimeout(() => { ignorarSoltar = true; quitarVoz(i, 0.05); abrirCfg(i); }, 700);
    iniciar(i);
  });
  const fin = ev => {
    clearTimeout(largo);
    const el = ev.target.closest && ev.target.closest('.pad');
    if (el && !ignorarSoltar) soltar(+el.dataset.i);
  };
  lista.addEventListener('pointerup', fin);
  lista.addEventListener('pointercancel', () => { clearTimeout(largo); pads().forEach((p, i) => soltar(i)); });
  lista.addEventListener('contextmenu', e => e.preventDefault());
  // Con scroll vertical sobre la columna se cancela la pulsación larga
  lista.addEventListener('pointermove', ev => { if (Math.abs(ev.movementY) > 6) clearTimeout(largo); });

  cfgBtn.onclick = () => {
    editando = !editando;
    cfgBtn.classList.toggle('activo', editando);
    col.classList.toggle('editando', editando);
    toast(editando ? '⚙ Toca un pad para configurarlo (nombre, WAV, color…)' : 'Listo', 2200);
  };

  // ---------- Botón naranja: mostrar / ocultar ----------
  function mostrar(si) {
    col.classList.toggle('oculto', !si);
    btn.classList.toggle('activo', si);
    ajustes.padsVisible = si;
    if (si) { pintar(); canal(); }
  }
  btn.onclick = () => { mostrar(col.classList.contains('oculto')); guardar(); };

  // ---------- Diálogo de configuración ----------
  const dlg = document.createElement('dialog');
  dlg.id = 'dlgPad';
  dlg.innerHTML = `
    <h3 id="dpTitulo">Pad</h3>
    <label>Nombre<input id="dpNombre" maxlength="24" placeholder="Ej.: Aplausos"></label>
    <div class="fila"><button id="dpWav">📂 Cargar WAV…</button><button id="dpQuitar">Quitar</button></div>
    <div class="arch" id="dpArch"></div>
    <input id="dpArchivo" type="file" accept="audio/*,.wav,.mp3,.ogg,.flac,.m4a" hidden>
    <label>Modo
      <select id="dpModo">${Object.entries(MODOS).map(([k, v]) => `<option value="${k}">${v}</option>`).join('')}</select></label>
    <label>Volumen <span id="dpVolV"></span><input id="dpVol" type="range" min="0" max="1.5" step="0.01"></label>
    <div>Color</div><div class="col" id="dpCol">${COLORES.map((c, k) => `<button data-k="${k}" style="background:${c}"></button>`).join('')}</div>
    <div class="fila" style="margin-top:14px"><button id="dpProbar">▶ Probar</button><button id="dpCerrar">Cerrar</button></div>`;
  document.body.appendChild(dlg);
  const $d = id => dlg.querySelector('#' + id);
  let actual = 0;

  function llenarCfg() {
    const p = pads()[actual];
    $d('dpTitulo').textContent = 'Pad ' + (actual + 1);
    $d('dpNombre').value = p.n;
    $d('dpArch').textContent = p.wav ? '🔊 ' + p.f : 'Sin archivo: carga un WAV para este pad.';
    $d('dpModo').value = p.m;
    $d('dpVol').value = p.v; $d('dpVolV').textContent = Math.round(p.v * 100) + '%';
    dlg.querySelectorAll('#dpCol button').forEach(b => b.classList.toggle('sel', +b.dataset.k === p.c));
    $d('dpQuitar').disabled = !p.wav; $d('dpProbar').disabled = !p.wav;
  }
  function abrirCfg(i) { clearTimeout(largo); actual = i; llenarCfg(); if (!dlg.open) dlg.showModal(); }
  $d('dpNombre').oninput = e => { pads()[actual].n = e.target.value; guardar(); pintar(); };
  $d('dpModo').onchange = e => { pads()[actual].m = e.target.value; guardar(); pintar(); };
  $d('dpVol').oninput = e => { pads()[actual].v = +e.target.value; $d('dpVolV').textContent = Math.round(+e.target.value * 100) + '%'; guardar(); };
  dlg.querySelector('#dpCol').onclick = e => {
    const b = e.target.closest('button');
    if (!b) return;
    pads()[actual].c = +b.dataset.k; guardar(); llenarCfg(); pintar();
  };
  $d('dpWav').onclick = () => $d('dpArchivo').click();
  $d('dpArchivo').onchange = async e => {
    const f = e.target.files[0];
    e.target.value = '';
    if (!f) return;
    try { await ponerWav(actual, f); llenarCfg(); toast('✓ WAV cargado en el pad ' + (actual + 1), 2000); }
    catch (err) { console.error(err); toast('⚠️ No pude leer ese archivo de audio', 4000); }
  };
  $d('dpQuitar').onclick = async () => { await quitarWav(actual); llenarCfg(); };
  $d('dpProbar').onclick = () => { iniciar(actual); if (pads()[actual].m !== 'loop') setTimeout(() => soltar(actual), 400); };
  $d('dpCerrar').onclick = () => { quitarVoz(actual, 0.1); dlg.close(); };
  dlg.addEventListener('close', () => quitarVoz(actual, 0.1));

  // ---------- PANIC: apaga también el estado visual de los pads ----------
  if (typeof detenerTodo === 'function') {
    const base = detenerTodo;
    detenerTodo = function (r) { base(r); for (let i = 0; i < N; i++) { voz[i] = null; marcar(i, false); } };
  }

  // ---------- Arranque: restaura WAV y visibilidad cuando app.js ya cargó los ajustes ----------
  async function arrancar() {
    const P = pads();
    for (let i = 0; i < N; i++) if (P[i].wav && !buffers.has(idBuf(i))) await cargarWav(i);
    if (ajustes.padsVisible && col.classList.contains('oculto')) mostrar(true); else pintar();
  }
  setTimeout(arrancar, 900);
  setTimeout(arrancar, 3500);                            // por si la base de datos tardó en abrir
  window.padsRefrescar = pintar;
})();
