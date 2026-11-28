// ================= Jessper · library/KontaktNi.cpp =================
// Portado a C++ desde ConvertWithMoss (c) Jürgen Moßgraber — LGPL-3.0. Ver KontaktNi.h.
// Clases de origen: FastLZ, NIContainerItem/ChildItem/DataChunk, PresetChunkData,
// SubTreeItemChunkData, AuthorizationChunkData, AuthoringApplicationChunkData,
// KontaktPresetChunk, KontaktPresetAccessor, SlotList, Program, Group, Zone, ZoneLoop,
// FileList, Kontakt5MonolithFormat, Kontakt2Header (4.2) y AbstractKontaktFormat.fillInto.
#include "KontaktNi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace jl {
namespace {

// ---------------------------------------------------------------------------------------------
// Lectura little-endian sobre memoria con control de límites (nunca lee fuera)
// ---------------------------------------------------------------------------------------------
struct Rd {
  const uint8_t* p;
  size_t n, pos = 0;
  bool ok = true;
  Rd(const uint8_t* d, size_t len) : p(d), n(len) {}
  explicit Rd(const std::vector<uint8_t>& v) : p(v.data()), n(v.size()) {}
  size_t left() const { return pos < n ? n - pos : 0; }
  bool need(size_t k) { if (!ok || left() < k) { ok = false; return false; } return true; }
  uint8_t u8() { if (!need(1)) return 0; return p[pos++]; }
  uint16_t u16() { if (!need(2)) return 0; uint16_t v = static_cast<uint16_t>(p[pos] | (p[pos + 1] << 8)); pos += 2; return v; }
  uint32_t u32() { if (!need(4)) return 0; uint32_t v = p[pos] | (p[pos + 1] << 8) | (p[pos + 2] << 16) | (uint32_t(p[pos + 3]) << 24); pos += 4; return v; }
  uint64_t u64() { const uint64_t lo = u32(); const uint64_t hi = u32(); return lo | (hi << 32); }
  int32_t i32() { return static_cast<int32_t>(u32()); }
  int16_t i16() { return static_cast<int16_t>(u16()); }
  float f32() { const uint32_t b = u32(); float f; std::memcpy(&f, &b, 4); return f; }
  double f64() { const uint64_t b = u64(); double d; std::memcpy(&d, &b, 8); return d; }
  void skip(size_t k) { if (need(k)) pos += k; }
  std::vector<uint8_t> bytes(size_t k) {
    if (!need(k)) return {};
    std::vector<uint8_t> v(p + pos, p + pos + k);
    pos += k;
    return v;
  }
  Rd sub(size_t k) { if (!need(k)) return Rd(p, 0); Rd r(p + pos, k); pos += k; return r; }
  std::string utf16() {                                   // longitud (u32, en caracteres) + UTF-16LE
    const uint32_t len = u32();
    if (!ok || len > left() / 2) { ok = false; return std::string(); }
    std::string s;
    for (uint32_t i = 0; i < len; ++i) {
      uint32_t cp = u16();
      if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < len) { const uint32_t lo = u16(); ++i; cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); }
      if (cp < 0x80) s += static_cast<char>(cp);
      else if (cp < 0x800) { s += static_cast<char>(0xC0 | (cp >> 6)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
      else if (cp < 0x10000) { s += static_cast<char>(0xE0 | (cp >> 12)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
      else { s += static_cast<char>(0xF0 | (cp >> 18)); s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); s += static_cast<char>(0x80 | (cp & 0x3F)); }
    }
    return s;
  }
};

// ---------------------------------------------------------------------------------------------
// FastLZ (niveles 1 y 2) — FastLZ.uncompress
// ---------------------------------------------------------------------------------------------
bool fastlz(const uint8_t* in, size_t inLen, size_t outLen, std::vector<uint8_t>& out) {
  out.assign(outLen, 0);
  if (inLen == 0) return false;
  const int level = (in[0] >> 5) + 1;
  if (level != 1 && level != 2) return false;
  size_t ip = 0, op = 0;
  uint32_t ctrl = in[ip++] & 31;
  bool loop = true;
  do {
    if (ctrl >= 32) {
      int64_t len = static_cast<int64_t>(ctrl >> 5) - 1;
      int64_t ofs = static_cast<int64_t>(ctrl & 31) << 8;
      int64_t ref = static_cast<int64_t>(op) - ofs;
      if (len == 6) {
        if (level == 1) { if (ip >= inLen) return false; len += in[ip++]; }
        else { uint32_t code; do { if (ip >= inLen) return false; code = in[ip++]; len += code; } while (code == 255); }
      }
      if (ip >= inLen) return false;
      if (level == 1) ref -= in[ip++];
      else {
        const uint32_t code = in[ip++];
        ref -= code;
        if (code == 255 && ofs == (31 << 8)) {
          if (ip + 2 > inLen) return false;
          ofs = (static_cast<int64_t>(in[ip]) << 8) + in[ip + 1];
          ip += 2;
          ref = static_cast<int64_t>(op) - ofs - 8191;
        }
      }
      if (static_cast<int64_t>(op) + len + 3 > static_cast<int64_t>(outLen) || ref - 1 < 0) return false;
      if (ip < inLen) ctrl = in[ip++]; else loop = false;
      if (ref == static_cast<int64_t>(op)) {
        const uint8_t b = out[static_cast<size_t>(ref - 1)];
        for (int64_t k = 0; k < len + 3; ++k) out[op++] = b;
      } else {
        size_t r = static_cast<size_t>(ref - 1);
        for (int64_t k = 0; k < len + 3; ++k) out[op++] = out[r++];
      }
    } else {
      ++ctrl;
      if (op + ctrl > outLen || ip + ctrl > inLen) return false;
      std::memcpy(&out[op], &in[ip], ctrl);
      op += ctrl; ip += ctrl;
      loop = ip < inLen;
      if (loop) ctrl = in[ip++];
    }
  } while (loop);
  out.resize(op);
  return true;
}

// ---------------------------------------------------------------------------------------------
// Contenedor NI — NIContainerItem / NIContainerDataChunk
// ---------------------------------------------------------------------------------------------
enum : uint32_t { T_TERMINATOR = 1, T_AUTHORING_APP = 101, T_AUTHORIZATION = 106, T_PRESET_CHUNK = 109,
                  T_SUB_TREE = 115, T_ENCRYPTION = 116 };

struct Container {
  bool haveApp = false, isKontakt = false, encrypted = false, havePreset = false;
  std::string appVersion;
  std::vector<uint8_t> preset;
};

void parseItem(Rd r, Container& c, int depth);

void parseDataChunk(Rd r, Container& c, int depth) {
  const uint64_t size = r.u64();
  if (!r.ok || size < 8 || size - 8 > r.left()) return;
  Rd b = r.sub(static_cast<size_t>(size - 8));
  b.skip(4);                                              // dominio
  const uint32_t type = b.u32();
  b.u32();                                                // versión (1)
  if (!b.ok) return;
  if (type != T_TERMINATOR) {                             // la siguiente pieza va ANTES de los datos
    const size_t start = b.pos;
    const uint64_t nsize = Rd(b.p + start, b.left()).u64();
    if (nsize < 8 || nsize > b.left()) return;
    parseDataChunk(Rd(b.p + start, static_cast<size_t>(nsize)), c, depth);
    b.pos = start + static_cast<size_t>(nsize);
  }
  Rd d(b.p + b.pos, b.left());
  switch (type) {
    case T_AUTHORING_APP: {
      if (c.haveApp) break;
      d.u32(); d.u8();
      const uint32_t app = d.u32();
      d.u32();
      const std::string ver = d.utf16();
      c.haveApp = true;
      c.isKontakt = app == 2;
      c.appVersion = ver;
      break;
    }
    case T_AUTHORIZATION: {
      d.u32();
      if (d.u32() == 1) {
        d.u32();
        const uint32_t nPid = d.u32();
        for (uint32_t i = 0; i < nPid && d.ok; ++i) {
          std::string pid = d.utf16();
          if (!pid.empty() && pid.find_first_not_of(" \t") != std::string::npos) c.encrypted = true;
        }
      }
      break;
    }
    case T_PRESET_CHUNK: {
      if (c.havePreset) break;
      d.u32(); d.u32();
      const uint32_t items = d.u32();
      const uint32_t sz = d.u32();
      d.u32();
      if (items == 1 && d.ok && sz <= d.left()) { c.preset = d.bytes(sz); c.havePreset = true; }
      break;
    }
    case T_SUB_TREE: {
      d.u32();
      const bool compressed = d.u8() > 0;
      if (!d.ok) break;
      if (compressed) {
        const uint32_t unc = d.u32(), comp = d.u32();
        if (!d.ok || comp > d.left() || unc > (256u << 20)) { c.encrypted = true; break; }
        std::vector<uint8_t> raw;
        if (!fastlz(d.p + d.pos, comp, unc, raw)) { c.encrypted = true; break; }   // ilegible = encriptado
        if (depth < 16) parseItem(Rd(raw), c, depth + 1);
      } else if (depth < 16) {
        parseItem(Rd(d.p + d.pos, d.left()), c, depth + 1);
      }
      break;
    }
    case T_ENCRYPTION:
      c.encrypted = true;
      break;
    default:
      break;
  }
}

void parseItem(Rd r, Container& c, int depth) {
  const uint64_t size = r.u64();
  if (!r.ok || size < 8 || size - 8 > r.left()) return;
  Rd b = r.sub(static_cast<size_t>(size - 8));
  if (b.u32() != 1) return;
  if (b.left() < 4 || std::memcmp(b.p + b.pos, "hsin", 4) != 0) return;
  b.skip(4 + 4 + 4 + 16);
  const size_t dstart = b.pos;
  const uint64_t dsize = Rd(b.p + dstart, b.left()).u64();
  if (dsize < 8 || dsize > b.left()) return;
  parseDataChunk(Rd(b.p + dstart, static_cast<size_t>(dsize)), c, depth);
  b.pos = dstart + static_cast<size_t>(dsize);
  b.u32();                                                // versión
  const uint32_t nChildren = b.u32();
  for (uint32_t i = 0; i < nChildren && b.ok; ++i) {
    b.u32(); b.skip(4); b.u32();                          // índice, dominio, tipo
    const size_t s = b.pos;
    const uint64_t isz = Rd(b.p + s, b.left()).u64();
    if (isz < 8 || isz > b.left()) return;
    parseItem(Rd(b.p + s, static_cast<size_t>(isz)), c, depth);
    b.pos = s + static_cast<size_t>(isz);
  }
}

// ---------------------------------------------------------------------------------------------
// Preset de Kontakt — KontaktPresetChunk
// ---------------------------------------------------------------------------------------------
enum : int { C_PAR_MOD_BASE = 0x00, C_BANK = 0x03, C_GROUP = 0x04, C_PAR_SCRIPT = 0x06, C_PAR_FX_SEND = 0x17,
             C_PROGRAM = 0x28, C_PROGRAM_CONTAINER = 0x29, C_VOICE_GROUPS = 0x32, C_GROUP_LIST = 0x33,
             C_ZONE_LIST = 0x34, C_PROGRAM_LIST = 0x36, C_SLOT_LIST = 0x37, C_STAR_CRIT_LIST = 0x38,
             C_LOOP_ARRAY = 0x39, C_PARAM_8 = 0x3A, C_PARAM_16 = 0x3B, C_PARAM_32 = 0x3C, C_FILENAME_LIST = 0x3D,
             C_INSERT_BUS = 0x45, C_SAVE_SETTINGS = 0x47, C_FILENAME_LIST_EX = 0x4B, C_QUICK_BROWSE = 0x4E };

struct Chunk {
  int id = -1, version = -1, slot = -1;
  std::vector<uint8_t> pub, priv;
  std::vector<Chunk> kids;
};

bool readChunk(Rd& in, Chunk& c, int depth);

bool readStructure(Rd& in, size_t objectSize, Chunk& c, int depth) {
  const bool structured = in.u8() > 0;
  if (!in.ok) return false;
  if (!structured) { if (objectSize > 0) c.pub = in.bytes(std::min(objectSize - 1, in.left())); return in.ok; }
  c.version = in.u16();
  c.priv = in.bytes(in.u32());
  c.pub = in.bytes(in.u32());
  const uint32_t kidsSize = in.u32();
  if (!in.ok || kidsSize > in.left()) return false;
  Rd kr = in.sub(kidsSize);
  while (kr.left() > 0 && kr.ok && depth < 64) {
    Chunk k;
    if (!readChunk(kr, k, depth + 1)) return false;
    c.kids.push_back(std::move(k));
  }
  return in.ok;
}

bool readArray(Rd& in, size_t objectSize, bool hasRef, Chunk& c, int depth) {
  const uint32_t len = in.u32();
  for (uint32_t i = 0; i < len && in.ok; ++i) {
    Chunk k;
    k.id = hasRef ? static_cast<int>(in.u32()) : -1;
    if (!readStructure(in, objectSize, k, depth + 1)) return false;
    c.kids.push_back(std::move(k));
  }
  return in.ok;
}

bool readFixedArray(Rd& in, int size, Chunk& c) {
  if (in.u8() != 0) return false;
  c.version = in.u16();
  uint32_t slots = static_cast<uint32_t>(size);
  if (c.version >= 0x13) slots = in.u32();
  for (uint32_t i = 0; i < slots && in.ok; ++i)
    if (in.u8() > 0) {
      Chunk k;
      k.slot = static_cast<int>(i);
      k.id = in.u16();
      k.pub = in.bytes(in.u32());
      c.kids.push_back(std::move(k));
    }
  return in.ok;
}

bool readChunk(Rd& in, Chunk& c, int depth) {
  c.id = in.u16();
  const uint32_t size = in.u32();
  if (!in.ok || size > in.left()) return false;
  Rd o = in.sub(size);
  switch (c.id) {
    case C_GROUP_LIST:
      if (!readArray(o, size, false, c, depth)) return false;
      for (auto& k : c.kids) k.id = C_GROUP;
      return true;
    case C_ZONE_LIST: return readArray(o, size, true, c, depth);
    case C_BANK: case C_PROGRAM_CONTAINER: case C_PROGRAM: case C_PAR_SCRIPT: case C_PAR_FX_SEND: case C_VOICE_GROUPS:
    case C_PARAM_8: case C_INSERT_BUS: case C_SAVE_SETTINGS: case C_QUICK_BROWSE:
      return readStructure(o, size, c, depth);
    case C_PARAM_16: return readFixedArray(o, 16, c);
    case C_PARAM_32: return readFixedArray(o, 32, c);
    default: c.pub = o.bytes(size); return o.ok;
  }
}

// ---------------------------------------------------------------------------------------------
// Program / Group / Zone / Loop
// ---------------------------------------------------------------------------------------------
struct KLoop { int mode = 0; uint32_t start = 0, length = 0; };
struct KZone {
  int group = -1, lowVel = 0, highVel = 127, lowKey = 0, highKey = 127, root = 60, filenameId = -1;
  float vol = 1, pan = 0, tune = 1;
  uint32_t sampleStart = 0, sampleEnd = 0, frames = 0;
  std::vector<KLoop> loops;
};
struct KGroup {
  std::string name;
  float vol = 1, pan = 0, tune = 1;
  bool releaseTrigger = false, muted = false, soloed = false;
  int startMode = 0, cycleClass = -1;
};
struct KProgram {
  std::string name;
  float vol = 1, pan = 0, tune = 1;
  bool groupSolo = false;
  std::vector<KGroup> groups;
  std::vector<KZone> zones;
};

void readProgramData(const std::vector<uint8_t>& d, KProgram& p) {
  Rd in(d);
  p.name = in.utf16();
  in.f64();
  in.u8();
  p.vol = in.f32(); p.pan = in.f32(); p.tune = in.f32();
  in.skip(4); in.u16(); in.u32(); in.u32(); in.u32(); in.u32();
  p.groupSolo = in.u8() > 0;
  if (!in.ok) { p.vol = p.vol > 0 ? p.vol : 1; p.tune = p.tune > 0 ? p.tune : 1; }
}

void readGroup(const Chunk& c, KGroup& g) {
  Rd in(c.pub);
  g.name = in.utf16();
  g.vol = in.f32(); g.pan = in.f32(); g.tune = in.f32();
  in.u8(); in.u8();                                       // keyTracking, reverse
  g.releaseTrigger = in.u8() > 0;
  in.u8(); in.i32(); in.i16(); in.i32(); in.i32();
  g.muted = in.u8() > 0;
  g.soloed = in.u8() > 0;
  if (!in.ok) { g.releaseTrigger = g.muted = g.soloed = false; }
  for (const auto& k : c.kids) {
    if (k.id != C_STAR_CRIT_LIST || k.pub.empty()) continue;
    const auto& d = k.pub;
    const int count = d[0];
    for (int i = 0; i < count; ++i) {
      const size_t o = 1 + static_cast<size_t>(i) * 34;
      if (o + 34 > d.size() || (d[o + 1] | (d[o + 2] << 8)) != 0x70) break;
      const uint32_t mode = d[o + 3] | (d[o + 4] << 8) | (d[o + 5] << 16) | (uint32_t(d[o + 6]) << 24);
      if (mode == 3 || mode == 4) { g.startMode = static_cast<int>(mode); g.cycleClass = d[o + 21] | (d[o + 22] << 8); break; }
    }
  }
}

bool readZone(const Chunk& c, KZone& z) {
  z.group = c.id;
  Rd in(c.pub);
  z.sampleStart = in.u32(); z.sampleEnd = in.u32(); in.u32();
  z.lowVel = in.u16(); z.highVel = in.u16(); z.lowKey = in.u16(); z.highKey = in.u16();
  in.skip(8);                                             // fundidos
  z.root = in.u16();
  z.vol = in.f32(); z.pan = in.f32(); z.tune = in.f32();
  if (c.version >= 0x9A) { in.u8(); in.u8(); in.u32(); if (in.left() == 0) return false; }
  z.filenameId = in.i32();
  in.u32(); in.u32(); in.u8();
  z.frames = in.u32();
  if (!in.ok) return z.filenameId >= 0;
  for (const auto& k : c.kids) {
    if (k.id != C_LOOP_ARRAY || k.pub.size() < 2) continue;
    Rd l(k.pub);
    const uint16_t on = l.u16();
    for (int i = 0; i < 8 && l.ok; ++i)
      if (on & (1 << i)) {
        if (l.u16() != 0x60) break;
        KLoop lp;
        lp.mode = l.i32(); lp.start = l.u32(); lp.length = l.u32();
        l.u32(); l.u8(); l.f32(); l.u32();
        if (l.left() > 0) l.skip(1);
        if (l.ok) z.loops.push_back(lp);
      }
  }
  return true;
}

void readProgram(const Chunk& c, KProgram& p) {
  readProgramData(c.pub, p);
  for (const auto& k : c.kids) {
    if (k.id == C_GROUP_LIST)
      for (const auto& g : k.kids) { KGroup kg; readGroup(g, kg); p.groups.push_back(kg); }
    else if (k.id == C_ZONE_LIST)
      for (const auto& z : k.kids) { KZone kz; if (readZone(z, kz)) p.zones.push_back(kz); }
  }
}

void findPrograms(const std::vector<Chunk>& cs, std::vector<KProgram>& out) {
  for (const auto& c : cs) {
    if (c.id == C_PROGRAM) { KProgram p; readProgram(c, p); out.push_back(std::move(p)); }
    else findPrograms(c.kids, out);
  }
}

void readSlotList(const Chunk& c, std::vector<KProgram>& out) {      // NKM: hasta 64 programas
  Rd in(c.pub);
  const auto mask = in.bytes(8);
  if (!in.ok) return;
  for (int i = 0; i < 64 && in.ok && in.left() > 0; ++i) {
    if (!(mask[i / 8] & (1 << (i % 8)))) continue;
    Chunk pc;
    if (!readChunk(in, pc, 0)) return;
    if (pc.id != C_PROGRAM_CONTAINER) continue;
    for (const auto& k : pc.kids) {
      if (k.id != C_PROGRAM_LIST) continue;
      Rd pl(k.pub);
      Chunk arr;
      if (!readArray(pl, k.pub.size(), false, arr, 0)) continue;
      for (auto& pr : arr.kids) { KProgram p; readProgram(pr, p); out.push_back(std::move(p)); }
    }
  }
}

// FileList.readFile: segmentos (unidad, carpeta, "..", archivo)
bool readFile(Rd& in, std::string& path) {
  const uint32_t segs = in.u32();
  for (uint32_t s = 0; s < segs && in.ok; ++s) {
    switch (in.u8()) {
      case 0: { const auto d = in.bytes(2); std::string drv(d.begin(), d.end()); while (!drv.empty() && (drv.back() == ' ' || drv.back() == 0)) drv.pop_back(); path += drv.empty() ? "/" : drv + ":/"; break; }
      case 1: { const std::string drv = in.utf16(); path += drv.empty() ? "/" : drv + ":/"; break; }
      case 2: path += in.utf16() + "/"; break;
      case 3: path += "../"; break;
      case 4: case 8: case 9: path += in.utf16(); break;
      case 6: break;
      default: return false;
    }
  }
  return in.ok;
}

std::vector<std::string> readFiles(Rd& in) {
  std::vector<std::string> f;
  if (in.left() == 0) return f;
  const int32_t n = in.i32();
  for (int32_t i = 0; i < n && in.ok; ++i) { std::string p; if (!readFile(in, p)) break; f.push_back(p); }
  return f;
}

std::vector<std::string> fileList(const std::vector<Chunk>& top) {
  const Chunk* fl = nullptr;
  for (const auto& c : top) if (c.id == C_FILENAME_LIST) { fl = &c; break; }
  if (!fl) for (const auto& c : top) if (c.id == C_FILENAME_LIST_EX) { fl = &c; break; }
  if (!fl) return {};
  Rd in(fl->pub);
  if (fl->id == C_FILENAME_LIST_EX) {
    const uint16_t ver = in.u16();
    if (ver == 3) {                                       // readFilesV2
      std::vector<std::string> f;
      const int32_t n = in.i32();
      in.skip(8);
      for (int32_t i = 0; i + 1 < n && in.ok; ++i) {
        std::string p;
        if (!readFile(in, p)) break;
        f.push_back(p);
        if (in.left() > 0) in.skip(4 + 4 + 20);
      }
      return f;
    }
  }
  readFiles(in);                                          // archivos especiales
  return readFiles(in);
}

std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
std::string baseNoExt(const std::string& p) {
  std::string b = p.substr(p.find_last_of("/\\:") == std::string::npos ? 0 : p.find_last_of("/\\:") + 1);
  const size_t d = b.find_last_of('.');
  return d == std::string::npos ? b : b.substr(0, d);
}
Codec codecOf(const std::string& p) {
  const std::string l = lower(p);
  if (l.size() >= 4 && l.compare(l.size() - 4, 4, ".ncw") == 0) return Codec::Ncw;
  if (l.find(".aif") != std::string::npos) return Codec::Aiff;
  return Codec::Wav;
}

struct Embedded { int64_t off, len; std::string name; };

// AbstractKontaktFormat.fillInto → modelo unificado de Jessper
NiResult programsToReport(const std::vector<KProgram>& programs, const std::vector<std::string>& files,
                          const std::vector<Embedded>* mono, const std::string& stem, FileReport& rep, std::string& err) {
  std::map<std::string, int> sampleIdx;
  std::map<std::string, const Embedded*> monoByName;
  if (mono) for (const auto& e : *mono) monoByName[lower(baseNoExt(e.name))] = &e;
  for (const auto& p : programs) {
    Instrument ins;
    ins.name = !p.name.empty() ? p.name : (programs.size() > 1 ? stem + " " + std::to_string(rep.instruments.size() + 1) : stem);
    const bool haySolo = p.groupSolo && std::any_of(p.groups.begin(), p.groups.end(), [](const KGroup& g) { return g.soloed; });
    int rel = 0, rr = 0, perdidas = 0;
    for (const auto& z : p.zones) {
      if (z.filenameId < 0) continue;
      if (z.group < 0 || static_cast<size_t>(z.group) >= p.groups.size()) { ++perdidas; continue; }
      const KGroup& g = p.groups[static_cast<size_t>(z.group)];
      if (haySolo ? !g.soloed : g.muted) continue;
      if (g.releaseTrigger) { ++rel; continue; }                       // suena al soltar: no en note-on
      if ((g.startMode == 3 || g.startMode == 4) && g.cycleClass > 0) { ++rr; continue; }   // round-robin: 1ª pasada
      if (static_cast<size_t>(z.filenameId) >= files.size()) { ++perdidas; continue; }
      const std::string& path = files[static_cast<size_t>(z.filenameId)];
      auto it = sampleIdx.find(path);
      if (it == sampleIdx.end()) {
        SampleRef r;
        r.codec = codecOf(path);
        r.path = path;
        if (mono) {
          auto m = monoByName.find(lower(baseNoExt(path)));
          if (m == monoByName.end()) { ++perdidas; continue; }
          r.offset = m->second->off;
          r.embedLen = m->second->len;
          r.codec = codecOf(m->second->name);
          r.path = m->second->name;
        }
        rep.samples.push_back(r);
        it = sampleIdx.emplace(path, static_cast<int>(rep.samples.size()) - 1).first;
      }
      Zone o;
      o.sample = it->second;
      o.lo = std::clamp(z.lowKey, 0, 127); o.hi = std::clamp(z.highKey, 0, 127);
      o.vlo = std::clamp(z.lowVel, 0, 127); o.vhi = std::clamp(z.highVel, 0, 127);
      if (o.lo > o.hi) std::swap(o.lo, o.hi);
      if (o.vlo > o.vhi) std::swap(o.vlo, o.vhi);
      o.root = std::clamp(z.root, 0, 127);
      const double v = static_cast<double>(p.vol) * g.vol * z.vol;
      o.gainDb = static_cast<float>(v <= 0 ? -150.0 : std::max(-150.0, 6.0 * std::log2(v)));
      const double t = static_cast<double>(z.tune) * g.tune * p.tune;
      o.tuneCents = t > 0 ? static_cast<float>(1200.0 * std::log2(t)) : 0.f;
      o.pan = std::max(-1.f, std::min(1.f, p.pan + g.pan + z.pan));
      for (const auto& l : z.loops)
        if ((l.mode == 1 || l.mode == 2) && l.length > 0) { o.loop = true; o.ls = l.start; o.le = static_cast<int64_t>(l.start) + l.length; break; }
      ins.zones.push_back(o);
    }
    if (rel) ins.warnings.push_back(std::to_string(rel) + " zona(s) de release-trigger omitidas");
    if (rr) ins.warnings.push_back(std::to_string(rr) + " zona(s) round-robin extra omitidas (se usa la 1ª pasada)");
    if (perdidas) ins.warnings.push_back(std::to_string(perdidas) + " zona(s) sin muestra localizable");
    if (!ins.zones.empty()) rep.instruments.push_back(std::move(ins));
  }
  if (rep.instruments.empty()) { err = "El instrumento no tiene zonas con muestras (¿solo script o vacío?)"; return NiResult::Failed; }
  return NiResult::Ok;
}

NiResult presetToReport(const std::vector<uint8_t>& preset, const std::vector<Embedded>* mono, const std::string& stem,
                        FileReport& rep, std::string& err) {
  std::vector<Chunk> top;
  Rd in(preset);
  while (in.left() > 0 && in.ok) {
    Chunk c;
    if (!readChunk(in, c, 0)) break;
    top.push_back(std::move(c));
  }
  if (top.empty()) { err = "Preset de Kontakt ilegible"; return NiResult::Failed; }
  std::vector<KProgram> programs;
  findPrograms(top, programs);
  for (const auto& c : top)
    if (c.id == C_BANK)
      for (const auto& k : c.kids) if (k.id == C_SLOT_LIST) readSlotList(k, programs);
  if (programs.empty()) { err = "No se encontró ningún programa en el preset"; return NiResult::Failed; }
  return programsToReport(programs, fileList(top), mono, stem, rep, err);
}

std::string stemOf(const std::string& f) { const size_t d = f.find_last_of('.'); return d == std::string::npos ? f : f.substr(0, d); }

NiResult containerToReport(const std::vector<uint8_t>& data, const std::vector<Embedded>* mono, const std::string& fileName,
                           FileReport& rep, std::string& err) {
  Container c;
  parseItem(Rd(data), c, 0);
  if (c.haveApp && !c.isKontakt) { err = "El archivo es de otro producto de Native Instruments, no de Kontakt"; return NiResult::NotKontakt; }
  if (!c.havePreset) {
    if (c.encrypted) { err = "Instrumento protegido de Native Access (encriptado): solo abre en Kontakt"; return NiResult::Encrypted; }
    err = "No se encontró el preset dentro del contenedor NI";
    return NiResult::Failed;
  }
  if (!c.appVersion.empty()) rep.version = "Kontakt " + c.appVersion;
  return presetToReport(c.preset, mono, stemOf(fileName), rep, err);
}

}  // namespace

// =============================================================================================
NiResult readNiContainerFile(const ByteSource& src, const std::string& fileName, FileReport& rep, std::string& err) {
  if (src.size() > (512LL << 20)) { err = "Archivo demasiado grande para un preset"; return NiResult::Failed; }
  const auto data = src.readVec(0, static_cast<size_t>(src.size()));
  return containerToReport(data, nullptr, fileName, rep, err);
}

NiResult readNiMonolith(const ByteSource& src, const std::string& fileName, FileReport& rep, std::string& err) {
  // Kontakt5MonolithFormat: cabecera 288 bytes, TOC (16 + 600 + n×640 + 8 + 16 + 16 + 592), archivos seguidos
  const auto head = src.readVec(0, 288);
  if (head.size() < 288 || std::memcmp(head.data(), "/\\ NI FC MTD  /\\", 16) != 0) { err = "Monolito NI dañado"; return NiResult::Failed; }
  for (int i = 0; i < 8; ++i) if (head[264 + i] != 0xF0) { err = "Monolito NI dañado"; return NiResult::Failed; }
  Rd h(head.data() + 272, 16);
  const uint64_t count = h.u64();
  if (count == 0 || count > 200000) { err = "Monolito NI sin archivos"; return NiResult::Failed; }
  const int64_t tocOff = 288, tocLen = 16 + 600 + static_cast<int64_t>(count) * 640 + 8 + 16 + 16 + 592;
  const auto toc = src.readVec(tocOff, static_cast<size_t>(tocLen));
  if (static_cast<int64_t>(toc.size()) < tocLen || std::memcmp(toc.data(), "/\\ NI FC TOC  /\\", 16) != 0) { err = "Tabla de contenidos del monolito dañada"; return NiResult::Failed; }
  Rd t(toc);
  t.skip(16 + 600);
  std::map<uint64_t, std::pair<std::string, uint64_t>> files;           // índice → (nombre, fin)
  for (uint64_t i = 0; i < count && t.ok; ++i) {
    const uint64_t idx = t.u64();
    t.skip(16);
    std::string name;
    for (int k = 0; k < 300; ++k) {
      const uint16_t ch = t.u16();
      if (ch == 0) { t.skip(static_cast<size_t>(2 * (299 - k))); break; }
      if (ch < 0x80) name += static_cast<char>(ch);
      else if (ch < 0x800) { name += static_cast<char>(0xC0 | (ch >> 6)); name += static_cast<char>(0x80 | (ch & 0x3F)); }
      else { name += static_cast<char>(0xE0 | (ch >> 12)); name += static_cast<char>(0x80 | ((ch >> 6) & 0x3F)); name += static_cast<char>(0x80 | (ch & 0x3F)); }
    }
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    t.u64();
    files[idx] = {name, t.u64()};
  }
  const int64_t dataStart = tocOff + tocLen;
  std::vector<Embedded> emb;
  std::vector<uint8_t> main;
  const std::string want = lower(fileName).size() > 4 && lower(fileName).compare(lower(fileName).size() - 4, 4, ".nkm") == 0 ? ".nkm" : ".nki";
  uint64_t prev = 0;
  for (const auto& kv : files) {
    const uint64_t end = kv.second.second;
    if (end < prev) { err = "Monolito con offsets inválidos"; return NiResult::Failed; }
    const int64_t off = dataStart + static_cast<int64_t>(prev), len = static_cast<int64_t>(end - prev);
    const std::string ln = lower(kv.second.first);
    if (main.empty() && ln.size() > 4 && ln.compare(ln.size() - 4, 4, want) == 0) main = src.readVec(off, static_cast<size_t>(std::min<int64_t>(len, 512LL << 20)));
    else if (ln.size() > 4 && (ln.compare(ln.size() - 4, 4, ".wav") == 0 || ln.compare(ln.size() - 4, 4, ".ncw") == 0)) emb.push_back({off, len, kv.second.first});
    prev = end;
  }
  if (main.empty()) { err = "El monolito no contiene el archivo " + want; return NiResult::Failed; }
  const NiResult r = containerToReport(main, &emb, fileName, rep, err);
  if (r == NiResult::Ok) rep.version += " · monolito";
  return r;
}

NiResult readKontakt42(const ByteSource& src, bool be, const std::string& fileName, FileReport& rep, std::string& err) {
  auto u32 = [&](int64_t o) { return be ? src.u32be(o) : src.u32le(o); };
  const uint32_t compLen = u32(4), uncLen = u32(186);
  const auto ver = src.readVec(16, 4);
  if (ver.size() == 4) {
    const int a = be ? ver[0] : ver[3], b = be ? ver[1] : ver[2], c = be ? ver[2] : ver[1];
    rep.version = "Kontakt " + std::to_string(a) + "." + std::to_string(b) + "." + std::to_string(c);
  }
  if (compLen == 0 || uncLen == 0 || uncLen > (256u << 20) || 222 + static_cast<int64_t>(compLen) > src.size()) { err = "Kontakt 4.2: cabecera inconsistente"; return NiResult::Failed; }
  const auto comp = src.readVec(222, compLen);
  std::vector<uint8_t> preset;
  if (!fastlz(comp.data(), comp.size(), uncLen, preset)) { err = "Kontakt 4.2: preset ilegible (¿encriptado?)"; return NiResult::Encrypted; }
  return presetToReport(preset, nullptr, stemOf(fileName), rep, err);
}

std::string decodeKontaktPath(const std::string& e) {
  if (e.empty() || e[0] != '@') { std::string s = e; std::replace(s.begin(), s.end(), '\\', '/'); return s; }
  std::string path;
  size_t i = 1;
  auto folder = [&](std::string& out) {
    if (i + 3 > e.size()) return false;
    const int len = std::atoi(e.substr(i, 3).c_str());
    i += 3;
    if (len < 0 || i + static_cast<size_t>(len) > e.size()) return false;
    out = e.substr(i, static_cast<size_t>(len));
    i += static_cast<size_t>(len);
    return true;
  };
  while (i < e.size()) {
    const char id = e[i++];
    std::string f;
    if (id == 'v') { if (!folder(f)) break; if (f.find(':') == std::string::npos) path += '/'; path += f + "/"; }
    else if (id == 'b') path += "../";
    else if (id == 'd') { if (!folder(f)) break; path += f + "/"; }
    else if (id == 'm') { if (!folder(f)) break; }
    else if (id == 'F' || id == 'f') {
      i += id == 'f' ? 6 : 11;
      if (i <= e.size()) path += e.substr(i);
      break;
    } else break;
  }
  std::string out;                                        // %XXXX → UTF-8
  for (size_t k = 0; k < path.size(); ++k) {
    if (path[k] == '%' && k + 4 < path.size() && std::isxdigit(static_cast<unsigned char>(path[k + 1])) && std::isxdigit(static_cast<unsigned char>(path[k + 2])) &&
        std::isxdigit(static_cast<unsigned char>(path[k + 3])) && std::isxdigit(static_cast<unsigned char>(path[k + 4]))) {
      const unsigned cp = static_cast<unsigned>(std::strtoul(path.substr(k + 1, 4).c_str(), nullptr, 16));
      if (cp < 0x80) out += static_cast<char>(cp);
      else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
      else { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
      k += 4;
    } else out += path[k];
  }
  return out;
}

}  // namespace jl
