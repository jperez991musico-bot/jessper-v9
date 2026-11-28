// ================= Jessper · panelcapa.js =================
// Panel de la capa (CH) con 3 pestañas:
//   PATCH        → lista de samples y botones de carga (lo dibuja app.js / wav.js / sfz.js)
//   PARÁMETROS   → SUS ON · MONO · ALL · COMP · EQ · SOLO, Volumen, Paneo, envíos (Reverb, Delay 1, Delay 2, Chorus), Release
//   TRADUCTORES  → rango de teclas (de qué tecla a qué tecla suena), octava/transporte, afinación fina,
//                  notas extra (pitch shifter) y mapa de samples con teclas
// Se carga DESPUÉS de app.js y canal.js. Los datos se guardan en la propia capa (vol, pan, snd, sus, mono, solo, comp, eq,
// eqLo/Mid/Hi, rel, lo, hi, tr, fine, extra).
(() => {
  if (window.__panelCapaListo) return;
  window.__panelCapaListo = true;

  const $m = id => document.getElementById(id);
  const parPane = $m('ptabParam'), tradPane = $m('ptabTrad'), nav = document.querySelector('.ptabs');
  if (!parPane || !tradPane || !nav) return;

  // ---------- Contenedores propios (el contenido viejo de estas pestañas se oculta) ----------
  const par = document.createElement('div'); par.id = 'parCapa'; parPane.prepend(par);
  const trad = document.createElement('div'); trad.id = 'tradCapa'; tradPane.prepend(trad);

  const css = document.createElement('style');
  css.textContent = `
    #editorParams,#editorCapa,#ptabTrad>.tradAyuda,#listaTrad,#nuevoTrad{display:none!important}
    #ptabParam,#ptabTrad{overflow-y:auto;min-height:0;flex:1}
    .pcVacio{font-size:12px;color:var(--sub,#9aa);padding:14px 4px}
    .pcBtns{display:grid;grid-template-columns:repeat(3,1fr);gap:7px;padding:8px;border:2px solid #2f8fe0;border-radius:10px;margin:2px 2px 12px}
    .pcBtns button{height:34px;border-radius:7px;font-size:12px;font-weight:700;letter-spacing:.03em;background:#2a2d33;color:#dfe3ea;border:1px solid #3a3e46}
    .pcBtns button.on{background:#e9892b;color:#fff;border-color:#e9892b}
    .pcBtns button.todo.on{background:#d9dde3;color:#1b1d21;border-color:#d9dde3}
    .pcF{display:grid;grid-template-columns:38px 1fr 34px;gap:8px;align-items:stretch;margin-bottom:10px}
    .pcF.sinOn{grid-template-columns:38px 1fr 34px}
    .pcF .onb{border-radius:6px;font-size:11px;font-weight:800;letter-spacing:.06em;writing-mode:vertical-rl;transform:rotate(180deg);background:#2a2d33;color:#8a909b;border:1px solid #3a3e46;padding:0}
    .pcF .onb.on{background:#2ea043;color:#fff;border-color:#2ea043}
    .pcF .vacio{display:block}
    .pcF .mid{display:flex;flex-direction:column;justify-content:center;gap:2px;min-width:0}
    .pcF .mid>span{font-size:12px;color:#dfe3ea}
    .pcF .val{font-size:10.5px;font-weight:700;color:#e9892b;writing-mode:vertical-rl;transform:rotate(180deg);text-align:center;align-self:center;white-space:nowrap}
    input.pcR{-webkit-appearance:none;appearance:none;width:100%;height:28px;background:transparent;margin:0;--p:0%;--fc:#2f8fe0}
    input.pcR::-webkit-slider-runnable-track{height:6px;border-radius:3px;background:linear-gradient(to right,var(--fc) var(--p),#16181c var(--p));border:1px solid #2c3037}
    input.pcR::-webkit-slider-thumb{-webkit-appearance:none;width:24px;height:28px;margin-top:-12px;border-radius:4px;background:linear-gradient(#656a75,#383c44);border:1px solid #101215;box-shadow:inset 0 0 0 1px #7a808b,inset 0 -8px 0 -6px #22252a}
    input.pcR::-moz-range-track{height:6px;border-radius:3px;background:#16181c}
    input.pcR::-moz-range-progress{height:6px;border-radius:3px;background:var(--fc)}
    input.pcR::-moz-range-thumb{width:22px;height:26px;border-radius:4px;background:#4a4f58;border:1px solid #101215}
    .pcF.off .mid,.pcF.off .val{opacity:.45}
    .pcSub{margin:14px 0 6px;font-size:12.5px;font-weight:800;letter-spacing:.03em;color:#e9892b;text-transform:none}
    .pcSub small{font-weight:400;color:var(--sub,#9aa);font-size:11px;text-transform:none}
    .pcFila{display:flex;align-items:center;gap:7px;flex-wrap:wrap}
    .pcFila .espacio{flex:1}
    .pcBoton{height:34px;padding:0 12px;border-radius:7px;font-size:13px;font-weight:700;background:#2a2d33;color:#dfe3ea;border:1px solid #3a3e46;touch-action:manipulation}
    .pcBoton.on{background:#e9892b;color:#fff;border-color:#e9892b}
    .pcNota{flex:1;height:34px}
    .pcAyuda{font-size:11px;color:var(--sub,#9aa);line-height:1.4;margin-top:6px}
    .pcKb{position:relative;height:56px;margin:6px 0 4px;border-radius:4px;background:#111;user-select:none;touch-action:none}
    .pcKb .k{position:absolute;top:0;box-sizing:border-box}
    .pcKb .k.b{height:100%;background:#c8d84a;border-right:1px solid #6b7220;border-radius:0 0 3px 3px}
    .pcKb .k.n{height:60%;background:#1a1a1a;border-radius:0 0 2px 2px;z-index:2}
    .pcKb .k.fuera.b{background:#5b6130}.pcKb .k.fuera.n{background:#0c0c0c}
    .pcKb .asa{position:absolute;top:-3px;bottom:-3px;width:18px;margin-left:-9px;z-index:5;cursor:ew-resize;touch-action:none}
    .pcKb .asa::after{content:"";position:absolute;left:7px;top:0;bottom:0;width:4px;border-radius:2px;background:#2ea043;box-shadow:0 0 0 1px #0d2b14}
    .pcRL{display:flex;justify-content:space-between;font-size:10px;color:var(--sub,#9aa)}
    .pcTr{display:flex;align-items:center;gap:7px}
    .pcTr b{min-width:34px;text-align:center;font-size:16px}
    .pcTr button{flex:1}
    .pcAfin{display:flex;gap:12px;align-items:center;margin-top:8px}
    .pcAfin .tx{flex:1}
    .pcPerilla{position:relative;width:54px;height:54px;border-radius:50%;background:radial-gradient(circle at 35% 30%,#4a4f58,#16181c);border:2px solid #2c3037;touch-action:none;flex:0 0 54px}
    .pcPerilla i{position:absolute;left:50%;top:50%;width:3px;height:22px;margin-left:-1.5px;margin-top:-22px;background:#e9892b;border-radius:2px;transform-origin:50% 22px}
    .pcPer{display:flex;flex-direction:column;align-items:center;gap:2px;font-size:10px;color:var(--sub,#9aa)}
    .pcPer b{font-size:11px;color:#dfe3ea}
    .pcExtra{display:grid;grid-template-columns:repeat(4,1fr);gap:7px}
    .pcExtra button{padding:0}
    .pcMapaH{border-top:1px solid #2c3037;margin-top:16px;padding-top:2px}
    /* mapa de samples */
    .mpChips{display:flex;gap:5px;overflow-x:auto;padding-bottom:4px}
    .mpChips button{flex:0 0 auto;height:28px;padding:0 9px;font-size:11px;border-radius:14px;white-space:nowrap;max-width:140px;overflow:hidden;text-overflow:ellipsis;color:#fff;border:0}
    .mpChips button.sel{outline:2px solid #e9892b}
    .mpWrap{overflow-x:auto;overflow-y:hidden;border:1px solid #33373e;border-radius:6px;background:#17191d;margin:6px 0}
    .mpIn{position:relative}
    .mpBar{position:absolute;border-radius:4px;font-size:10px;padding:0 4px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;color:#fff;box-sizing:border-box;opacity:.85;cursor:pointer}
    .mpBar.sel{opacity:1;outline:2px solid #fff;z-index:2}
    .mpTecla{position:absolute;box-sizing:border-box;cursor:pointer}
    .mpTecla.b{background:#f2f2f2;border:1px solid #888;border-radius:0 0 4px 4px;color:#333;font-size:9px;text-align:center}
    .mpTecla.n{background:#222;border:1px solid #000;border-radius:0 0 3px 3px;z-index:2}
    .mpTecla.b.zs{background:#ffd9a3}.mpTecla.n.zs{background:#b8742a}
    .mpTecla.raiz::after{content:"";position:absolute;left:50%;width:9px;height:9px;margin-left:-4.5px;border-radius:50%;background:#e03b3b;border:1px solid #fff;z-index:3}
    .mpTecla.b.raiz::after{bottom:18px}.mpTecla.n.raiz::after{bottom:6px}
    .mpCampo{display:grid;grid-template-columns:60px 1fr auto;gap:6px;align-items:center;font-size:12px;margin-top:5px}
    .mpCampo .st{display:flex;gap:4px}
    .mpCampo button{height:30px;padding:0 10px;font-size:12px}
  `;
  document.head.appendChild(css);

  // ---------- Utilidades ----------
  const capa = () => (typeof capaSel === 'function' ? capaSel() : null);
  const patchDe = c => (c && typeof patchPorId === 'function' ? patchPorId(c.patchId) : null);
  const comb = () => cancion() && selCelda ? cancion().combis[selCelda.c] : null;
  const nn = n => nombreNota(Math.max(0, Math.min(127, Math.round(n))));
  const limitar = n => Math.max(0, Math.min(127, Math.round(n)));
  const guardar = () => { if (typeof persistir === 'function') persistir(); };
  let modoTodo = false;                                  // ALL: los cambios se aplican a todas las capas de la COMBI

  function cambiar(fn) {                                 // aplica a la capa elegida (o a todas con ALL)
    const c = capa(), cb = comb();
    if (!c) return;
    (modoTodo && cb ? Object.values(cb.capas) : [c]).forEach(fn);
    guardar();
    if (window.canalAplicar) canalAplicar();
  }
  const snd = (c, k) => Object.assign({ on: true, v: 0 }, c.snd && c.snd[k]);
  const ponerSnd = (c, k, o) => { c.snd = c.snd || {}; c.snd[k] = Object.assign(snd(c, k), o); };

  // =============================================================================================
  // PARÁMETROS
  // =============================================================================================
  const pct = v => Math.round(v * 100) + '%';
  const fPan = v => (Math.abs(v) < 0.02 ? 'CENTRO' : (v < 0 ? 'IZQ ' : 'DER ') + Math.round(Math.abs(v) * 100) + '%');

  function fader({ k, et, v, min, max, on, texto, sinOn }) {
    const p = Math.round(((v - min) / (max - min)) * 100);
    return `<div class="pcF${on === false ? ' off' : ''}" data-k="${k}">
      ${sinOn ? '<span class="vacio"></span>' : `<button class="onb${on === false ? '' : ' on'}" data-on="${k}">ON</button>`}
      <div class="mid"><span>${et}</span>
        <input class="pcR" type="range" data-r="${k}" min="${min}" max="${max}" step="0.01" value="${v}" style="--p:${k === 'pan' ? 0 : p}%"></div>
      <span class="val">${texto}</span></div>`;
  }

  function renderPar() {
    if (!par.offsetParent && par.innerHTML) return;
    const c = capa();
    if (!c) { par.innerHTML = '<div class="pcVacio">Toca una celda (CH) que tenga un patch para ajustar sus parámetros.</div>'; return; }
    const rel = c.rel != null ? c.rel : ajustes.release;
    const s = k => snd(c, k);
    par.innerHTML = `
      <div class="pcBtns">
        <button data-t="sus" class="${c.sus === false ? '' : 'on'}">${c.sus === false ? 'SUS OFF' : 'SUS ON'}</button>
        <button data-t="mono" class="${c.mono ? 'on' : ''}">MONO</button>
        <button data-t="all" class="todo${modoTodo ? ' on' : ''}">ALL</button>
        <button data-t="comp" class="${c.comp ? 'on' : ''}">COMP</button>
        <button data-t="eq" class="${c.eq ? 'on' : ''}">EQ</button>
        <button data-t="solo" class="${c.solo ? 'on' : ''}">SOLO</button>
      </div>
      ${fader({ k: 'vol', et: 'Volumen', v: c.vol, min: 0, max: 1, on: c.on !== false, texto: pct(c.vol) })}
      ${fader({ k: 'pan', et: 'Paneo', v: c.pan || 0, min: -1, max: 1, texto: fPan(c.pan || 0), sinOn: true })}
      ${fader({ k: 'rev', et: 'Reverb (envío)', v: s('rev').v, min: 0, max: 1, on: s('rev').on, texto: pct(s('rev').v) })}
      ${fader({ k: 'd1', et: 'Delay 1 (320 ms)', v: s('d1').v, min: 0, max: 1, on: s('d1').on, texto: pct(s('d1').v) })}
      ${fader({ k: 'd2', et: 'Delay 2 (500 ms)', v: s('d2').v, min: 0, max: 1, on: s('d2').on, texto: pct(s('d2').v) })}
      ${fader({ k: 'cho', et: 'Chorus (envío)', v: s('cho').v, min: 0, max: 1, on: s('cho').on, texto: pct(s('cho').v) })}
      ${c.eq ? `
        ${fader({ k: 'eqLo', et: 'EQ · Graves', v: c.eqLo || 0, min: -12, max: 12, texto: (c.eqLo || 0).toFixed(1) + ' dB', sinOn: true })}
        ${fader({ k: 'eqMid', et: 'EQ · Medios', v: c.eqMid || 0, min: -12, max: 12, texto: (c.eqMid || 0).toFixed(1) + ' dB', sinOn: true })}
        ${fader({ k: 'eqHi', et: 'EQ · Agudos', v: c.eqHi || 0, min: -12, max: 12, texto: (c.eqHi || 0).toFixed(1) + ' dB', sinOn: true })}` : ''}
      ${fader({ k: 'rel', et: c.rel != null ? 'Release (esta capa)' : 'Release (global de Ajustes)', v: rel, min: 0.02, max: 3, texto: (+rel).toFixed(2) + ' s', sinOn: true })}`;
    // Los faders con centro (pan y EQ) no pintan relleno
    par.querySelectorAll('input.pcR').forEach(r => { if (['pan', 'eqLo', 'eqMid', 'eqHi'].includes(r.dataset.r)) r.style.setProperty('--fc', 'transparent'); });
  }

  par.addEventListener('click', ev => {
    const c = capa();
    if (!c) return;
    const t = ev.target.closest('[data-t]');
    if (t) {
      const k = t.dataset.t;
      if (k === 'all') { modoTodo = !modoTodo; renderPar(); toast(modoTodo ? 'ALL: los cambios van a todas las capas de la COMBI' : 'ALL apagado', 1800); return; }
      const nuevo = k === 'sus' ? c.sus === false : !c[k];
      cambiar(x => { if (k === 'sus') x.sus = nuevo; else x[k] = nuevo; });
      renderPar(); return;
    }
    const o = ev.target.closest('[data-on]');
    if (o) {
      const k = o.dataset.on;
      if (k === 'vol') { const nuevo = c.on === false; cambiar(x => { x.on = nuevo; }); }
      else { const nuevo = !snd(c, k).on; cambiar(x => ponerSnd(x, k, { on: nuevo })); }
      renderPar(); if (typeof renderCombis === 'function') renderCombis();
    }
  });
  par.addEventListener('input', ev => {
    const r = ev.target;
    if (!r.dataset.r) return;
    const k = r.dataset.r, v = +r.value, fila = r.closest('.pcF'), val = fila.querySelector('.val');
    const rango = (+r.max - +r.min) || 1;
    if (!['pan', 'eqLo', 'eqMid', 'eqHi'].includes(k)) r.style.setProperty('--p', Math.round(((v - r.min) / rango) * 100) + '%');
    if (k === 'vol') { cambiar(x => { x.vol = v; }); val.textContent = pct(v); }
    else if (k === 'pan') { cambiar(x => { x.pan = Math.abs(v) < 0.04 ? 0 : v; }); val.textContent = fPan(Math.abs(v) < 0.04 ? 0 : v); }
    else if (k === 'rel') { cambiar(x => { x.rel = v; }); val.textContent = v.toFixed(2) + ' s'; fila.querySelector('.mid>span').textContent = 'Release (esta capa)'; }
    else if (k === 'eqLo' || k === 'eqMid' || k === 'eqHi') { cambiar(x => { x[k] = v; }); val.textContent = v.toFixed(1) + ' dB'; }
    else {                                                  // envíos: rev, d1, d2, cho
      cambiar(x => ponerSnd(x, k, { v }));
      val.textContent = pct(v);
    }
  });
  par.addEventListener('change', () => { if (typeof renderCombis === 'function') renderCombis(); });
  par.addEventListener('dblclick', ev => {                 // doble toque en un fader = valor inicial
    const r = ev.target.closest('input.pcR');
    if (!r) return;
    const k = r.dataset.r, ini = { vol: 0.8, pan: 0, rev: 0, d1: 0, d2: 0, cho: 0, eqLo: 0, eqMid: 0, eqHi: 0 }[k];
    if (ini === undefined) return;
    r.value = ini; r.dispatchEvent(new Event('input', { bubbles: true }));
  });

  // =============================================================================================
  // TRADUCTORES
  // =============================================================================================
  const NEGRA = new Set([1, 3, 6, 8, 10]);
  const blancas = [], idxB = {};
  for (let n = 0; n < 128; n++) if (!NEGRA.has(n % 12)) { idxB[n] = blancas.length; blancas.push(n); }
  const KW = 100 / blancas.length, NW = KW * 0.62;
  const xIzq = n => (NEGRA.has(n % 12) ? (idxB[n - 1] + 1) * KW - NW / 2 : idxB[n] * KW);
  const xDer = n => (NEGRA.has(n % 12) ? (idxB[n - 1] + 1) * KW + NW / 2 : idxB[n] * KW + KW);

  const EXTRAS = [[-24, '-2 8va'], [-12, '-8va'], [-5, '-5'], [3, '+3'], [4, '+4'], [7, '+7'], [12, '+8va'], [19, '+19'], [24, '+2 8va']];

  function parseNota(txt) {                                // "C3", "c#4", "Db2" o "60"
    txt = String(txt).trim();
    if (/^\d{1,3}$/.test(txt)) return limitar(+txt);
    const m = txt.match(/^([a-gA-G])(#|b|s)?(-?\d)$/);
    if (!m) return null;
    const base = { c: 0, d: 2, e: 4, f: 5, g: 7, a: 9, b: 11 }[m[1].toLowerCase()];
    const alt = m[2] === '#' || m[2] === 's' ? 1 : m[2] === 'b' ? -1 : 0;
    const n = base + alt + (parseInt(m[3]) + ajustes.oct) * 12;
    return n >= 0 && n <= 127 ? n : null;
  }

  function tecladoRango(c) {
    let h = '';
    for (let n = 0; n < 128; n++) {
      const neg = NEGRA.has(n % 12), fuera = n < c.lo || n > c.hi;
      h += `<div class="k ${neg ? 'n' : 'b'}${fuera ? ' fuera' : ''}" data-n="${n}" style="left:${xIzq(n)}%;width:${neg ? NW : KW}%"></div>`;
    }
    return h + `<div class="asa" data-h="lo" style="left:${xIzq(c.lo)}%"></div><div class="asa" data-h="hi" style="left:${xDer(c.hi)}%"></div>`;
  }

  function renderTrad() {
    if (!trad.offsetParent && trad.innerHTML) return;
    const c = capa();
    if (!c) { trad.innerHTML = '<div class="pcVacio">Toca una celda (CH) que tenga un patch para ver de qué tecla a qué tecla suena.</div>'; return; }
    const fino = c.fine || 0;
    trad.innerHTML = `
      <div class="pcFila"><div class="pcSub" style="margin:4px 0">RANGO <small>(izquierda / derecha)</small></div><span class="espacio"></span>
        <button class="pcBoton" data-a="todo">Todo</button></div>
      <div class="pcRL"><span>inicio</span><span>fin</span></div>
      <div class="pcKb" id="pcKb">${tecladoRango(c)}</div>
      <div class="pcFila"><button class="pcBoton pcNota" data-nota="lo" id="pcLo">${nn(c.lo)}</button><b>–</b><button class="pcBoton pcNota" data-nota="hi" id="pcHi">${nn(c.hi)}</button></div>
      <div class="pcAyuda">Arrastra los bordes verdes, o en los botones de las notas: doble toque para escribirlo; mantener apretado y tocar la tecla en el teclado o el controlador.</div>

      <div class="pcSub">OCTAVA / TRANSPORTE DE ESTA CAPA</div>
      <div class="pcTr">
        <button class="pcBoton" data-tr="-12">-8va</button><button class="pcBoton" data-tr="-1">-1</button>
        <b id="pcTrV">${c.tr || 0}</b>
        <button class="pcBoton" data-tr="1">+1</button><button class="pcBoton" data-tr="12">+8va</button></div>
      <div class="pcAfin"><div class="tx pcAyuda" style="margin:0">Se aplica a las notas nuevas. Para subir o bajar todo lo que tocas usa OCT arriba. Afinación fina: desafina esta capa para engrosar un layer.</div>
        <div class="pcPer"><div class="pcPerilla" id="pcPerilla"><i style="transform:rotate(${fino * 2.7}deg)"></i></div><b id="pcCt">${fino} ct</b><span>Afinación fina</span></div></div>

      <div class="pcSub">NOTAS EXTRA <small>(PITCH SHIFTER)</small></div>
      <div class="pcExtra">${EXTRAS.map(([iv, et]) => `<button class="pcBoton${(c.extra || []).includes(iv) ? ' on' : ''}" data-ex="${iv}">${et}</button>`).join('')}</div>
      <div class="pcAyuda">Cada botón suma otra voz con ese intervalo (en semitonos) cada vez que tocas una nota.</div>

      <div class="pcMapaH"><div class="pcSub">MAPA DE SAMPLES <small>(qué tecla toca cada muestra)</small></div><div id="pcMapa"></div></div>`;
    renderMapa();
  }

  // ---- Rango: arrastrar bordes sin redibujar (así no se pierde el arrastre) ----
  function pintarRango(c) {
    const kb = $m('pcKb');
    if (!kb) return;
    kb.querySelectorAll('.k').forEach(k => k.classList.toggle('fuera', +k.dataset.n < c.lo || +k.dataset.n > c.hi));
    kb.querySelector('[data-h=lo]').style.left = xIzq(c.lo) + '%';
    kb.querySelector('[data-h=hi]').style.left = xDer(c.hi) + '%';
    $m('pcLo').textContent = nn(c.lo); $m('pcHi').textContent = nn(c.hi);
  }
  let arrastre = null;
  trad.addEventListener('pointerdown', ev => {
    const a = ev.target.closest('.asa');
    if (a) { arrastre = a.dataset.h; a.setPointerCapture(ev.pointerId); ev.preventDefault(); return; }
    const b = ev.target.closest('[data-nota]');
    if (b) {                                                // mantener apretado = esperar la tecla del controlador
      clearTimeout(trad._largo);
      trad._largo = setTimeout(() => {
        trad._largoHecho = true;
        aprender = b.dataset.nota;
        toast(`🎹 Toca una tecla de tu controlador para fijar el ${aprender === 'lo' ? 'inicio' : 'final'}`, 0);
      }, 550);
    }
  });
  trad.addEventListener('pointermove', ev => {
    if (!arrastre) return;
    const kb = $m('pcKb'), c = capa();
    if (!kb || !c) return;
    const r = kb.getBoundingClientRect();
    const f = Math.max(0, Math.min(0.9999, (ev.clientX - r.left) / r.width));
    const nota = blancas[Math.floor(f * blancas.length)];
    if (arrastre === 'lo') c.lo = Math.min(nota, c.hi); else c.hi = Math.max(nota, c.lo);
    pintarRango(c);
  });
  const finArrastre = () => {
    clearTimeout(trad._largo);
    if (!arrastre) return;
    arrastre = null;
    guardar(); if (typeof renderCombis === 'function') renderCombis();
  };
  trad.addEventListener('pointerup', finArrastre);
  trad.addEventListener('pointercancel', finArrastre);
  let ultimoToque = 0;
  trad.addEventListener('click', ev => {
    const c = capa();
    if (!c) return;
    const b = ev.target.closest('[data-nota]');
    if (b) {
      clearTimeout(trad._largo);
      if (trad._largoHecho) { trad._largoHecho = false; return; }
      const ahora = Date.now();
      if (ahora - ultimoToque < 380) {                      // doble toque: escribir la nota
        const v = prompt('Nota (por ejemplo C3, F#4 o un número 0–127):', nn(c[b.dataset.nota]));
        const n = v == null ? null : parseNota(v);
        if (n != null) {
          c[b.dataset.nota] = n;
          if (c.lo > c.hi) [c.lo, c.hi] = [c.hi, c.lo];
          guardar(); renderTrad(); if (typeof renderCombis === 'function') renderCombis();
        } else if (v != null) toast('No entendí esa nota');
      }
      ultimoToque = ahora; return;
    }
    const t = ev.target.closest('[data-tr]');
    if (t) { c.tr = Math.max(-36, Math.min(36, (c.tr || 0) + +t.dataset.tr)); guardar(); $m('pcTrV').textContent = c.tr; return; }
    if (ev.target.closest('[data-a=todo]')) { c.lo = 0; c.hi = 127; guardar(); renderTrad(); if (typeof renderCombis === 'function') renderCombis(); return; }
    const ex = ev.target.closest('[data-ex]');
    if (ex) {
      const iv = +ex.dataset.ex, lista = new Set(c.extra || []);
      if (lista.has(iv)) lista.delete(iv); else lista.add(iv);
      c.extra = [...lista].sort((a, b) => a - b);
      guardar(); ex.classList.toggle('on', lista.has(iv));
    }
  });

  // ---- Perilla de afinación fina (arrastra arriba/abajo; doble toque = 0) ----
  let perilla = null;
  trad.addEventListener('pointerdown', ev => {
    const p = ev.target.closest('#pcPerilla');
    if (!p) return;
    const c = capa();
    perilla = { y: ev.clientY, v: c ? c.fine || 0 : 0 };
    p.setPointerCapture(ev.pointerId); ev.preventDefault();
  });
  trad.addEventListener('pointermove', ev => {
    if (!perilla) return;
    const c = capa();
    if (!c) return;
    c.fine = Math.max(-50, Math.min(50, Math.round(perilla.v + (perilla.y - ev.clientY) / 2)));
    $m('pcCt').textContent = c.fine + ' ct';
    $m('pcPerilla').firstElementChild.style.transform = `rotate(${c.fine * 2.7}deg)`;
  });
  const finPerilla = () => { if (perilla) { perilla = null; guardar(); } };
  trad.addEventListener('pointerup', finPerilla);
  trad.addEventListener('pointercancel', finPerilla);
  trad.addEventListener('dblclick', ev => {
    if (!ev.target.closest('#pcPerilla')) return;
    const c = capa();
    if (!c) return;
    c.fine = 0; guardar(); $m('pcCt').textContent = '0 ct'; $m('pcPerilla').firstElementChild.style.transform = 'rotate(0deg)';
  });

  // =============================================================================================
  // MAPA DE SAMPLES (zonas del patch sobre un teclado de 88 teclas)
  // =============================================================================================
  const NOTA_MIN = 21, NOTA_MAX = 108, BLANCA = 26, NEGRA_W = 16, ALTO = 96, NEGRA_H = 58, FILA = 22;
  const COLORES = ['#2f8fe0', '#1fa59a', '#8e6bd8', '#d9822b', '#c94f7c', '#4caf50', '#c9a227', '#5c7cfa'];
  const idxM = {};
  for (let n = NOTA_MIN, w = 0; n <= NOTA_MAX; n++) if (!NEGRA.has(n % 12)) idxM[n] = w++;
  const nBlancasM = Object.keys(idxM).length;
  const mIzq = n => { n = Math.max(NOTA_MIN, Math.min(NOTA_MAX, n)); return NEGRA.has(n % 12) ? (idxM[n - 1] + 1) * BLANCA - NEGRA_W / 2 : idxM[n] * BLANCA; };
  const mDer = n => { n = Math.max(NOTA_MIN, Math.min(NOTA_MAX, n)); return NEGRA.has(n % 12) ? (idxM[n - 1] + 1) * BLANCA + NEGRA_W / 2 : idxM[n] * BLANCA + BLANCA; };
  let modo = 'sel', centrar = true;
  const selPorPatch = {};
  const esWav = p => !!p && String(p.id).startsWith('wav:');
  const nombreZona = (z, i) => (z.nombre ? z.nombre.replace(/\.[^.]+$/, '') : 'Zona ' + (i + 1));
  const guardarPatch = p => { guardar(); if (esWav(p) && window.wavGuardar) window.wavGuardar(); };

  function probar(z, n) {
    if (!window.AudioBridge || !z) return;
    const v = AudioBridge.playSample(z.sampleId, {
      rate: Math.pow(2, (n - z.root) / 12), gain: 0.6, ch: selCelda ? selCelda.ch : 0,
      loop: !!z.loop && z.le > z.ls, ls: z.ls, le: z.le,
    });
    if (v) setTimeout(() => AudioBridge.stopSample(v, 0.25), 1400);
  }

  function renderMapa() {
    const host = $m('pcMapa');
    if (!host) return;
    const c = capa(), p = patchDe(c);
    const scroll = host.querySelector('.mpWrap')?.scrollLeft || 0;
    if (!p || !(p.zonas || []).length) { host.innerHTML = '<div class="pcAyuda">Este patch no tiene muestras.</div>'; return; }
    const zonas = p.zonas;
    let iSel = selPorPatch[p.id];
    if (iSel == null || iSel >= zonas.length) iSel = selPorPatch[p.id] = 0;
    const z = zonas[iSel];

    const filas = [];
    const barras = zonas.map((q, i) => {
      const a = mIzq(Math.max(q.lo, NOTA_MIN)), b = mDer(Math.min(q.hi, NOTA_MAX));
      let f = filas.findIndex(r => a >= r - 1);
      if (f < 0) { f = filas.length; filas.push(0); }
      filas[f] = b;
      return { i, a, b, f };
    });
    const altoB = Math.max(1, filas.length) * FILA + 4;
    let teclas = '';
    for (let n = NOTA_MIN; n <= NOTA_MAX; n++) {
      const neg = NEGRA.has(n % 12), dentro = n >= z.lo && n <= z.hi;
      const cls = 'mpTecla ' + (neg ? 'n' : 'b') + (dentro ? ' zs' : '') + (Math.round(z.root) === n ? ' raiz' : '');
      const l = neg ? mIzq(n) : idxM[n] * BLANCA;
      teclas += `<div class="${cls}" data-n="${n}" style="left:${l}px;width:${neg ? NEGRA_W : BLANCA}px;top:${altoB}px;height:${neg ? NEGRA_H : ALTO}px;${neg ? '' : 'padding-top:' + (ALTO - 14) + 'px'}">${!neg && n % 12 === 0 ? nombreNota(n) : ''}</div>`;
    }
    const campo = (k, et, v) => `<div class="mpCampo"><span>${et}</span><b>${nn(v)}</b>
      <div class="st"><button class="pcBoton" data-f="${k}-">−</button><button class="pcBoton" data-f="${k}+">+</button><button class="pcBoton" data-learn="${k}">🎹</button></div></div>`;
    host.innerHTML = `
      <div class="mpChips">${zonas.map((q, i) => `<button data-z="${i}" class="${i === iSel ? 'sel' : ''}" style="background:${COLORES[i % COLORES.length]}">${nombreZona(q, i).replace(/[<>&]/g, '')} · ${nn(q.root)}</button>`).join('')}</div>
      <div class="mpWrap"><div class="mpIn" style="width:${nBlancasM * BLANCA}px;height:${altoB + ALTO}px">
        ${barras.map(r => `<div class="mpBar${r.i === iSel ? ' sel' : ''}" data-z="${r.i}" style="left:${r.a}px;width:${Math.max(6, r.b - r.a)}px;top:${r.f * FILA + 2}px;height:${FILA - 3}px;line-height:${FILA - 3}px;background:${COLORES[r.i % COLORES.length]}">${nombreZona(zonas[r.i], r.i).replace(/[<>&]/g, '')}</div>`).join('')}
        ${teclas}</div></div>
      <div class="pcFila" id="mpModos">${[['sel', 'Elegir'], ['lo', 'Inicio'], ['hi', 'Fin'], ['root', 'Raíz']].map(([m, et]) => `<button class="pcBoton${modo === m ? ' on' : ''}" data-m="${m}">${et}</button>`).join('')}</div>
      <div class="pcAyuda">${{ sel: 'Toca una tecla para elegir la muestra que la cubre (y escucharla).', lo: 'Toca la tecla donde EMPIEZA la muestra elegida.', hi: 'Toca la tecla donde TERMINA la muestra elegida.', root: 'Toca la tecla donde la muestra suena a su altura original (punto rojo).' }[modo]}</div>
      ${campo('lo', 'Desde', z.lo)}${campo('hi', 'Hasta', z.hi)}${campo('root', 'Raíz', Math.round(z.root))}
      <div class="pcFila" style="margin-top:8px"><button class="pcBoton" data-a="probar">▶ Probar</button><button class="pcBoton" data-a="auto">Repartir en orden</button></div>`;
    const w = host.querySelector('.mpWrap');
    if (centrar) { w.scrollLeft = Math.max(0, mIzq(Math.max(z.lo, NOTA_MIN)) - 20); centrar = false; } else w.scrollLeft = scroll;
  }

  function ajustarZona(p, z, k, valor) {
    valor = limitar(valor);
    if (k === 'lo') { z.lo = valor; if (z.hi < valor) z.hi = valor; }
    else if (k === 'hi') { z.hi = valor; if (z.lo > valor) z.lo = valor; }
    else if (k === 'root') z.root = valor;
    guardarPatch(p);
  }
  function repartir(p) {
    const grupos = new Map();
    p.zonas.forEach(z => { const k = (z.vlo ?? 0) + '-' + (z.vhi ?? 127); if (!grupos.has(k)) grupos.set(k, []); grupos.get(k).push(z); });
    grupos.forEach(g => {
      g.sort((a, b) => a.root - b.root);
      g.forEach((z, i) => {
        z.lo = i === 0 ? 0 : Math.floor((g[i - 1].root + z.root) / 2) + 1;
        z.hi = i === g.length - 1 ? 127 : Math.floor((z.root + g[i + 1].root) / 2);
      });
    });
    guardarPatch(p);
  }
  trad.addEventListener('click', ev => {
    const host = $m('pcMapa');
    if (!host || !host.contains(ev.target)) return;
    const c = capa(), p = patchDe(c);
    if (!p || !p.zonas.length) return;
    let i = selPorPatch[p.id] ?? 0;
    const k = ev.target.closest('.mpTecla');
    if (k) {
      const n = +k.dataset.n;
      if (modo === 'sel') {
        const cubren = p.zonas.map((q, j) => j).filter(j => n >= p.zonas[j].lo && n <= p.zonas[j].hi);
        if (cubren.length) { const pos = cubren.indexOf(i); i = pos < 0 ? cubren[0] : cubren[(pos + 1) % cubren.length]; }
        selPorPatch[p.id] = i;
      } else ajustarZona(p, p.zonas[i], modo, n);
      probar(p.zonas[i], n); renderMapa(); return;
    }
    const b = ev.target.closest('button, .mpBar');
    if (!b) return;
    const z = p.zonas[i];
    if (b.dataset.z != null) { selPorPatch[p.id] = +b.dataset.z; centrar = true; renderMapa(); return; }
    if (b.dataset.m) { modo = b.dataset.m; renderMapa(); return; }
    if (b.dataset.a === 'probar') { probar(z, Math.round(z.root)); return; }
    if (b.dataset.a === 'auto') { repartir(p); toast('✓ Muestras repartidas por el teclado'); renderMapa(); return; }
    if (b.dataset.f) {
      const kk = b.dataset.f.slice(0, -1), d = b.dataset.f.endsWith('+') ? 1 : -1;
      ajustarZona(p, z, kk, (kk === 'root' ? Math.round(z.root) : z[kk]) + d);
      probar(z, kk === 'root' ? Math.round(z.root) : z[kk]); renderMapa(); return;
    }
    if (b.dataset.learn) { aprender = 'z' + b.dataset.learn; toast('🎹 Toca una tecla de tu teclado para fijar ' + ({ lo: 'el inicio', hi: 'el final', root: 'la raíz' }[b.dataset.learn]), 0); }
  });
  window.mapaLearn = (clave, nota) => {                     // lo llama noteOn de app.js
    const c = capa(), p = patchDe(c);
    if (!p || !p.zonas.length) return;
    const z = p.zonas[selPorPatch[p.id] ?? 0];
    ajustarZona(p, z, clave.slice(1), nota);
    toast(`${nn(z.lo)} – ${nn(z.hi)} · raíz ${nn(z.root)}`);
    probar(z, nota); renderMapa();
  };

  // =============================================================================================
  // Pestañas y redibujado
  // =============================================================================================
  const panes = () => [...document.querySelectorAll('#panel .ptab')];
  function ir(nombre) {
    const id = 'ptab' + nombre[0].toUpperCase() + nombre.slice(1);
    panes().forEach(p => p.classList.toggle('oculto', p.id !== id));
    nav.querySelectorAll('button[data-ptab]').forEach(b => b.classList.toggle('activa', b.dataset.ptab === nombre));
    centrar = true;
    if (nombre === 'param') renderPar();
    if (nombre === 'trad') renderTrad();
  }
  nav.addEventListener('click', ev => {
    const b = ev.target.closest('button[data-ptab]');
    if (b && ['patch', 'param', 'trad'].includes(b.dataset.ptab)) ir(b.dataset.ptab);
  }, true);

  if (typeof renderEditor === 'function') {
    const base = renderEditor;
    renderEditor = function () { base(); centrar = true; renderPar(); renderTrad(); };
  }
  setTimeout(() => { renderPar(); renderTrad(); }, 0);
})();
