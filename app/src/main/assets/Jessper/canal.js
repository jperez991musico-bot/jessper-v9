// ================= Jessper · canal.js =================
// Lleva los parámetros de la capa (paneo, envíos a Reverb/Delay 1/Delay 2/Chorus, COMP, EQ) al audio:
//  · Motor nativo (Oboe): AudioBridge.setChParam(canal, id, valor)   (ids = ChParam en cpp/engine/Effects.h)
//  · Web Audio (respaldo): la misma tira por canal se arma aquí con nodos del navegador.
// Se carga DESPUÉS de app.js. Los parámetros viven en cada capa de la COMBI activa.
(() => {
  if (window.__canalListo) return;
  window.__canalListo = true;

  const ID = { pan: 0, rev: 1, d1: 2, d2: 3, cho: 4, comp: 5, eq: 6, lo: 7, mid: 8, hi: 9 };

  // ---------- Lectura de los parámetros de una capa (con valores por defecto) ----------
  const snd = (capa, k) => Object.assign({ on: true, v: 0 }, capa && capa.snd && capa.snd[k]);
  function valores(capa) {
    const e = k => { const s = snd(capa, k); return s.on ? s.v : 0; };
    return {
      pan: capa ? capa.pan || 0 : 0,
      rev: e('rev'), d1: e('d1'), d2: e('d2'), cho: e('cho'),
      comp: capa && capa.comp ? 1 : 0,
      eq: capa && capa.eq ? 1 : 0,
      lo: capa ? capa.eqLo || 0 : 0, mid: capa ? capa.eqMid || 0 : 0, hi: capa ? capa.eqHi || 0 : 0,
    };
  }

  // ---------- Cadena Web Audio (respaldo) ----------
  let web = null;
  function respuestaImpulso() {
    const seg = 2.6, n = Math.floor(ctx.sampleRate * seg), buf = ctx.createBuffer(2, n, ctx.sampleRate);
    for (let c = 0; c < 2; c++) {
      const d = buf.getChannelData(c);
      let lp = 0;
      for (let i = 0; i < n; i++) {
        lp += (Math.random() * 2 - 1 - lp) * 0.45;
        d[i] = lp * Math.pow(1 - i / n, 3.2) * (i < 300 ? i / 300 : 1);
      }
    }
    return buf;
  }
  function armarWeb() {
    if (web) return web;
    try {
      const A = ctx;
      const buses = { rev: new GainNode(A), d1: new GainNode(A), d2: new GainNode(A), cho: new GainNode(A) };
      const conv = new ConvolverNode(A); conv.buffer = respuestaImpulso();
      const rv = new GainNode(A, { gain: 1.4 });
      buses.rev.connect(conv); conv.connect(rv); rv.connect(master);
      const retardo = (bus, t) => {
        const d = new DelayNode(A, { maxDelayTime: 2, delayTime: t }), fb = new GainNode(A, { gain: 0.35 });
        bus.connect(d); d.connect(fb); fb.connect(d); d.connect(master);
      };
      retardo(buses.d1, 0.32); retardo(buses.d2, 0.5);
      const lfo = new OscillatorNode(A, { frequency: 0.8 });
      const dL = new DelayNode(A, { maxDelayTime: 0.05, delayTime: 0.014 }), dR = new DelayNode(A, { maxDelayTime: 0.05, delayTime: 0.014 });
      const gL = new GainNode(A, { gain: 0.003 }), gR = new GainNode(A, { gain: -0.003 });
      const pL = new StereoPannerNode(A, { pan: -0.8 }), pR = new StereoPannerNode(A, { pan: 0.8 });
      lfo.connect(gL); gL.connect(dL.delayTime); lfo.connect(gR); gR.connect(dR.delayTime); lfo.start();
      buses.cho.connect(dL); buses.cho.connect(dR); dL.connect(pL); dR.connect(pR); pL.connect(master); pR.connect(master);

      const tiras = canales.map(c => {
        try { c.gain.disconnect(master); } catch (e) {}
        const t = {
          pan: new StereoPannerNode(A),
          lo: new BiquadFilterNode(A, { type: 'lowshelf', frequency: 120 }),
          mid: new BiquadFilterNode(A, { type: 'peaking', frequency: 1000, Q: 0.9 }),
          hi: new BiquadFilterNode(A, { type: 'highshelf', frequency: 5000 }),
          comp: new DynamicsCompressorNode(A, { threshold: -14, knee: 8, ratio: 3, attack: 0.005, release: 0.12 }),
          send: { rev: new GainNode(A, { gain: 0 }), d1: new GainNode(A, { gain: 0 }), d2: new GainNode(A, { gain: 0 }), cho: new GainNode(A, { gain: 0 }) },
          usaComp: false, usaEq: false,
        };
        for (const k in t.send) { t.pan.connect(t.send[k]); t.send[k].connect(buses[k]); }
        t.pan.connect(master);
        conectar(c, t);
        return t;
      });
      web = { tiras };
    } catch (e) {
      console.error('[canal] no pude armar la cadena Web Audio', e);
      canales.forEach(c => { try { c.gain.connect(master); } catch (e2) {} });
      web = { roto: true };
    }
    return web;
  }
  // Solo se meten COMP y EQ en el camino cuando están activados (el compresor del navegador añade latencia)
  function conectar(c, t) {
    [c.gain, t.comp, t.lo, t.mid, t.hi].forEach(n => { try { n.disconnect(t.pan); } catch (e) {} });
    [c.gain, t.comp, t.lo, t.mid].forEach(n => {
      [t.comp, t.lo, t.mid, t.hi].forEach(m => { try { n.disconnect(m); } catch (e) {} });
    });
    let ult = c.gain;
    if (t.usaComp) { ult.connect(t.comp); ult = t.comp; }
    if (t.usaEq) { ult.connect(t.lo); t.lo.connect(t.mid); t.mid.connect(t.hi); ult = t.hi; }
    ult.connect(t.pan);
  }
  function aplicarWeb(ch, k, v) {
    const w = armarWeb();
    if (!w || w.roto) return;
    const t = w.tiras[ch], now = ctx.currentTime;
    if (k === 'pan') t.pan.pan.setTargetAtTime(v, now, 0.02);
    else if (k === 'rev' || k === 'd1' || k === 'd2' || k === 'cho') t.send[k].gain.setTargetAtTime(v, now, 0.02);
    else if (k === 'comp' || k === 'eq') {
      const nuevo = !!v;
      if (k === 'comp' && t.usaComp !== nuevo) { t.usaComp = nuevo; conectar(canales[ch], t); }
      if (k === 'eq' && t.usaEq !== nuevo) { t.usaEq = nuevo; conectar(canales[ch], t); }
    } else if (k === 'lo' || k === 'mid' || k === 'hi') t[k].gain.setTargetAtTime(v, now, 0.02);
  }

  // ---------- Envío de valores (solo lo que cambió) ----------
  const ultimo = Array.from({ length: 8 }, () => ({}));
  function poner(ch, k, v) {
    if (ultimo[ch][k] === v) return;
    ultimo[ch][k] = v;
    if (window.AudioBridge && AudioBridge.setChParam) AudioBridge.setChParam(ch, ID[k], v);
    if (!AudioBridge.nativeActive) aplicarWeb(ch, k, v);
  }
  function aplicarCapas() {
    const cb = typeof cancion === 'function' && cancion() ? cancion().combis[actual] : null;
    for (let ch = 0; ch < 8; ch++) {
      const val = valores(cb && cb.capas[ch]);
      for (const k in val) poner(ch, k, val[k]);
    }
  }
  // Para reenviar todo (p. ej. si el motor nativo llega tarde)
  function reenviar() { ultimo.forEach(o => { for (const k in o) delete o[k]; }); aplicarCapas(); }

  // ---------- Se engancha a los cambios de COMBI y de canción ----------
  if (typeof activarCombi === 'function') {
    const base = activarCombi;
    activarCombi = function (c) { base(c); aplicarCapas(); };
  }
  if (typeof aplicarMix === 'function') {
    const base = aplicarMix;
    aplicarMix = function () { base(); aplicarCapas(); };
  }
  window.canalAplicar = aplicarCapas;
  window.canalSnd = snd;
  window.addEventListener('nativeaudioready', reenviar);
  setTimeout(reenviar, 1200);
  setTimeout(reenviar, 4000);
})();
