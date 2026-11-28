// ================= Jessper · library/KontaktReader.cpp =================
// Magic bytes conocidos (primeros 4 bytes del archivo):
//   5E E5 6E B3 / B3 6E E5 5E → Kontakt 1
//   7F A8 90 12               → Kontakt 1.5 (o 2–4.1 big-endian, PowerPC)
//   12 90 A8 7F               → Kontakt 2 – 4.2.1 (little-endian)
//   "…hsin…"  en los primeros 64 bytes + "4KIN" → contenedor NI (Kontakt 4.2.2 – 8)
//   "NI FC"   en los primeros 64 bytes           → monolito (Kontakt 5 – 8)
#include "KontaktReader.h"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>

#include "AudioDecode.h"
#include "KontaktNi.h"
#include "MiniXml.h"

namespace jl {
namespace {

std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
bool endsWith(const std::string& s, const std::string& suf) { return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0; }
bool isAudioName(const std::string& s) {
  const std::string l = lower(s);
  return endsWith(l, ".wav") || endsWith(l, ".ncw") || endsWith(l, ".aif") || endsWith(l, ".aiff");
}
std::string baseName(const std::string& p) {
  const size_t k = p.find_last_of("/\\:");
  return k == std::string::npos ? p : p.substr(k + 1);
}
bool containsBytes(const std::vector<uint8_t>& v, const char* pat) {
  const size_t n = std::strlen(pat);
  if (v.size() < n) return false;
  for (size_t i = 0; i + n <= v.size(); ++i) if (std::memcmp(&v[i], pat, n) == 0) return true;
  return false;
}

// ---------------------------------------------------------------------------------------------
// zlib: el XML de Kontakt 1–4.2.1 va comprimido detrás de una cabecera de tamaño variable.
// Se prueba cada posición con cabecera zlib válida y se acepta la primera que infla a XML.
// ---------------------------------------------------------------------------------------------
bool inflateAt(const ByteSource& src, int64_t off, std::string& out, size_t maxOut) {
  z_stream zs{};
  if (inflateInit(&zs) != Z_OK) return false;
  std::vector<uint8_t> in(65536);
  std::vector<char> buf(65536);
  out.clear();
  int ret = Z_OK;
  int64_t pos = off;
  while (ret != Z_STREAM_END) {
    if (zs.avail_in == 0) {
      const size_t got = src.read(pos, in.data(), in.size());
      if (got == 0) break;
      pos += static_cast<int64_t>(got);
      zs.next_in = in.data();
      zs.avail_in = static_cast<uInt>(got);
    }
    zs.next_out = reinterpret_cast<Bytef*>(buf.data());
    zs.avail_out = static_cast<uInt>(buf.size());
    ret = inflate(&zs, Z_NO_FLUSH);
    if (ret != Z_OK && ret != Z_STREAM_END) break;
    out.append(buf.data(), buf.size() - zs.avail_out);
    if (out.size() > maxOut) { ret = Z_DATA_ERROR; break; }
    if (out.size() >= 64) {                               // corta pronto si no parece XML
      size_t k = 0;
      while (k < out.size() && std::isspace(static_cast<unsigned char>(out[k]))) ++k;
      if (k < out.size() && out[k] != '<' && static_cast<unsigned char>(out[k]) != 0xEF) { ret = Z_DATA_ERROR; break; }
    }
  }
  inflateEnd(&zs);
  if (ret != Z_STREAM_END) return false;
  size_t k = 0;
  if (out.size() >= 3 && static_cast<unsigned char>(out[0]) == 0xEF) k = 3;   // BOM UTF-8
  while (k < out.size() && std::isspace(static_cast<unsigned char>(out[k]))) ++k;
  return k < out.size() && out[k] == '<';
}

// ---------------------------------------------------------------------------------------------
// Propiedades de un nodo: atributos + hijos <V name="…" value="…"/> (estilo Kontakt 2–4)
// ---------------------------------------------------------------------------------------------
using Props = std::map<std::string, std::string>;

Props propsOf(const XmlNode& n) {
  Props p;
  for (auto& a : n.attrs) p[lower(a.first)] = a.second;
  for (auto& k : n.kids) {
    const std::string t = lower(k->tag);
    const std::string* nm = k->attr("name");
    const std::string* val = k->attr("value");
    if (nm && val && (t == "v" || t == "value" || t == "param" || t == "p" || t == "parameter")) p[lower(*nm)] = *val;
    else if (val && k->attrs.size() == 1 && k->kids.empty()) p[t] = *val;
  }
  return p;
}
const std::string* pick(const Props& p, std::initializer_list<const char*> keys) {
  for (const char* k : keys) { auto it = p.find(k); if (it != p.end() && !it->second.empty()) return &it->second; }
  return nullptr;
}
bool num(const Props& p, std::initializer_list<const char*> keys, double& v) {
  const std::string* s = pick(p, keys);
  if (!s) return false;
  char* e = nullptr;
  v = std::strtod(s->c_str(), &e);
  return e != s->c_str();
}
bool isTag(const XmlNode& n, const char* singular) {
  const std::string t = lower(n.tag), s = singular;
  return t == s || endsWith(t, "_" + s) || (endsWith(t, s) && !endsWith(t, s + "s") && t.size() <= s.size() + 4);
}
void collect(const XmlNode& n, const char* singular, std::vector<const XmlNode*>& out) {
  for (auto& k : n.kids) {
    if (isTag(*k, singular)) out.push_back(k.get());
    collect(*k, singular, out);
  }
}
bool hasDesc(const XmlNode& n, const char* singular) {
  for (auto& k : n.kids) if (isTag(*k, singular) || hasDesc(*k, singular)) return true;
  return false;
}
// Primer valor con extensión de audio en el nodo o sus descendientes (sin entrar en otras zonas)
std::string audioPathIn(const XmlNode& n) {
  const Props p = propsOf(n);
  // Kontakt 2–4: <Sample file_ex2="@b…F…x.wav">; Kontakt 1: file / file_ex
  if (const std::string* f = pick(p, {"file_ex2", "file_ex", "file"})) if (isAudioName(*f) || (!f->empty() && (*f)[0] == '@')) return *f;
  for (auto& kv : p) if (isAudioName(kv.second)) return kv.second;
  if (const std::string* f = pick(p, {"filename", "samplefile", "samplefilename", "path", "samplepath"})) return *f;
  for (auto& k : n.kids) {
    if (isTag(*k, "zone")) continue;
    const std::string s = audioPathIn(*k);
    if (!s.empty()) return s;
  }
  return std::string();
}

bool loopEnabled(const std::string& mode) {
  const std::string m = lower(mode);
  return !(m.empty() || m == "0" || m == "off" || m == "no_loop" || m == "none" || m == "false" || m == "oneshot");
}

// Envolvente: nodo descendiente con attack + (decay|release). Se aceptan valores en ms (> 1).
bool envelopeIn(const XmlNode& n, Envelope& e) {
  const Props p = propsOf(n);
  double a = 0, d = 0, s = 0, r = 0, h = 0;
  const bool hasA = num(p, {"attack", "atk", "attacktime"}, a);
  const bool hasR = num(p, {"release", "rel", "releasetime"}, r);
  const bool hasD = num(p, {"decay", "dec", "decaytime"}, d);
  const bool esEnvelope = lower(n.tag).find("envelope") != std::string::npos || pick(p, {"envtype"}) != nullptr;
  if (hasA && (hasR || hasD) && (esEnvelope || a > 1.0 || (hasR && r > 1.0))) {
    e.present = true;
    e.attackMs = static_cast<float>(std::min(10000.0, std::max(1.0, a)));
    e.holdMs = num(p, {"hold", "holdtime"}, h) && h > 0 ? static_cast<float>(std::min(10000.0, h)) : 0.f;
    e.decayMs = hasD && d > 0 ? static_cast<float>(std::min(30000.0, d)) : 0.f;
    e.sustain = num(p, {"sustain", "sus", "sustainlevel"}, s) ? static_cast<float>(std::min(1.0, std::max(0.0, s > 1.0 ? s / 100.0 : s))) : 1.f;
    e.releaseMs = hasR ? static_cast<float>(std::min(30000.0, std::max(5.0, r))) : 250.f;
    return true;
  }
  for (auto& k : n.kids) if (!isTag(*k, "zone") && envelopeIn(*k, e)) return true;
  return false;
}

// ---------------------------------------------------------------------------------------------
// XML de Kontakt 1–4.2.1 → instrumentos unificados
// ---------------------------------------------------------------------------------------------
void mapProgram(const XmlNode& prog, const std::string& fallbackName, FileReport& rep, std::map<std::string, int>& sampleIdx) {
  Instrument ins;
  const Props pp = propsOf(prog);
  const std::string* nm = pick(pp, {"name", "programname", "instname", "instrumentname"});
  ins.name = nm ? *nm : fallbackName;

  std::vector<const XmlNode*> groups, zones;
  collect(prog, "group", groups);
  collect(prog, "zone", zones);
  envelopeIn(prog, ins.env);

  std::vector<Envelope> groupEnv(groups.size());
  std::vector<std::string> groupFile(groups.size());
  for (size_t g = 0; g < groups.size(); ++g) {
    envelopeIn(*groups[g], groupEnv[g]);
    const Props gp = propsOf(*groups[g]);
    for (auto& kv : gp) if (isAudioName(kv.second)) { groupFile[g] = kv.second; break; }   // Kontakt 1: archivo por grupo
  }
  // Lista global de archivos (algunas versiones referencian por índice)
  std::vector<std::string> fileList;
  std::function<void(const XmlNode&)> scanFiles = [&](const XmlNode& n) {
    for (auto& k : n.kids) {
      if (isTag(*k, "zone")) continue;
      const Props kp = propsOf(*k);
      for (auto& kv : kp) if (isAudioName(kv.second)) { fileList.push_back(kv.second); break; }
      scanFiles(*k);
    }
  };
  scanFiles(prog);

  int sinArchivo = 0;
  for (const XmlNode* zn : zones) {
    const Props zp = propsOf(*zn);
    double v;
    int gi = -1;
    if (num(zp, {"groupidx", "groupindex", "group", "groupid"}, v)) gi = static_cast<int>(v);
    else for (const XmlNode* p = zn->parent; p; p = p->parent)
      for (size_t g = 0; g < groups.size(); ++g) if (groups[g] == p) { gi = static_cast<int>(g); p = nullptr; break; }

    std::string path = audioPathIn(*zn);
    if (path.empty() && num(zp, {"sampleidx", "sampleindex", "fileidx", "fileindex", "filenameidx", "sampleid"}, v) &&
        v >= 0 && v < fileList.size())
      path = fileList[static_cast<size_t>(v)];
    if (path.empty() && gi >= 0 && static_cast<size_t>(gi) < groupFile.size()) path = groupFile[gi];
    if (path.empty()) { ++sinArchivo; continue; }
    path = decodeKontaktPath(path);

    Zone z;
    auto it = sampleIdx.find(path);
    if (it == sampleIdx.end()) {
      SampleRef r;
      r.codec = lower(path).find(".ncw") != std::string::npos ? Codec::Ncw : lower(path).find(".aif") != std::string::npos ? Codec::Aiff : Codec::Wav;
      r.path = path;
      rep.samples.push_back(r);
      it = sampleIdx.emplace(path, static_cast<int>(rep.samples.size()) - 1).first;
    }
    z.sample = it->second;
    if (num(zp, {"lowkey", "keylow", "lokey", "lownote", "keyrangelow", "keyrange_low", "keylo"}, v)) z.lo = std::clamp(static_cast<int>(v), 0, 127);
    if (num(zp, {"highkey", "keyhigh", "hikey", "highnote", "keyrangehigh", "keyrange_high", "keyhi"}, v)) z.hi = std::clamp(static_cast<int>(v), 0, 127);
    if (num(zp, {"lowvelocity", "lowvel", "vellow", "velocitylow", "velrangelow", "lovel", "vello"}, v)) z.vlo = std::clamp(static_cast<int>(v), 0, 127);
    if (num(zp, {"highvelocity", "highvel", "velhigh", "velocityhigh", "velrangehigh", "hivel", "velhi"}, v)) z.vhi = std::clamp(static_cast<int>(v), 0, 127);
    if (num(zp, {"rootkey", "root", "rootnote", "keyroot", "unitynote", "basenote"}, v)) z.root = std::clamp(static_cast<int>(v), 0, 127);
    else z.root = std::clamp((z.lo + z.hi) / 2, 0, 127);
    if (z.lo > z.hi) std::swap(z.lo, z.hi);
    if (z.vlo > z.vhi) std::swap(z.vlo, z.vhi);

    std::vector<const XmlNode*> loops;
    collect(*zn, "loop", loops);
    for (const XmlNode* ln : loops) {
      const Props lp = propsOf(*ln);
      double st = 0, len = 0, en = 0;
      const bool hasSt = num(lp, {"loopstart", "start", "loopbegin"}, st);
      const bool hasLen = num(lp, {"looplength", "length", "looplen"}, len);
      const bool hasEn = num(lp, {"loopend", "end"}, en);
      const std::string* mode = pick(lp, {"mode", "loopmode", "type"});
      if (!hasSt || (!hasLen && !hasEn)) continue;
      const int64_t e = hasLen ? static_cast<int64_t>(st + len) : static_cast<int64_t>(en);
      if (e <= static_cast<int64_t>(st)) continue;
      if (mode ? !loopEnabled(*mode) : !(hasLen && len > 0)) continue;
      z.loop = true;
      z.ls = static_cast<int64_t>(st);
      z.le = e;
      break;
    }
    if (gi >= 0 && static_cast<size_t>(gi) < groupEnv.size() && groupEnv[gi].present) z.env = groupEnv[gi];
    ins.zones.push_back(z);
  }
  if (sinArchivo) ins.warnings.push_back(std::to_string(sinArchivo) + " zona(s) sin archivo de muestra");
  if (!ins.zones.empty()) rep.instruments.push_back(std::move(ins));
}

// ---------------------------------------------------------------------------------------------
// Formatos binarios (4.2.2 – 8): nombres de muestras visibles + audio incrustado
// ---------------------------------------------------------------------------------------------
std::vector<std::string> harvestAudioNames(const ByteSource& src) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  auto push = [&](std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '@')) s.erase(s.begin());
    if (s.size() < 5 || !isAudioName(s)) return;
    if (seen.insert(lower(s)).second) out.push_back(s);
  };
  const int64_t chunk = 1 << 20;
  std::string a, w;                                       // acumuladores ASCII y UTF-16LE
  int wPhase = -1;
  for (int64_t base = 0; base < src.size(); base += chunk) {
    const auto v = src.readVec(base, static_cast<size_t>(chunk));
    for (size_t i = 0; i < v.size(); ++i) {
      const uint8_t c = v[i];
      if (c >= 0x20 && c < 0x7F) a += static_cast<char>(c);
      else { push(a); a.clear(); }
      if (a.size() > 512) a.erase(0, a.size() - 512);
      // UTF-16LE: char imprimible seguido de 0x00
      if (i + 1 < v.size() && c >= 0x20 && c < 0x7F && v[i + 1] == 0x00) {
        if (wPhase < 0 || static_cast<int>(i & 1) == wPhase) { w += static_cast<char>(c); wPhase = static_cast<int>(i & 1); ++i; continue; }
      }
      if (!w.empty()) { push(w); w.clear(); wPhase = -1; }
    }
  }
  push(a);
  push(w);
  return out;
}

struct Embedded { int64_t off, len; Codec codec; };

std::vector<Embedded> findEmbeddedAudio(const ByteSource& src) {
  std::vector<Embedded> out;
  const int64_t chunk = 1 << 20, size = src.size();
  static const uint8_t ncwSig[4] = {0x01, 0xA8, 0x9E, 0xD6};
  for (int64_t base = 0; base < size;) {
    const auto v = src.readVec(base, static_cast<size_t>(chunk + 16));
    if (v.size() < 16) break;
    int64_t next = base + chunk;
    for (size_t i = 0; i + 12 <= v.size() && static_cast<int64_t>(i) < chunk; ++i) {
      const int64_t at = base + static_cast<int64_t>(i);
      if (v[i] == 'R' && std::memcmp(&v[i], "RIFF", 4) == 0 && std::memcmp(&v[i + 8], "WAVE", 4) == 0) {
        const int64_t len = static_cast<int64_t>(src.u32le(at + 4)) + 8;
        if (len > 44 && at + len <= size) { out.push_back({at, len, Codec::Wav}); next = at + len; break; }
      } else if (v[i] == 0x01 && std::memcmp(&v[i], ncwSig, 4) == 0 && (v[i + 4] == 0x30 || v[i + 4] == 0x31) && v[i + 5] == 0x01) {
        const int64_t dataOff = src.u32le(at + 24), dataSize = src.u32le(at + 28);
        const int64_t len = dataOff + dataSize;
        if (dataOff >= 120 && len > 120 && at + len <= size) { out.push_back({at, len, Codec::Ncw}); next = at + len; break; }
      } else if (v[i] == 'F' && std::memcmp(&v[i], "FORM", 4) == 0 && (std::memcmp(&v[i + 8], "AIFF", 4) == 0 || std::memcmp(&v[i + 8], "AIFC", 4) == 0)) {
        const int64_t len = static_cast<int64_t>(src.u32be(at + 4)) + 8;
        if (len > 54 && at + len <= size) { out.push_back({at, len, Codec::Aiff}); next = at + len; break; }
      }
    }
    base = next;
  }
  return out;
}

// Reparte el teclado entre las muestras: por raíz (como mapearZonas de app.js) y, si varias
// comparten raíz, en capas de velocity ordenadas por nombre. Sin raíces → modo kit desde C2.
void approximateMapping(Instrument& ins, const std::vector<int>& sampleIdx, const std::vector<int>& roots,
                        const std::vector<std::string>& names) {
  std::map<int, std::vector<int>> porRaiz;               // raíz → índices en sampleIdx
  std::vector<int> sinRaiz;
  for (size_t k = 0; k < sampleIdx.size(); ++k) (roots[k] >= 0 ? porRaiz[roots[k]].push_back(static_cast<int>(k)) : sinRaiz.push_back(static_cast<int>(k)));
  if (porRaiz.empty()) {
    for (size_t k = 0; k < sinRaiz.size() && k < 92; ++k) {
      Zone z;
      z.sample = sampleIdx[sinRaiz[k]];
      z.root = z.lo = z.hi = 36 + static_cast<int>(k);
      ins.zones.push_back(z);
    }
    ins.warnings.push_back("Sin notas en los nombres: modo kit (una muestra por tecla desde C2)");
    return;
  }
  std::vector<int> rs;
  for (auto& kv : porRaiz) rs.push_back(kv.first);
  for (size_t i = 0; i < rs.size(); ++i) {
    const int lo = i == 0 ? 0 : (rs[i - 1] + rs[i]) / 2 + 1;
    const int hi = i + 1 == rs.size() ? 127 : (rs[i] + rs[i + 1]) / 2;
    auto capas = porRaiz[rs[i]];
    std::sort(capas.begin(), capas.end(), [&](int a, int b) { return names[a] < names[b]; });
    const int n = static_cast<int>(capas.size());
    for (int c = 0; c < n; ++c) {
      Zone z;
      z.sample = sampleIdx[capas[c]];
      z.root = rs[i]; z.lo = lo; z.hi = hi;
      z.vlo = c * 128 / n;
      z.vhi = (c + 1) * 128 / n - 1;
      ins.zones.push_back(z);
    }
  }
  if (!sinRaiz.empty()) ins.warnings.push_back(std::to_string(sinRaiz.size()) + " muestra(s) sin nota en el nombre no se mapearon");
}

bool indexBinary(const ByteSource& src, const KontaktHeader& h, const std::string& fileName, const KontaktHints& hints, FileReport& rep) {
  const std::string stem = fileName.substr(0, fileName.find_last_of('.'));
  const auto embedded = findEmbeddedAudio(src);
  const auto names = harvestAudioNames(src);
  Instrument ins;
  ins.name = stem;
  ins.approximate = true;
  std::vector<int> idx, roots;
  std::vector<std::string> nm;

  if (!embedded.empty()) {                                // monolito: el audio está dentro del archivo
    const bool emparejar = names.size() == embedded.size();
    for (size_t k = 0; k < embedded.size(); ++k) {
      SampleRef r;
      r.codec = embedded[k].codec;
      r.offset = embedded[k].off;
      r.embedLen = embedded[k].len;
      r.path = emparejar ? names[k] : stem + " #" + std::to_string(k + 1);
      int root = noteFromName(r.path, hints.octaveOffset);
      if (embedded[k].codec == Codec::Wav) {
        SubSource sub(src, embedded[k].off, embedded[k].len);
        WavInfo wi; std::string e;
        if (wavProbe(sub, wi, e) && wi.smplRoot >= 0) root = wi.smplRoot;     // la raíz del chunk smpl manda
      }
      rep.samples.push_back(r);
      idx.push_back(static_cast<int>(rep.samples.size()) - 1);
      roots.push_back(root);
      nm.push_back(r.path);
    }
    if (!emparejar) ins.warnings.push_back("Nombres de muestras no emparejados con el audio incrustado");
    rep.status = Status::Approximate;
    rep.message = std::to_string(embedded.size()) + " muestra(s) incrustadas · mapeo aproximado por nombre/raíz";
  } else if (!names.empty()) {                             // muestras externas con nombres legibles
    for (const auto& n : names) {
      SampleRef r;
      const std::string l = lower(n);
      r.codec = endsWith(l, ".ncw") ? Codec::Ncw : (endsWith(l, ".aif") || endsWith(l, ".aiff")) ? Codec::Aiff : Codec::Wav;
      r.path = n;
      rep.samples.push_back(r);
      idx.push_back(static_cast<int>(rep.samples.size()) - 1);
      roots.push_back(noteFromName(n, hints.octaveOffset));
      nm.push_back(baseName(n));
    }
    rep.status = Status::Approximate;
    rep.message = std::to_string(names.size()) + " muestra(s) referenciadas · mapeo aproximado por nombre";
  } else if (hints.libraryProtected) {
    rep.status = Status::Encrypted;
    rep.message = "Instrumento protegido de Native Access (Kontakt Player): está encriptado y solo abre en Kontakt";
    return false;
  } else if (hints.instrumentsInFolder == 1 && !hints.siblingSamples.empty()) {
    for (const auto& n : hints.siblingSamples) {
      if (!isAudioName(n)) continue;
      SampleRef r;
      r.codec = endsWith(lower(n), ".ncw") ? Codec::Ncw : Codec::Wav;
      r.path = n;
      rep.samples.push_back(r);
      idx.push_back(static_cast<int>(rep.samples.size()) - 1);
      roots.push_back(noteFromName(n, hints.octaveOffset));
      nm.push_back(baseName(n));
    }
    ins.warnings.push_back("Preset comprimido: se usaron las muestras de su carpeta");
    rep.status = Status::Approximate;
    rep.message = "Preset binario comprimido · mapeo aproximado con las muestras de la carpeta";
  } else {
    rep.status = Status::Unsupported;
    rep.message = h.label + ": el preset está comprimido y no expone sus muestras. Guárdalo en Kontakt como "
                  "\"Patch + Samples\" o expórtalo a SFZ/SF2 y vuelve a importarlo";
    return false;
  }
  approximateMapping(ins, idx, roots, nm);
  if (ins.zones.empty()) { rep.status = Status::Unsupported; rep.message = "No se encontraron muestras mapeables"; return false; }
  rep.instruments.push_back(std::move(ins));
  return true;
}

}  // namespace

// =============================================================================================
int noteFromName(const std::string& name, int octaveOffset) {
  std::string b = baseName(name);
  const size_t dot = b.find_last_of('.');
  if (dot != std::string::npos) b = b.substr(0, dot);
  static const int base[7] = {9, 11, 0, 2, 4, 5, 7};    // a b c d e f g
  int found = -1;
  for (size_t i = 0; i < b.size(); ++i) {
    const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(b[i])));
    if (c < 'a' || c > 'g') continue;
    if (i > 0 && std::isalpha(static_cast<unsigned char>(b[i - 1]))) continue;
    size_t j = i + 1;
    int alt = 0;
    if (j < b.size() && (b[j] == '#' || b[j] == 's' || b[j] == 'S')) { alt = 1; ++j; }
    else if (j < b.size() && b[j] == 'b' && j + 1 < b.size() && (std::isdigit(static_cast<unsigned char>(b[j + 1])) || b[j + 1] == '-')) { alt = -1; ++j; }
    int sign = 1;
    if (j < b.size() && b[j] == '-') { sign = -1; ++j; }
    if (j >= b.size() || !std::isdigit(static_cast<unsigned char>(b[j]))) continue;
    if (j + 1 < b.size() && std::isdigit(static_cast<unsigned char>(b[j + 1]))) continue;
    const int oct = sign * (b[j] - '0');
    const int n = base[c - 'a'] + alt + (oct + octaveOffset) * 12;
    if (n >= 0 && n <= 127) found = n;                    // la última coincidencia gana (como app.js)
  }
  if (found >= 0) return found;
  for (size_t i = 0; i < b.size(); ++i) {                 // "Piano_060" → número MIDI 21..108
    if (!std::isdigit(static_cast<unsigned char>(b[i])) || (i > 0 && std::isdigit(static_cast<unsigned char>(b[i - 1])))) continue;
    size_t j = i;
    while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j]))) ++j;
    if (j - i == 2 || j - i == 3) { const int v = std::atoi(b.substr(i, j - i).c_str()); if (v >= 21 && v <= 108) found = v; }
    i = j;
  }
  return found;
}

KontaktHeader detectKontakt(const ByteSource& src) {
  KontaktHeader h;
  const auto head = src.readVec(0, 64);
  if (head.size() < 4) { h.label = "Archivo vacío"; return h; }
  const uint8_t* b = head.data();
  if ((b[0] == 0x5E && b[1] == 0xE5 && b[2] == 0x6E && b[3] == 0xB3) || (b[0] == 0xB3 && b[1] == 0x6E && b[2] == 0xE5 && b[3] == 0x5E)) {
    h.kind = KontaktKind::Kontakt1; h.bigEndian = b[0] == 0x5E; h.label = "Kontakt 1";
  } else if (b[0] == 0x7F && b[1] == 0xA8 && b[2] == 0x90 && b[3] == 0x12) {
    h.kind = KontaktKind::Kontakt15; h.bigEndian = true; h.label = "Kontakt 1.5 / 2–4 (big-endian)";
  } else if (b[0] == 0x12 && b[1] == 0x90 && b[2] == 0xA8 && b[3] == 0x7F) {
    h.kind = KontaktKind::Kontakt2to421; h.label = "Kontakt 2–4.2.1";
  } else if (containsBytes(head, "NI FC")) {
    h.kind = KontaktKind::Monolith; h.label = "Kontakt 5–8 (monolito)";
  } else if (containsBytes(head, "hsin")) {
    const auto more = src.readVec(0, 4096);
    h.kind = KontaktKind::NiContainer;
    h.label = containsBytes(more, "4KIN") ? "Kontakt 4.2.2–8" : "Contenedor NI (no Kontakt)";
  } else {
    h.label = "Formato desconocido";
  }
  return h;
}

bool extractKontaktXml(const ByteSource& src, std::string& xml, std::string& err) {
  const int64_t scan = std::min<int64_t>(src.size(), 1 << 16);
  const auto head = src.readVec(0, static_cast<size_t>(scan));
  for (size_t i = 0; i + 1 < head.size(); ++i) {
    if (head[i] != 0x78) continue;
    const unsigned cmf = head[i], flg = head[i + 1];
    if (((cmf << 8) | flg) % 31 != 0) continue;
    if (inflateAt(src, static_cast<int64_t>(i), xml, 256u << 20)) return true;
  }
  for (size_t i = 0; i + 5 < head.size(); ++i)            // XML sin comprimir (algunas versiones 1.x)
    if (head[i] == '<' && (std::memcmp(&head[i], "<?xml", 5) == 0)) {
      xml.assign(reinterpret_cast<const char*>(&head[i]), head.size() - i);
      if (src.size() > scan) { auto rest = src.readVec(scan, static_cast<size_t>(src.size() - scan)); xml.append(rest.begin(), rest.end()); }
      return true;
    }
  err = "No se encontró el XML interno (¿archivo encriptado o dañado?)";
  return false;
}

bool indexKontakt(const ByteSource& src, const std::string& ext, const std::string& fileName, const KontaktHints& hints, FileReport& rep) {
  rep.format = lower(ext);
  const KontaktHeader h = detectKontakt(src);
  rep.version = h.label;
  const std::string stem = fileName.substr(0, fileName.find_last_of('.'));

  // Lector exacto (portado de ConvertWithMoss) para Kontakt 4.2 – 8; si falla, mapeo aproximado.
  const bool k2magic = h.kind == KontaktKind::Kontakt2to421 || h.kind == KontaktKind::Kontakt15;
  const bool es42 = k2magic && (h.bigEndian ? (src.u32be(8) >> 16) : src.u16le(8)) == 0x110;
  if (h.kind == KontaktKind::Monolith || h.kind == KontaktKind::NiContainer || es42) {
    FileReport exacto;
    exacto.format = rep.format;
    exacto.version = h.label;
    std::string err;
    const NiResult r = h.kind == KontaktKind::Monolith ? readNiMonolith(src, fileName, exacto, err)
                     : es42 ? readKontakt42(src, h.bigEndian, fileName, exacto, err)
                            : readNiContainerFile(src, fileName, exacto, err);
    if (r == NiResult::Ok) {
      rep = std::move(exacto);
      bool warn = false;
      size_t nz = 0;
      for (auto& in : rep.instruments) { warn |= !in.warnings.empty(); nz += in.zones.size(); }
      rep.status = warn ? Status::Partial : Status::Ok;
      rep.message = std::to_string(rep.instruments.size()) + " instrumento(s), " + std::to_string(nz) + " zona(s)";
      return true;
    }
    if (r == NiResult::Encrypted) { rep.version = exacto.version; rep.status = Status::Encrypted; rep.message = err; return false; }
    if (r == NiResult::NotKontakt) { rep.status = Status::Unsupported; rep.message = err; return false; }
    FileReport aprox;
    aprox.format = rep.format;
    aprox.version = exacto.version.empty() ? h.label : exacto.version;
    const bool ok = indexBinary(src, h, fileName, hints, aprox);
    if (!ok && aprox.status == Status::Unsupported) aprox.message = err + ". " + aprox.message;
    rep = std::move(aprox);
    return ok;
  }

  std::string xml, err;
  if (!extractKontaktXml(src, xml, err)) {
    if (h.kind == KontaktKind::Unknown && !hints.libraryProtected) {
      rep.status = Status::Error; rep.message = "No es un archivo de Kontakt reconocible"; return false;
    }
    if (hints.libraryProtected) {
      rep.status = Status::Encrypted;
      rep.message = "Instrumento protegido de Native Access (Kontakt Player): está encriptado y solo abre en Kontakt";
      return false;
    }
    rep.status = Status::Error; rep.message = err; return false;
  }
  auto doc = parseXml(xml, err);
  if (!doc || doc->kids.empty()) { rep.status = Status::Error; rep.message = "XML de Kontakt ilegible: " + err; return false; }
  if (h.kind == KontaktKind::Unknown) rep.version = "Kontakt 1–4.2.1 (XML)";
  const Props rootProps = doc->kids.empty() ? Props() : propsOf(*doc->kids[0]);
  if (const std::string* v = pick(rootProps, {"version", "kontaktversion", "appversion", "fileversion"})) rep.version += " · v" + *v;

  std::vector<const XmlNode*> programs;
  collect(*doc, "program", programs);
  programs.erase(std::remove_if(programs.begin(), programs.end(), [](const XmlNode* p) { return !hasDesc(*p, "zone"); }), programs.end());
  // Programas anidados (contenedor de un solo programa): se queda el más interno con zonas
  programs.erase(std::remove_if(programs.begin(), programs.end(), [&](const XmlNode* p) {
                   for (const XmlNode* q : programs) if (q != p) for (const XmlNode* a = q->parent; a; a = a->parent) if (a == p) return true;
                   return false;
                 }), programs.end());

  std::map<std::string, int> sampleIdx;
  if (programs.empty()) mapProgram(*doc, stem, rep, sampleIdx);
  else for (size_t i = 0; i < programs.size(); ++i)
    mapProgram(*programs[i], programs.size() > 1 ? stem + " " + std::to_string(i + 1) : stem, rep, sampleIdx);

  if (rep.instruments.empty()) {
    if (const auto emb = findEmbeddedAudio(src); !emb.empty()) return indexBinary(src, h, fileName, hints, rep);
    rep.status = Status::Error;
    rep.message = "El instrumento no tiene zonas con muestras";
    return false;
  }
  // Monolito antiguo (2–4.2.1): XML + audio incrustado → se enlaza por orden de aparición
  if (const auto emb = findEmbeddedAudio(src); !emb.empty() && emb.size() == rep.samples.size()) {
    for (size_t k = 0; k < emb.size(); ++k) { rep.samples[k].codec = emb[k].codec; rep.samples[k].offset = emb[k].off; rep.samples[k].embedLen = emb[k].len; }
    rep.version += " · monolito";
  }
  bool warn = false;
  for (auto& in : rep.instruments) warn |= !in.warnings.empty();
  rep.status = warn ? Status::Partial : Status::Ok;
  size_t nz = 0;
  for (auto& in : rep.instruments) nz += in.zones.size();
  rep.message = std::to_string(rep.instruments.size()) + " instrumento(s), " + std::to_string(nz) + " zona(s)";
  return true;
}

}  // namespace jl
