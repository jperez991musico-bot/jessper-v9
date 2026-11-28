// ================= Jessper · nki.js =================
// Lector de instrumentos de Kontakt (.nki / .nkm, versiones 1 a 8 sin encriptar) en JavaScript,
// para la versión de PC / navegador (en el APK Android lo hace el módulo C++).
//
// La parte binaria (Kontakt 4.2 – 8, monolitos, FastLZ, NCW) está portada de ConvertWithMoss
// (c) Jürgen Moßgraber — https://github.com/git-moss/ConvertWithMoss — LGPL-3.0.
// Este archivo es obra derivada bajo LGPL-3.0; se carga como script independiente y se puede
// reemplazar sin modificar el resto de Jessper.
//
// Uso en la app:
//   · "+ Carpeta": si la carpeta tiene .nki/.nkm se leen con su mapa real y sus muestras
//     (los .wav/.ncw de Samples/ no se importan como instrumentos sueltos).
//   · "+ SF2/NKI": eliges el .nki; si sus muestras están en otra carpeta, se te pide UNA carpeta.
(() => {
  'use strict';

  // ---------------------------------------------------------------------------------------------
  // Lector binario little-endian con control de límites
  // ---------------------------------------------------------------------------------------------
  class R {
    constructor(u8, off = 0, len = u8.length - off) { this.u = u8; this.b = off; this.n = Math.max(0, len); this.p = 0; this.ok = true; this.dv = new DataView(u8.buffer, u8.byteOffset); }
    left() { return this.p < this.n ? this.n - this.p : 0; }
    need(k) { if (!this.ok || this.left() < k) { this.ok = false; return false; } return true; }
    u8() { if (!this.need(1)) return 0; return this.u[this.b + this.p++]; }
    u16() { if (!this.need(2)) return 0; const v = this.dv.getUint16(this.b + this.p, true); this.p += 2; return v; }
    u32() { if (!this.need(4)) return 0; const v = this.dv.getUint32(this.b + this.p, true); this.p += 4; return v; }
    i32() { if (!this.need(4)) return 0; const v = this.dv.getInt32(this.b + this.p, true); this.p += 4; return v; }
    i16() { if (!this.need(2)) return 0; const v = this.dv.getInt16(this.b + this.p, true); this.p += 2; return v; }
    f32() { if (!this.need(4)) return 0; const v = this.dv.getFloat32(this.b + this.p, true); this.p += 4; return v; }
    f64() { if (!this.need(8)) return 0; const v = this.dv.getFloat64(this.b + this.p, true); this.p += 8; return v; }
    u64() { const lo = this.u32(), hi = this.u32(); return hi * 4294967296 + lo; }
    skip(k) { if (this.need(k)) this.p += k; }
    bytes(k) { if (!this.need(k)) return new Uint8Array(0); const v = this.u.subarray(this.b + this.p, this.b + this.p + k); this.p += k; return v; }
    sub(k) { if (!this.need(k)) return new R(this.u, 0, 0); const r = new R(this.u, this.b + this.p, k); this.p += k; return r; }
    peek64() { if (this.left() < 8) return -1; const lo = this.dv.getUint32(this.b + this.p, true), hi = this.dv.getUint32(this.b + this.p + 4, true); return hi * 4294967296 + lo; }
    utf16() {
      const len = this.u32();
      if (!this.ok || len > this.left() / 2) { this.ok = false; return ''; }
      let s = '';
      for (let i = 0; i < len; i++) s += String.fromCharCode(this.u16());
      return s;
    }
  }
  const ascii = (u8, o, n) => { let s = ''; for (let i = 0; i < n && o + i < u8.length; i++) s += String.fromCharCode(u8[o + i]); return s; };

  // ---------------------------------------------------------------------------------------------
  // FastLZ (niveles 1 y 2)
  // ---------------------------------------------------------------------------------------------
  function fastlz(inp, outLen) {
    if (!inp.length) return null;
    const level = (inp[0] >> 5) + 1;
    if (level !== 1 && level !== 2) return null;
    const out = new Uint8Array(outLen);
    let ip = 0, op = 0, ctrl = inp[ip++] & 31, loop = true;
    do {
      if (ctrl >= 32) {
        let len = (ctrl >> 5) - 1, ofs = (ctrl & 31) << 8, ref = op - ofs;
        if (len === 6) {
          if (level === 1) { if (ip >= inp.length) return null; len += inp[ip++]; }
          else { let code; do { if (ip >= inp.length) return null; code = inp[ip++]; len += code; } while (code === 255); }
        }
        if (ip >= inp.length) return null;
        if (level === 1) ref -= inp[ip++];
        else {
          const code = inp[ip++];
          ref -= code;
          if (code === 255 && ofs === (31 << 8)) {
            if (ip + 2 > inp.length) return null;
            ofs = (inp[ip] << 8) + inp[ip + 1]; ip += 2;
            ref = op - ofs - 8191;
          }
        }
        if (op + len + 3 > outLen || ref - 1 < 0) return null;
        if (ip < inp.length) ctrl = inp[ip++]; else loop = false;
        if (ref === op) { const b = out[ref - 1]; for (let k = 0; k < len + 3; k++) out[op++] = b; }
        else { let r = ref - 1; for (let k = 0; k < len + 3; k++) out[op++] = out[r++]; }
      } else {
        ctrl++;
        if (op + ctrl > outLen || ip + ctrl > inp.length) return null;
        out.set(inp.subarray(ip, ip + ctrl), op); op += ctrl; ip += ctrl;
        loop = ip < inp.length;
        if (loop) ctrl = inp[ip++];
      }
    } while (loop);
    return out.subarray(0, op);
  }

  // ---------------------------------------------------------------------------------------------
  // Contenedor NI (Kontakt 5 – 8)
  // ---------------------------------------------------------------------------------------------
  function parseDataChunk(r, c, depth) {
    const size = r.u64();
    if (!r.ok || size < 8 || size - 8 > r.left()) return;
    const b = r.sub(size - 8);
    b.skip(4);
    const type = b.u32();
    b.u32();
    if (!b.ok) return;
    if (type !== 1) {
      const ns = b.peek64();
      if (ns < 8 || ns > b.left()) return;
      parseDataChunk(b.sub(ns), c, depth);
    }
    const d = b.sub(b.left());
    if (type === 101 && !c.haveApp) {                    // Authoring Application
      d.u32(); d.u8();
      const app = d.u32(); d.u32();
      c.haveApp = true; c.isKontakt = app === 2; c.appVersion = d.utf16();
    } else if (type === 106) {                            // Authorization
      d.u32();
      if (d.u32() === 1) { d.u32(); const n = d.u32(); for (let i = 0; i < n && d.ok; i++) if (d.utf16().trim()) c.encrypted = true; }
    } else if (type === 109 && !c.preset) {               // Preset Chunk Item
      d.u32(); d.u32();
      const items = d.u32(), sz = d.u32(); d.u32();
      if (items === 1 && d.ok && sz <= d.left()) c.preset = d.bytes(sz);
    } else if (type === 115) {                            // Sub Tree (FastLZ)
      d.u32();
      const comp = d.u8() > 0;
      if (!d.ok) return;
      if (comp) {
        const unc = d.u32(), cs = d.u32();
        if (!d.ok || cs > d.left() || unc > 256 * 1048576) { c.encrypted = true; return; }
        const raw = fastlz(d.bytes(cs), unc);
        if (!raw) { c.encrypted = true; return; }
        if (depth < 16) parseItem(new R(raw), c, depth + 1);
      } else if (depth < 16) parseItem(d.sub(d.left()), c, depth + 1);
    } else if (type === 116) c.encrypted = true;
  }

  function parseItem(r, c, depth) {
    const size = r.u64();
    if (!r.ok || size < 8 || size - 8 > r.left()) return;
    const b = r.sub(size - 8);
    if (b.u32() !== 1 || ascii(b.u, b.b + b.p, 4) !== 'hsin') return;
    b.skip(4 + 4 + 4 + 16);
    const ds = b.peek64();
    if (ds < 8 || ds > b.left()) return;
    parseDataChunk(b.sub(ds), c, depth);
    b.u32();
    const nk = b.u32();
    for (let i = 0; i < nk && b.ok; i++) {
      b.u32(); b.skip(4); b.u32();
      const s = b.peek64();
      if (s < 8 || s > b.left()) return;
      parseItem(b.sub(s), c, depth);
    }
  }

  // ---------------------------------------------------------------------------------------------
  // Preset de Kontakt (KontaktPresetChunk)
  // ---------------------------------------------------------------------------------------------
  const STRUCT = new Set([0x03, 0x29, 0x28, 0x06, 0x17, 0x32, 0x3A, 0x45, 0x47, 0x4E]);

  function readStructure(r, objectSize, c, depth) {
    const structured = r.u8() > 0;
    if (!r.ok) return false;
    if (!structured) { if (objectSize > 0) c.pub = r.bytes(Math.min(objectSize - 1, r.left())); return r.ok; }
    c.version = r.u16();
    c.priv = r.bytes(r.u32());
    c.pub = r.bytes(r.u32());
    const ks = r.u32();
    if (!r.ok || ks > r.left()) return false;
    const kr = r.sub(ks);
    while (kr.left() > 0 && kr.ok && depth < 64) {
      const k = newChunk();
      if (!readChunk(kr, k, depth + 1)) return false;
      c.kids.push(k);
    }
    return r.ok;
  }
  const newChunk = () => ({ id: -1, version: -1, slot: -1, pub: new Uint8Array(0), priv: new Uint8Array(0), kids: [] });
  function readArray(r, objectSize, hasRef, c, depth) {
    const len = r.u32();
    for (let i = 0; i < len && r.ok; i++) {
      const k = newChunk();
      k.id = hasRef ? r.u32() : -1;
      if (!readStructure(r, objectSize, k, depth + 1)) return false;
      c.kids.push(k);
    }
    return r.ok;
  }
  function readFixedArray(r, size, c) {
    if (r.u8() !== 0) return false;
    c.version = r.u16();
    let slots = size;
    if (c.version >= 0x13) slots = r.u32();
    for (let i = 0; i < slots && r.ok; i++)
      if (r.u8() > 0) { const k = newChunk(); k.slot = i; k.id = r.u16(); k.pub = r.bytes(r.u32()); c.kids.push(k); }
    return r.ok;
  }
  function readChunk(r, c, depth) {
    c.id = r.u16();
    const size = r.u32();
    if (!r.ok || size > r.left()) return false;
    const o = r.sub(size);
    if (c.id === 0x33) { if (!readArray(o, size, false, c, depth)) return false; c.kids.forEach(k => { k.id = 0x04; }); return true; }
    if (c.id === 0x34) return readArray(o, size, true, c, depth);
    if (STRUCT.has(c.id)) return readStructure(o, size, c, depth);
    if (c.id === 0x3B) return readFixedArray(o, 16, c);
    if (c.id === 0x3C) return readFixedArray(o, 32, c);
    c.pub = o.bytes(size);
    return o.ok;
  }

  // Program / Group / Zone / Loop
  function readProgram(c) {
    const p = { name: '', vol: 1, pan: 0, tune: 1, groupSolo: false, groups: [], zones: [] };
    const r = new R(c.pub);
    p.name = r.utf16(); r.f64(); r.u8();
    p.vol = r.f32(); p.pan = r.f32(); p.tune = r.f32();
    r.skip(4); r.u16(); r.u32(); r.u32(); r.u32(); r.u32();
    p.groupSolo = r.u8() > 0;
    if (!r.ok) { if (!(p.vol > 0)) p.vol = 1; if (!(p.tune > 0)) p.tune = 1; }
    for (const k of c.kids) {
      if (k.id === 0x33) for (const g of k.kids) p.groups.push(readGroup(g));
      else if (k.id === 0x34) for (const z of k.kids) { const zz = readZone(z); if (zz) p.zones.push(zz); }
    }
    return p;
  }
  function readGroup(c) {
    const g = { name: '', vol: 1, pan: 0, tune: 1, releaseTrigger: false, muted: false, soloed: false, startMode: 0, cycleClass: -1 };
    const r = new R(c.pub);
    g.name = r.utf16(); g.vol = r.f32(); g.pan = r.f32(); g.tune = r.f32();
    r.u8(); r.u8();
    g.releaseTrigger = r.u8() > 0;
    r.u8(); r.i32(); r.i16(); r.i32(); r.i32();
    g.muted = r.u8() > 0; g.soloed = r.u8() > 0;
    if (!r.ok) { g.releaseTrigger = g.muted = g.soloed = false; }
    for (const k of c.kids) {
      if (k.id !== 0x38 || !k.pub.length) continue;
      const d = k.pub, dv = new DataView(d.buffer, d.byteOffset, d.byteLength);
      for (let i = 0; i < d[0]; i++) {
        const o = 1 + i * 34;
        if (o + 34 > d.length || dv.getUint16(o + 1, true) !== 0x70) break;
        const mode = dv.getUint32(o + 3, true);
        if (mode === 3 || mode === 4) { g.startMode = mode; g.cycleClass = dv.getUint16(o + 21, true); break; }
      }
    }
    return g;
  }
  function readZone(c) {
    const z = { group: c.id, lowVel: 0, highVel: 127, lowKey: 0, highKey: 127, root: 60, filenameId: -1, vol: 1, pan: 0, tune: 1, loops: [] };
    const r = new R(c.pub);
    r.u32(); r.u32(); r.u32();
    z.lowVel = r.u16(); z.highVel = r.u16(); z.lowKey = r.u16(); z.highKey = r.u16();
    r.skip(8);
    z.root = r.u16(); z.vol = r.f32(); z.pan = r.f32(); z.tune = r.f32();
    if (c.version >= 0x9A) { r.u8(); r.u8(); r.u32(); if (r.left() === 0) return null; }
    z.filenameId = r.i32();
    if (!r.ok) return z.filenameId >= 0 ? z : null;
    for (const k of c.kids) {
      if (k.id !== 0x39 || k.pub.length < 2) continue;
      const l = new R(k.pub), on = l.u16();
      for (let i = 0; i < 8 && l.ok; i++)
        if (on & (1 << i)) {
          if (l.u16() !== 0x60) break;
          const lp = { mode: l.i32(), start: l.u32(), length: l.u32() };
          l.u32(); l.u8(); l.f32(); l.u32();
          if (l.left() > 0) l.skip(1);
          if (l.ok) z.loops.push(lp);
        }
    }
    return z;
  }
  function findPrograms(cs, out) { for (const c of cs) { if (c.id === 0x28) out.push(readProgram(c)); else findPrograms(c.kids, out); } }
  function readSlotList(c, out) {
    const r = new R(c.pub), mask = r.bytes(8);
    if (!r.ok) return;
    for (let i = 0; i < 64 && r.ok && r.left() > 0; i++) {
      if (!(mask[i >> 3] & (1 << (i & 7)))) continue;
      const pc = newChunk();
      if (!readChunk(r, pc, 0)) return;
      if (pc.id !== 0x29) continue;
      for (const k of pc.kids) {
        if (k.id !== 0x36) continue;
        const arr = newChunk();
        if (!readArray(new R(k.pub), k.pub.length, false, arr, 0)) continue;
        for (const pr of arr.kids) out.push(readProgram(pr));
      }
    }
  }
  function readFile(r) {
    let path = '';
    const segs = r.u32();
    for (let s = 0; s < segs && r.ok; s++) {
      const t = r.u8();
      if (t === 0) { const d = ascii(r.bytes(2), 0, 2).replace(/[\s\0]+$/, ''); path += d ? d + ':/' : '/'; }
      else if (t === 1) { const d = r.utf16(); path += d ? d + ':/' : '/'; }
      else if (t === 2) path += r.utf16() + '/';
      else if (t === 3) path += '../';
      else if (t === 4 || t === 8 || t === 9) path += r.utf16();
      else if (t !== 6) return null;
    }
    return r.ok ? path : null;
  }
  function readFiles(r) {
    const f = [];
    if (r.left() === 0) return f;
    const n = r.i32();
    for (let i = 0; i < n && r.ok; i++) { const p = readFile(r); if (p === null) break; f.push(p); }
    return f;
  }
  function fileList(top) {
    const fl = top.find(c => c.id === 0x3D) || top.find(c => c.id === 0x4B);
    if (!fl) return [];
    const r = new R(fl.pub);
    if (fl.id === 0x4B && r.u16() === 3) {
      const f = [], n = r.i32();
      r.skip(8);
      for (let i = 0; i + 1 < n && r.ok; i++) { const p = readFile(r); if (p === null) break; f.push(p); if (r.left() > 0) r.skip(28); }
      return f;
    }
    readFiles(r);
    return readFiles(r);
  }

  const baseName = p => String(p).split(/[\\/:]/).pop();
  const stem = p => baseName(p).replace(/\.[^.]+$/, '');
  const codecDe = p => /\.ncw$/i.test(p) ? 'ncw' : /\.aiff?$/i.test(p) ? 'aiff' : 'wav';

  // fillInto → modelo de Jessper (para tocar en vivo: sin release-trigger, 1ª pasada de round-robin)
  function programsToReport(programs, files, mono, fileStem) {
    const rep = { samples: [], instruments: [] }, idx = new Map();
    const monoBy = new Map((mono || []).map(e => [stem(e.name).toLowerCase(), e]));
    for (const p of programs) {
      const ins = { name: p.name || (programs.length > 1 ? `${fileStem} ${rep.instruments.length + 1}` : fileStem), zones: [], warnings: [] };
      const haySolo = p.groupSolo && p.groups.some(g => g.soloed);
      let rel = 0, rr = 0, perdidas = 0;
      for (const z of p.zones) {
        if (z.filenameId < 0) continue;
        const g = p.groups[z.group];
        if (!g) { perdidas++; continue; }
        if (haySolo ? !g.soloed : g.muted) continue;
        if (g.releaseTrigger) { rel++; continue; }
        if ((g.startMode === 3 || g.startMode === 4) && g.cycleClass > 0) { rr++; continue; }
        const path = files[z.filenameId];
        if (path === undefined) { perdidas++; continue; }
        let si = idx.get(path);
        if (si === undefined) {
          const s = { path, codec: codecDe(path), off: 0, len: 0 };
          if (mono) {
            const m = monoBy.get(stem(path).toLowerCase());
            if (!m) { perdidas++; continue; }
            Object.assign(s, { path: m.name, codec: codecDe(m.name), off: m.off, len: m.len });
          }
          rep.samples.push(s); si = rep.samples.length - 1; idx.set(path, si);
        }
        const v = p.vol * g.vol * z.vol, t = z.tune * g.tune * p.tune;
        const zona = {
          s: si, root: clamp(z.root), lo: clamp(Math.min(z.lowKey, z.highKey)), hi: clamp(Math.max(z.lowKey, z.highKey)),
          vlo: clamp(Math.min(z.lowVel, z.highVel)), vhi: clamp(Math.max(z.lowVel, z.highVel)),
          loop: false, ls: 0, le: 0,
          gain: v > 0 ? Math.max(-150, 6 * Math.log2(v)) : -150,
          tune: t > 0 ? 1200 * Math.log2(t) : 0,
        };
        const lp = z.loops.find(l => (l.mode === 1 || l.mode === 2) && l.length > 0);
        if (lp) Object.assign(zona, { loop: true, ls: lp.start, le: lp.start + lp.length });
        ins.zones.push(zona);
      }
      if (rel) ins.warnings.push(`${rel} zona(s) de release-trigger omitidas`);
      if (rr) ins.warnings.push(`${rr} zona(s) round-robin extra omitidas`);
      if (perdidas) ins.warnings.push(`${perdidas} zona(s) sin muestra localizable`);
      if (ins.zones.length) rep.instruments.push(ins);
    }
    if (!rep.instruments.length) throw new Error('El instrumento no tiene zonas con muestras');
    return rep;
  }
  const clamp = n => Math.max(0, Math.min(127, n | 0));

  function presetToReport(preset, mono, fileStem) {
    const top = [], r = new R(preset);
    while (r.left() > 0 && r.ok) { const c = newChunk(); if (!readChunk(r, c, 0)) break; top.push(c); }
    if (!top.length) throw new Error('Preset de Kontakt ilegible');
    const programs = [];
    findPrograms(top, programs);
    for (const c of top) if (c.id === 0x03) for (const k of c.kids) if (k.id === 0x37) readSlotList(k, programs);
    if (!programs.length) throw new Error('No se encontró ningún programa en el preset');
    return programsToReport(programs, fileList(top), mono, fileStem);
  }

  function containerToReport(u8, mono, fileStem) {
    const c = {};
    parseItem(new R(u8), c, 0);
    if (c.haveApp && !c.isKontakt) throw new Error('Es de otro producto de Native Instruments, no de Kontakt');
    if (!c.preset) {
      if (c.encrypted) { const e = new Error('Instrumento protegido de Native Access (encriptado): solo abre en Kontakt'); e.encriptado = true; throw e; }
      throw new Error('No se encontró el preset dentro del contenedor NI');
    }
    const rep = presetToReport(c.preset, mono, fileStem);
    rep.version = c.appVersion ? 'Kontakt ' + c.appVersion : 'Kontakt 5–8';
    return rep;
  }

  function readMonolith(u8, fileName) {
    if (ascii(u8, 0, 16) !== '/\\ NI FC MTD  /\\') throw new Error('Monolito NI dañado');
    const h = new R(u8, 272, 16), count = h.u64();
    if (!count || count > 200000) throw new Error('Monolito sin archivos');
    const tocOff = 288, tocLen = 16 + 600 + count * 640 + 8 + 16 + 16 + 592;
    if (ascii(u8, tocOff, 16) !== '/\\ NI FC TOC  /\\') throw new Error('Tabla de contenidos dañada');
    const t = new R(u8, tocOff, tocLen);
    t.skip(616);
    const files = [];
    for (let i = 0; i < count && t.ok; i++) {
      const idx = t.u64();
      t.skip(16);
      const nb = t.bytes(600);
      let name = '';
      for (let k = 0; k + 1 < nb.length; k += 2) { const ch = nb[k] | (nb[k + 1] << 8); if (!ch) break; name += String.fromCharCode(ch); }
      t.u64();
      files.push({ idx, name: name.trim(), end: t.u64() });
    }
    files.sort((a, b) => a.idx - b.idx);
    const dataStart = tocOff + tocLen, want = /\.nkm$/i.test(fileName) ? '.nkm' : '.nki', emb = [];
    let prev = 0, main = null;
    for (const f of files) {
      const off = dataStart + prev, len = f.end - prev;
      const ln = f.name.toLowerCase();
      if (!main && ln.endsWith(want)) main = u8.subarray(off, off + len);
      else if (ln.endsWith('.wav') || ln.endsWith('.ncw')) emb.push({ off, len, name: f.name });
      prev = f.end;
    }
    if (!main) throw new Error('El monolito no contiene el ' + want);
    const rep = containerToReport(main, emb, stem(fileName));
    rep.version += ' · monolito';
    return rep;
  }

  function readK42(u8, fileName, be) {
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const comp = dv.getUint32(4, !be), unc = dv.getUint32(186, !be);
    if (!comp || !unc || unc > 256 * 1048576 || 222 + comp > u8.length) throw new Error('Kontakt 4.2: cabecera inconsistente');
    const preset = fastlz(u8.subarray(222, 222 + comp), unc);
    if (!preset) { const e = new Error('Kontakt 4.2: preset ilegible (¿encriptado?)'); e.encriptado = true; throw e; }
    const rep = presetToReport(preset, null, stem(fileName));
    const v = be ? [u8[16], u8[17], u8[18]] : [u8[19], u8[18], u8[17]];
    rep.version = 'Kontakt ' + v.join('.');
    return rep;
  }

  // ---------------------------------------------------------------------------------------------
  // Kontakt 1 – 4.1: XML comprimido con zlib
  // ---------------------------------------------------------------------------------------------
  async function inflar(u8) {
    const ds = new DecompressionStream('deflate');
    const w = ds.writable.getWriter();
    w.write(u8).catch(() => {}); w.close().catch(() => {});
    const rd = ds.readable.getReader(), partes = [];
    let total = 0;
    try { for (;;) { const { value, done } = await rd.read(); if (done) break; partes.push(value); total += value.length; if (total > 64 * 1048576) break; } }
    catch (e) { /* datos detrás del stream zlib: se queda lo leído */ }
    const out = new Uint8Array(total);
    let o = 0;
    for (const p of partes) { out.set(p, o); o += p.length; }
    return out;
  }
  async function extraerXml(u8) {
    const lim = Math.min(u8.length - 1, 65536);
    for (let i = 0; i < lim; i++) {
      if (u8[i] !== 0x78 || ((0x78 << 8) | u8[i + 1]) % 31) continue;
      let out;
      try { out = await inflar(u8.subarray(i)); } catch (e) { continue; }
      const txt = new TextDecoder().decode(out).replace(/^﻿/, '').trimStart();
      if (txt.startsWith('<')) return txt;
    }
    const raw = new TextDecoder('latin1').decode(u8), k = raw.indexOf('<?xml');
    if (k >= 0) return new TextDecoder().decode(u8.subarray(k));
    throw new Error('No se encontró el XML interno (¿encriptado o dañado?)');
  }

  // XML mínimo: árbol {tag, at:{}, kids:[]}
  function parseXml(t) {
    const root = { tag: '', at: {}, kids: [], parent: null };
    let cur = root;
    const re = /<!--[\s\S]*?-->|<!\[CDATA\[[\s\S]*?\]\]>|<[?!][^>]*>|<\/([^\s>]+)\s*>|<([^\s/>]+)((?:\s+[^\s=/>]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*(\/?)>/g;
    const ent = s => s.replace(/&(#x[0-9a-f]+|#\d+|amp|lt|gt|quot|apos);/gi, (_, e) =>
      e[0] === '#' ? String.fromCodePoint(e[1] === 'x' || e[1] === 'X' ? parseInt(e.slice(2), 16) : +e.slice(1))
        : { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" }[e.toLowerCase()]);
    let m;
    while ((m = re.exec(t))) {
      if (m[1]) { for (let p = cur; p && p !== root; p = p.parent) if (p.tag === m[1]) { cur = p.parent; break; } continue; }
      if (!m[2]) continue;
      const n = { tag: m[2], at: {}, kids: [], parent: cur };
      const ra = /([^\s=]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g;
      let a;
      while ((a = ra.exec(m[3] || ''))) n.at[a[1]] = ent(a[2] ?? a[3] ?? '');
      cur.kids.push(n);
      if (!m[4]) cur = n;
    }
    return root;
  }
  const lowTag = n => n.tag.toLowerCase();
  const esTag = (n, s) => { const t = lowTag(n); return t === s || t.endsWith('_' + s); };
  function props(n) {
    const p = {};
    for (const k in n.at) p[k.toLowerCase()] = n.at[k];
    for (const k of n.kids) if ((k.tag === 'V' || k.tag === 'v') && k.at.name !== undefined) p[k.at.name.toLowerCase()] = k.at.value ?? '';
    return p;
  }
  const num = (p, ...ks) => { for (const k of ks) if (p[k] !== undefined && p[k] !== '' && !isNaN(+p[k])) return +p[k]; return undefined; };
  function collect(n, s, out) { for (const k of n.kids) { if (esTag(k, s)) out.push(k); collect(k, s, out); } return out; }
  const esAudio = s => /\.(wav|ncw|aiff?)$/i.test(s || '');
  function rutaEn(n) {
    const p = props(n);
    for (const k of ['file_ex2', 'file_ex', 'file']) if (p[k] && (esAudio(p[k]) || p[k][0] === '@')) return p[k];
    for (const k in p) if (esAudio(p[k])) return p[k];
    for (const k of n.kids) { if (esTag(k, 'zone')) continue; const s = rutaEn(k); if (s) return s; }
    return '';
  }
  function decodePath(e) {
    if (!e || e[0] !== '@') return String(e || '').replace(/\\/g, '/');
    let path = '', i = 1;
    const folder = () => { const len = parseInt(e.substr(i, 3), 10); i += 3; const f = e.substr(i, len); i += len; return f; };
    while (i < e.length) {
      const id = e[i++];
      if (id === 'v') { const d = folder(); path += (d.includes(':') ? '' : '/') + d + '/'; }
      else if (id === 'b') path += '../';
      else if (id === 'd') path += folder() + '/';
      else if (id === 'm') folder();
      else if (id === 'F' || id === 'f') { i += id === 'f' ? 6 : 11; path += e.slice(i); break; }
      else break;
    }
    return path.replace(/%([0-9a-f]{4})/gi, (_, h) => String.fromCharCode(parseInt(h, 16)));
  }
  function envDe(n) {
    for (const e of collect(n, 'envelope', [])) {
      const p = props(e);
      const a = num(p, 'attack'), r = num(p, 'release'), d = num(p, 'decay');
      if (a === undefined || (r === undefined && d === undefined)) continue;
      const tipo = (p.envtype || '').toLowerCase();
      return { a: Math.max(1, a), h: num(p, 'hold') || 0, d: d || 0, s: tipo === 'ahd' ? 0 : Math.min(1, Math.max(0, num(p, 'sustain') ?? 1)), r: Math.max(5, tipo === 'ahd' ? (d || 250) : (r ?? 250)) };
    }
    return undefined;
  }
  async function leerXml(u8, fileName) {
    const doc = parseXml(await extraerXml(u8));
    let programs = collect(doc, 'program', []).filter(p => collect(p, 'zone', []).length);
    programs = programs.filter(p => !programs.some(q => q !== p && (() => { for (let a = q.parent; a; a = a.parent) if (a === p) return true; return false; })()));
    if (!programs.length) programs = [doc];
    const rep = { samples: [], instruments: [], version: 'Kontakt 1–4.1 (XML)' }, idx = new Map();
    for (const prog of programs) {
      const pp = props(prog);
      const ins = { name: pp.name || (programs.length > 1 ? `${stem(fileName)} ${rep.instruments.length + 1}` : stem(fileName)), zones: [], warnings: [], env: envDe(prog) };
      const groups = collect(prog, 'group', []);
      const gp = groups.map(g => props(g)), genv = groups.map(g => envDe(g));
      let rel = 0, sin = 0;
      for (const zn of collect(prog, 'zone', [])) {
        const zp = props(zn);
        let gi = num(zp, 'groupidx');
        if (gi === undefined) for (let a = zn.parent; a && gi === undefined; a = a.parent) { const k = groups.indexOf(a); if (k >= 0) gi = k; }
        if (gi !== undefined && gp[gi] && /^(yes|true|1)$/i.test(gp[gi].releasetrigger || '')) { rel++; continue; }
        let path = rutaEn(zn);
        if (!path) { sin++; continue; }
        path = decodePath(path);
        let si = idx.get(path);
        if (si === undefined) { rep.samples.push({ path, codec: codecDe(path), off: 0, len: 0 }); si = rep.samples.length - 1; idx.set(path, si); }
        const lo = num(zp, 'lowkey') ?? 0, hi = num(zp, 'highkey') ?? 127;
        const z = { s: si, lo: clamp(Math.min(lo, hi)), hi: clamp(Math.max(lo, hi)), vlo: clamp(num(zp, 'lowvelocity') ?? 0), vhi: clamp(num(zp, 'highvelocity') ?? 127),
          root: clamp(num(zp, 'rootkey') ?? Math.round((lo + hi) / 2)), loop: false, ls: 0, le: 0, gain: 0, tune: 0, env: (gi !== undefined && genv[gi]) || undefined };
        for (const ln of collect(zn, 'loop', [])) {
          const lp = props(ln), st = num(lp, 'loopstart'), len = num(lp, 'looplength'), mode = (lp.mode || '').toLowerCase();
          if (st !== undefined && len > 0 && (mode === 'until_end' || mode === 'until_release' || mode === '1' || mode === '2')) { z.loop = true; z.ls = st; z.le = st + len; break; }
        }
        ins.zones.push(z);
      }
      if (rel) ins.warnings.push(`${rel} zona(s) de release-trigger omitidas`);
      if (sin) ins.warnings.push(`${sin} zona(s) sin archivo de muestra`);
      if (ins.zones.length) rep.instruments.push(ins);
    }
    if (!rep.instruments.length) throw new Error('El instrumento no tiene zonas con muestras');
    return rep;
  }

  // ---------------------------------------------------------------------------------------------
  // Entrada: detecta la versión y devuelve { version, samples:[{path,codec,off,len}], instruments }
  // ---------------------------------------------------------------------------------------------
  async function leerKontakt(u8, fileName) {
    if (u8.length < 16) throw new Error('Archivo vacío');
    const dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const magic = dv.getUint32(0, false);
    if (ascii(u8, 12, 4) === 'hsin') return containerToReport(u8, null, stem(fileName));
    if (magic === 0x2F5C204E) return readMonolith(u8, fileName);
    if (magic === 0x1290A87F || magic === 0x7FA89012 || magic === 0x01EF85AB || magic === 0xAB85EF01) {
      const be = magic === 0x7FA89012 || magic === 0xAB85EF01;
      if (dv.getUint16(8, !be) === 0x110) return readK42(u8, fileName, be);
    }
    return leerXml(u8, fileName);
  }

  // ---------------------------------------------------------------------------------------------
  // NCW → WAV 16 bits (lo que entiende decodeAudioData)
  // ---------------------------------------------------------------------------------------------
  function ncwAWav(u8) {
    const r = new R(u8);
    if (r.u32() !== 0xD69EA801) throw new Error('No es NCW');
    r.u32();
    const ch = r.u16(), bits = r.u16(), sr = r.u32(), frames = r.u32(), blocksOff = r.u32(), dataOff = r.u32();
    if (ch < 1 || ch > 2 || !sr || ![8, 16, 24, 32].includes(bits)) throw new Error('NCW no soportado');
    const nb = Math.ceil(frames / 512), dv = new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    if (blocksOff + 4 * nb > u8.length) throw new Error('NCW dañado');
    const pcm = new Int16Array(frames * ch), blk = [new Int32Array(512), new Int32Array(512)];
    const sh = bits > 16 ? bits - 16 : 0, up = bits < 16 ? 16 - bits : 0;
    const sext = (v, w) => (w >= 32 ? v | 0 : (v << (32 - w)) >> (32 - w));
    for (let b = 0; b < nb; b++) {
      let pos = dataOff + dv.getUint32(blocksOff + 4 * b, true), ms = false, fl = false;
      for (let c = 0; c < ch; c++) {
        if (pos + 16 > u8.length || dv.getUint32(pos, true) !== 0x3E9A0C16) throw new Error('NCW: bloque dañado');
        const base = dv.getInt32(pos + 4, true), bw = dv.getInt16(pos + 8, true), flags = dv.getUint16(pos + 10, true);
        if (flags & 1) ms = true;
        if (flags & 2) fl = true;
        pos += 16;
        const w = bw > 0 ? bw : bw < 0 ? -bw : bits, bytes = 64 * w;
        if (pos + bytes > u8.length) throw new Error('NCW truncado');
        let acc = 0, nAcc = 0, bi = pos, prev = base;
        const o = blk[c];
        for (let i = 0; i < 512; i++) {
          let v = 0, got = 0;
          while (got < w) {                                   // bits LSB primero
            if (nAcc === 0) { acc = u8[bi++]; nAcc = 8; }
            const take = Math.min(nAcc, w - got);
            v += (acc & ((1 << take) - 1)) * 2 ** got;
            acc >>>= take; nAcc -= take; got += take;
          }
          v = w === 32 ? v | 0 : sext(v, w);
          if (bw > 0) { o[i] = prev; prev = (prev + v) | 0; } else o[i] = v;
        }
        pos += bytes;
      }
      if (ms && ch === 2) for (let i = 0; i < 512; i++) { const m = blk[0][i], s = blk[1][i]; blk[0][i] = (m + s) | 0; blk[1][i] = (m - s) | 0; }
      const f0 = b * 512, n = Math.min(512, frames - f0), fb = new Float32Array(1), ib = new Int32Array(fb.buffer);
      for (let i = 0; i < n; i++) for (let c = 0; c < ch; c++) {
        let v = blk[c][i], s;
        if (fl) { ib[0] = v; s = Math.round(Math.max(-1, Math.min(1, fb[0])) * 32767); }
        else s = Math.max(-32768, Math.min(32767, sh ? v >> sh : v * (1 << up)));
        pcm[(f0 + i) * ch + c] = s;
      }
    }
    const data = pcm.length * 2, out = new ArrayBuffer(44 + data), w = new DataView(out);
    const str = (o, s) => { for (let i = 0; i < 4; i++) w.setUint8(o + i, s.charCodeAt(i)); };
    str(0, 'RIFF'); w.setUint32(4, 36 + data, true); str(8, 'WAVE'); str(12, 'fmt ');
    w.setUint32(16, 16, true); w.setUint16(20, 1, true); w.setUint16(22, ch, true); w.setUint32(24, sr, true);
    w.setUint32(28, sr * ch * 2, true); w.setUint16(32, ch * 2, true); w.setUint16(34, 16, true);
    str(36, 'data'); w.setUint32(40, data, true);
    new Int16Array(out, 44).set(pcm);
    return out;
  }

  // ---------------------------------------------------------------------------------------------
  // Integración con la app (solo PC / navegador: en Android lo hace LibraryBridge + C++)
  // ---------------------------------------------------------------------------------------------
  const ES_INSTR = /\.(nki|nkm)$/i, ES_AUDIO = /\.(wav|ncw|aiff?)$/i, ES_PROT = /\.(nicnt|nkx|nkc|nkr)$/i;
  const rutaRel = f => (f.webkitRelativePath || f.name).replace(/\\/g, '/');
  const dirDe = p => p.split('/').slice(0, -1).join('/');

  // Busca el archivo de una muestra entre los elegidos: por nombre (y .wav ⇄ .ncw), el más cercano al .nki
  function buscarMuestra(path, dirNki, pool) {
    const b = baseName(path).toLowerCase(), st = stem(path).toLowerCase();
    let c = pool.porNombre.get(b) || pool.porRaiz.get(st);
    if (!c) { const l = path.toLowerCase(); c = pool.todos.filter(f => l.endsWith(f.name.toLowerCase())); }
    if (!c || !c.length) return null;
    const comun = (a, z) => { const x = a.split('/'), y = z.split('/'); let n = 0; while (n < x.length && n < y.length && x[n] === y[n]) n++; return n; };
    return c.reduce((m, f) => comun(dirDe(rutaRel(f)), dirNki) > comun(dirDe(rutaRel(m)), dirNki) ? f : m, c[0]);
  }
  function crearPool(files) {
    const pool = { porNombre: new Map(), porRaiz: new Map(), todos: [] };
    for (const f of files) {
      if (!ES_AUDIO.test(f.name)) continue;
      pool.todos.push(f);
      const n = f.name.toLowerCase(), s = stem(n);
      if (!pool.porNombre.has(n)) pool.porNombre.set(n, []);
      pool.porNombre.get(n).push(f);
      if (!pool.porRaiz.has(s)) pool.porRaiz.set(s, []);
      pool.porRaiz.get(s).push(f);
    }
    return pool;
  }

  async function bytesMuestra(s, nkiBytes, pool, dirNki) {
    let datos, nombre = s.path;
    if (s.len > 0) datos = nkiBytes.subarray(s.off, s.off + s.len);
    else {
      const f = buscarMuestra(s.path, dirNki, pool);
      if (!f) return null;
      datos = new Uint8Array(await f.arrayBuffer());
      nombre = f.name;
    }
    if (datos.length >= 4 && datos[0] === 0x01 && datos[1] === 0xA8 && datos[2] === 0x9E && datos[3] === 0xD6) return ncwAWav(datos);
    return datos.slice().buffer;
  }

  // Importa una lista de .nki/.nkm usando "files" como fuente de muestras. Devuelve las que faltaron.
  async function importarNkis(nkis, files, lib) {
    const pool = crearPool(files);
    const protegida = files.some(f => ES_PROT.test(f.name));
    let nPatches = 0, faltan = 0;
    const fallos = [];
    for (let i = 0; i < nkis.length; i++) {
      const f = nkis[i];
      toast(`Kontakt ${i + 1}/${nkis.length}: ${f.name}`, 0);
      let rep;
      const u8 = new Uint8Array(await f.arrayBuffer());
      try { rep = await leerKontakt(u8, f.name); }
      catch (e) {
        fallos.push(`${f.name}: ${(e.encriptado || (protegida && /XML|preset/i.test(e.message))) ? '🔒 encriptado (Native Access)' : e.message}`);
        continue;
      }
      const dirNki = dirDe(rutaRel(f)), sid = new Map();
      for (let k = 0; k < rep.samples.length; k++) {
        const s = rep.samples[k];
        const id = 'nki_' + hash(lib + '|' + rutaRel(f) + '|' + s.path + '|' + s.off);
        if (await db.get('samples', id)) { sid.set(k, id); continue; }
        let datos;
        try { datos = await bytesMuestra(s, u8, pool, dirNki); } catch (e) { console.warn('[NKI]', s.path, e); datos = null; }
        if (!datos) { faltan++; continue; }
        await db.put('samples', { id, kind: 'enc', datos });
        sid.set(k, id);
      }
      for (const ins of rep.instruments) {
        const zonas = ins.zones.filter(z => sid.has(z.s)).map(z => ({
          sampleId: sid.get(z.s), root: z.root, lo: z.lo, hi: z.hi, vlo: z.vlo, vhi: z.vhi,
          loop: z.loop, ls: z.ls, le: z.le, tune: z.tune || 0, gain: z.gain || 0, env: z.env || ins.env,
        }));
        if (!zonas.length) continue;
        patches.push({ id: uid(), nombre: ins.name, lib, zonas, origen: { formato: 'nki', version: rep.version } });
        nPatches++;
      }
      if (rep.instruments.some(x => x.warnings.length)) console.info('[NKI] ' + f.name + ': ' + rep.instruments.flatMap(x => x.warnings).join(' · '));
    }
    return { nPatches, faltan, fallos };
  }

  function resumen(r, lib) {
    let t = `${r.nPatches} patch(es) de Kontakt desde ${lib}`;
    if (r.faltan) t += ` · ⚠️ faltan ${r.faltan} muestra(s)`;
    if (r.fallos.length) { t += ` · ✗ ${r.fallos.length}: ${r.fallos[0]}`; console.warn('[NKI]\n' + r.fallos.join('\n')); }
    return t;
  }

  // Elegir una carpeta (input webkitdirectory) desde un botón: funciona en Chrome, Edge y Electron
  function pedirCarpeta(texto) {
    return new Promise(res => {
      document.getElementById('nkiPedir')?.remove();
      const m = document.createElement('div');
      m.id = 'nkiPedir';
      m.style.cssText = 'position:fixed;inset:0;z-index:9999;background:rgba(0,0,0,.6);display:flex;align-items:center;justify-content:center';
      m.innerHTML = `<div style="background:#1e2126;color:#eee;padding:16px;border-radius:10px;max-width:440px;font:14px sans-serif">
        <p>${texto}</p><p style="display:flex;gap:8px;justify-content:flex-end">
        <button class="btn" data-x>Cancelar</button>
        <label class="btn" style="background:#f0a35e;color:#000">Elegir carpeta<input type="file" webkitdirectory multiple hidden></label></p></div>`;
      const fin = v => { m.remove(); res(v); };
      m.querySelector('[data-x]').onclick = () => fin(null);
      m.querySelector('input').onchange = e => fin([...e.target.files]);
      document.body.append(m);
    });
  }

  if (window.AndroidLib) return;                           // Android: lo hace el módulo nativo

  // "+ Carpeta": si hay instrumentos de Kontakt, se usan con su mapa real
  const importarCarpetaAnterior = importarCarpeta;
  importarCarpeta = async function (files) {
    const nkis = files.filter(f => ES_INSTR.test(f.name));
    if (!nkis.length) return importarCarpetaAnterior(files);
    const lib = (rutaRel(files[0]).split('/')[0]) || 'Kontakt';
    const r = await importarNkis(nkis, files, lib);
    for (const sf of files.filter(f => /\.sf2$/i.test(f.name))) await importarSF2(sf);
    finImport(resumen(r, lib));
  };

  // "+ SF2/NKI": un solo .nki; si sus muestras están fuera, se pide la carpeta de la librería
  const importarSF2Anterior = importarSF2;
  importarSF2 = async function (file) {
    if (!file || !ES_INSTR.test(file.name)) return importarSF2Anterior(file);
    return importarVarios([file]);
  };

  // Programa de Windows (.exe): busca las muestras en el disco junto al .nki, sin preguntar
  async function fuenteAutomatica(nkis) {
    if (!window.JessperPC) return null;
    const vistos = new Map();
    let raiz = '';
    for (const f of nkis) {
      const ruta = JessperPC.rutaDe(f);
      if (!ruta) return null;
      const r = await JessperPC.listarMuestras(ruta);
      raiz = raiz || r.raiz;
      for (const a of r.archivos) if (!vistos.has(a.ruta)) vistos.set(a.ruta, {
        name: a.nombre, webkitRelativePath: a.rel,
        arrayBuffer: async () => { const u = await JessperPC.leer(a.ruta); return u.buffer.slice(u.byteOffset, u.byteOffset + u.byteLength); },
      });
    }
    const files = [...vistos.values()];
    return files.some(f => ES_AUDIO.test(f.name) || ES_PROT.test(f.name)) ? { files, raiz } : null;
  }

  // Varios .nki a la vez: se pide la carpeta de muestras UNA sola vez para todos
  async function importarVarios(files) {
    const nkis = files.filter(f => ES_INSTR.test(f.name));
    const otros = files.filter(f => !ES_INSTR.test(f.name));
    for (const f of otros) if (/\.sf2$/i.test(f.name)) await importarSF2Anterior(f);
    if (!nkis.length) return;
    let externas = 0;
    for (const f of nkis) {
      try { const rep = await leerKontakt(new Uint8Array(await f.arrayBuffer()), f.name); externas += rep.samples.filter(s => !(s.len > 0)).length; }
      catch (e) { /* se informa al importar */ }
    }
    let fuente = [], raizAuto = '';
    const auto = externas ? await fuenteAutomatica(nkis) : null;
    if (auto) { fuente = auto.files; raizAuto = auto.raiz; toast(`Buscando muestras en ${raizAuto}…`, 0); }
    else if (externas) {
      fuente = await pedirCarpeta(`${nkis.length === 1 ? '<b>' + esc(nkis[0].name) + '</b> usa' : nkis.length + ' instrumentos usan'} muestras guardadas aparte.<br>
        Elige la carpeta de la librería (la que contiene <b>Samples</b>).`);
      if (!fuente) { toast('Importación cancelada'); return; }
    }
    const lib = nkis.length === 1 ? stem(nkis[0].name) : (raizAuto || (fuente[0] && rutaRel(fuente[0]).split('/')[0]) || 'Kontakt');
    finImport(resumen(await importarNkis(nkis, fuente, lib), lib));
  }

  // Botones en PC: activa el "+ SF2/NKI" de la interfaz (aunque panel.js lo desactive o lo redibuje)
  // y añade un "+ NKI" propio junto a los demás botones de importar.
  function prepararBotones() {
    for (const inp of document.querySelectorAll('input[type=file]')) {
      if (inp.webkitdirectory || inp.dataset.nki === '1') continue;
      const lab = inp.closest('label');
      const txt = ((inp.accept || '') + ' ' + inp.id + ' ' + (lab ? lab.textContent : '')).toLowerCase();
      if (!/sf2|nki/.test(txt)) continue;
      inp.dataset.nki = '1';
      inp.accept = '.sf2,.nki,.nkm';
      inp.multiple = true;
      inp.disabled = false;
      for (const el of [inp, lab].filter(Boolean)) {
        el.removeAttribute('disabled');
        el.classList.remove('disabled', 'desactivado', 'off', 'inactivo');
        el.style.opacity = '';
        el.style.pointerEvents = '';
      }
      inp.addEventListener('change', ev => {
        const files = [...inp.files];
        if (!files.some(f => ES_INSTR.test(f.name))) return;          // solo SF2: lo maneja la app
        ev.stopImmediatePropagation();
        inp.value = '';
        importarVarios(files);
      }, true);
    }
    if (!document.getElementById('btnNkiPc')) {
      const ref = document.getElementById('inCarpeta')?.closest('label') || document.querySelector('.importar > *');
      if (ref && ref.parentNode) {
        const lab = document.createElement('label');
        lab.className = ref.className || 'btn';
        lab.id = 'btnNkiPc';
        lab.title = 'Instrumentos de Kontakt (.nki / .nkm)';
        lab.innerHTML = '+ NKI<input type="file" accept=".nki,.nkm" multiple hidden data-nki="1">';
        lab.querySelector('input').onchange = e => { const f = [...e.target.files]; e.target.value = ''; if (f.length) importarVarios(f); };
        ref.parentNode.insertBefore(lab, ref.nextSibling);
      }
    }
  }
  prepararBotones();
  let tBotones;
  new MutationObserver(() => { clearTimeout(tBotones); tBotones = setTimeout(prepararBotones, 200); })
    .observe(document.body, { childList: true, subtree: true });

  // id estable (mismo archivo → mismo sample en IndexedDB)
  function hash(s) {
    let a = 2166136261, b = 0x9747b28c;
    for (let i = 0; i < s.length; i++) { const c = s.charCodeAt(i); a = Math.imul(a ^ c, 16777619); b = Math.imul(b ^ c, 0x5bd1e995); }
    return (a >>> 0).toString(36) + (b >>> 0).toString(36);
  }

  window.JessperNKI = { leerKontakt, ncwAWav, decodePath };
})();
