// ================= Jessper · library/Sf2Index.cpp =================
// Indexador SF2 "perezoso": lee SOLO el chunk pdta (presets, zonas, generadores; pocos KB)
// y anota dónde está cada sample dentro de 'smpl'. El audio NO se toca hasta activar el patch.
// Con un SF2 de 500 MB, indexar cuesta lo mismo que con uno de 1 MB.
//
// Mejoras frente al lector JS anterior (app.js parseSF2):
//   · estéreo real (samples izquierdo+derecho enlazados → un sample estéreo)
//   · envolvente de volumen (gens 33–38) → ADSR
//   · afinación fina/gruesa + pitchCorrection, atenuación, pan, offsets de inicio/fin/loop
//   · generadores de preset sumados a los de instrumento (como manda la especificación 2.04)
#include "Sf2Index.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace jl {
namespace {

struct Gen { bool set = false; int16_t amt = 0; uint8_t lo = 0, hi = 127; };
using Gens = std::array<Gen, 61>;

struct Shdr { std::string name; uint32_t start, end, ls, le, rate; uint8_t pitch; int8_t corr; uint16_t link, type; };

enum : int { G_START = 0, G_END = 1, G_LS = 2, G_LE = 3, G_START_C = 4, G_END_C = 12, G_PAN = 17,
             G_DELAY = 33, G_ATK = 34, G_HOLD = 35, G_DEC = 36, G_SUS = 37, G_REL = 38,
             G_INST = 41, G_KEY = 43, G_VEL = 44, G_LS_C = 45, G_ATTEN = 48, G_LE_C = 50,
             G_COARSE = 51, G_FINE = 52, G_SAMPLE = 53, G_MODES = 54, G_ROOT = 58 };

inline float tcToMs(int tc) { return 1000.f * std::pow(2.f, static_cast<float>(tc) / 1200.f); }

std::string cstr(const uint8_t* p, size_t n) {
  std::string s;
  for (size_t i = 0; i < n && p[i]; ++i) s += static_cast<char>(p[i] < 0x20 ? ' ' : p[i]);
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s;
}

}  // namespace

bool indexSf2(const ByteSource& src, FileReport& rep) {
  rep.format = "sf2";
  rep.version = "SoundFont 2";
  if (src.fourcc(0) != "RIFF" || src.fourcc(8) != "sfbk") {
    rep.status = Status::Error; rep.message = "No es un SoundFont 2 válido"; return false;
  }
  int64_t smplOff = -1, smplSize = 0, sm24Off = -1;
  std::map<std::string, std::vector<uint8_t>> pd;          // sub-chunks de pdta
  for (int64_t o = 12; o + 12 <= src.size();) {
    const std::string id = src.fourcc(o);
    const int64_t sz = src.u32le(o + 4);
    if (id == "LIST") {
      const std::string type = src.fourcc(o + 8);
      for (int64_t q = o + 12; q + 8 <= std::min(src.size(), o + 8 + sz);) {
        const std::string cid = src.fourcc(q);
        const int64_t csz = src.u32le(q + 4);
        if (type == "sdta" && cid == "smpl") { smplOff = q + 8; smplSize = csz; }
        else if (type == "sdta" && cid == "sm24") sm24Off = q + 8;
        else if (type == "pdta") pd[cid] = src.readVec(q + 8, static_cast<size_t>(csz));
        q += 8 + csz + (csz & 1);
      }
    }
    o += 8 + sz + (sz & 1);
  }
  for (const char* c : {"phdr", "pbag", "pgen", "inst", "ibag", "igen", "shdr"})
    if (!pd.count(c)) { rep.status = Status::Error; rep.message = std::string("SF2 inválido: falta ") + c; return false; }
  if (smplOff < 0) { rep.status = Status::Error; rep.message = "SF2 sin audio (chunk smpl)"; return false; }

  auto u16 = [](const std::vector<uint8_t>& v, size_t o) { return static_cast<uint16_t>(v[o] | (v[o + 1] << 8)); };
  auto u32 = [](const std::vector<uint8_t>& v, size_t o) { return static_cast<uint32_t>(v[o] | (v[o + 1] << 8) | (v[o + 2] << 16) | (uint32_t(v[o + 3]) << 24)); };

  const auto& P = pd["phdr"]; const auto& PB = pd["pbag"]; const auto& PG = pd["pgen"];
  const auto& I = pd["inst"]; const auto& IB = pd["ibag"]; const auto& IG = pd["igen"]; const auto& S = pd["shdr"];
  const size_t nP = P.size() / 38, nPB = PB.size() / 4, nPG = PG.size() / 4, nI = I.size() / 22,
               nIB = IB.size() / 4, nIG = IG.size() / 4, nS = S.size() / 46;

  std::vector<Shdr> sh(nS);
  for (size_t i = 0; i < nS; ++i) {
    const size_t o = i * 46;
    sh[i] = {cstr(&S[o], 20), u32(S, o + 20), u32(S, o + 24), u32(S, o + 28), u32(S, o + 32), u32(S, o + 36),
             S[o + 40], static_cast<int8_t>(S[o + 41]), u16(S, o + 42), u16(S, o + 44)};
  }
  auto gensOf = [&](const std::vector<uint8_t>& bags, size_t nBags, const std::vector<uint8_t>& gens, size_t nGens, size_t b) {
    Gens g{};
    if (b >= nBags) return g;
    const size_t g0 = u16(bags, b * 4), g1 = (b + 1 < nBags) ? u16(bags, (b + 1) * 4) : g0;
    for (size_t k = g0; k < g1 && k < nGens; ++k) {
      const uint16_t op = u16(gens, k * 4);
      if (op > 60) continue;
      g[op].set = true;
      g[op].amt = static_cast<int16_t>(u16(gens, k * 4 + 2));
      g[op].lo = gens[k * 4 + 2]; g[op].hi = gens[k * 4 + 3];
    }
    return g;
  };
  auto merge = [](Gens base, const Gens& over) { for (size_t i = 0; i < base.size(); ++i) if (over[i].set) base[i] = over[i]; return base; };

  // (sample, startOff, endOff) → índice en rep.samples
  std::map<std::tuple<int, int, int>, int> refIdx;
  auto refFor = [&](int si, int startOff, int endOff) -> int {
    auto key = std::make_tuple(si, startOff, endOff);
    auto it = refIdx.find(key);
    if (it != refIdx.end()) return it->second;
    const Shdr& s = sh[si];
    const int64_t st = static_cast<int64_t>(s.start) + startOff, en = static_cast<int64_t>(s.end) + endOff;
    if (en <= st || st < 0 || (st * 2) >= smplSize) return -1;
    SampleRef r;
    r.codec = Codec::Sf2;
    r.path = s.name;
    r.offset = smplOff + st * 2;
    r.frames = en - st;
    r.rate = s.rate ? static_cast<int>(s.rate) : 44100;
    if (sm24Off >= 0) r.offset24 = sm24Off + st;
    if ((s.type & 4) && s.link < nS && (sh[s.link].type & 2) && sh[s.link].end - sh[s.link].start == s.end - s.start)
      r.offsetR = smplOff + (static_cast<int64_t>(sh[s.link].start) + startOff) * 2;   // estéreo enlazado
    rep.samples.push_back(r);
    const int idx = static_cast<int>(rep.samples.size()) - 1;
    refIdx[key] = idx;
    return idx;
  };

  for (size_t p = 0; p + 1 < nP; ++p) {                       // el último phdr es "EOP"
    const size_t o = p * 38;
    Instrument ins;
    ins.name = cstr(&P[o], 20);
    if (ins.name.empty()) ins.name = "Preset " + std::to_string(p);
    ins.program = u16(P, o + 20);
    ins.bank = u16(P, o + 22);
    const size_t b0 = u16(P, o + 24), b1 = u16(P, o + 38 + 24);
    Gens pGlobal{};
    for (size_t b = b0; b < b1 && b < nPB; ++b) {
      const Gens pl = gensOf(PB, nPB, PG, nPG, b);
      if (!pl[G_INST].set) { if (b == b0) pGlobal = pl; continue; }
      const Gens pz = merge(pGlobal, pl);
      const size_t ii = static_cast<uint16_t>(pz[G_INST].amt);
      if (ii >= nI) continue;
      const size_t ib0 = u16(I, ii * 22 + 20), ib1 = (ii + 1 < nI) ? u16(I, (ii + 1) * 22 + 20) : ib0;
      Gens iGlobal{};
      for (size_t ib = ib0; ib < ib1 && ib < nIB; ++ib) {
        const Gens il = gensOf(IB, nIB, IG, nIG, ib);
        if (!il[G_SAMPLE].set) { if (ib == ib0) iGlobal = il; continue; }
        const Gens g = merge(iGlobal, il);
        const int si = static_cast<uint16_t>(g[G_SAMPLE].amt);
        if (si < 0 || static_cast<size_t>(si) >= nS) continue;
        const Shdr& s = sh[si];
        if (s.type & 0x8000) continue;                                         // ROM
        if ((s.type & 2) && s.link < nS && (sh[s.link].type & 4)) continue;    // derecho: va dentro del izquierdo
        // rangos: intersección preset ∩ instrumento
        int lo = g[G_KEY].set ? g[G_KEY].lo : 0, hi = g[G_KEY].set ? g[G_KEY].hi : 127;
        int vlo = g[G_VEL].set ? g[G_VEL].lo : 0, vhi = g[G_VEL].set ? g[G_VEL].hi : 127;
        if (pz[G_KEY].set) { lo = std::max<int>(lo, pz[G_KEY].lo); hi = std::min<int>(hi, pz[G_KEY].hi); }
        if (pz[G_VEL].set) { vlo = std::max<int>(vlo, pz[G_VEL].lo); vhi = std::min<int>(vhi, pz[G_VEL].hi); }
        if (lo > hi || vlo > vhi) continue;
        auto A = [&](int op) { return static_cast<int>(g[op].set ? g[op].amt : 0) + (pz[op].set ? pz[op].amt : 0); };  // aditivo
        const int startOff = (g[G_START].set ? g[G_START].amt : 0) + 32768 * (g[G_START_C].set ? g[G_START_C].amt : 0);
        const int endOff = (g[G_END].set ? g[G_END].amt : 0) + 32768 * (g[G_END_C].set ? g[G_END_C].amt : 0);
        const int ref = refFor(si, startOff, endOff);
        if (ref < 0) continue;
        Zone z;
        z.sample = ref;
        z.lo = lo; z.hi = hi; z.vlo = vlo; z.vhi = vhi;
        z.root = (g[G_ROOT].set && g[G_ROOT].amt >= 0 && g[G_ROOT].amt <= 127) ? g[G_ROOT].amt : (s.pitch <= 127 ? s.pitch : 60);
        z.tuneCents = static_cast<float>(A(G_COARSE) * 100 + A(G_FINE) + s.corr);
        z.gainDb = -static_cast<float>(A(G_ATTEN)) / 10.f;
        z.pan = std::max(-1.f, std::min(1.f, static_cast<float>(A(G_PAN)) / 500.f));
        const int modes = g[G_MODES].set ? g[G_MODES].amt & 3 : 0;
        const int64_t st = static_cast<int64_t>(s.start) + startOff;
        const int64_t ls = static_cast<int64_t>(s.ls) + (g[G_LS].set ? g[G_LS].amt : 0) + 32768LL * (g[G_LS_C].set ? g[G_LS_C].amt : 0);
        const int64_t le = static_cast<int64_t>(s.le) + (g[G_LE].set ? g[G_LE].amt : 0) + 32768LL * (g[G_LE_C].set ? g[G_LE_C].amt : 0);
        z.loop = (modes == 1 || modes == 3) && le > ls;
        z.ls = std::max<int64_t>(0, ls - st);
        z.le = std::max<int64_t>(0, le - st);
        // Envolvente de volumen (timecents; sustain en centibeles de atenuación)
        auto tc = [&](int op) { return (g[op].set ? g[op].amt : -12000) + (pz[op].set ? pz[op].amt : 0); };
        z.env.present = g[G_ATK].set || g[G_DEC].set || g[G_SUS].set || g[G_REL].set || pz[G_ATK].set || pz[G_REL].set;
        z.env.attackMs = std::max(1.f, tcToMs(tc(G_ATK)) + (g[G_DELAY].set ? tcToMs(tc(G_DELAY)) : 0.f));
        z.env.holdMs = tcToMs(tc(G_HOLD)) < 2.f ? 0.f : tcToMs(tc(G_HOLD));
        z.env.decayMs = tcToMs(tc(G_DEC));
        z.env.sustain = std::pow(10.f, -std::max(0, A(G_SUS)) / 200.f);
        z.env.releaseMs = std::max(5.f, tcToMs(tc(G_REL)));
        if (!g[G_DEC].set && !pz[G_DEC].set) { z.env.decayMs = 0; z.env.sustain = g[G_SUS].set || pz[G_SUS].set ? z.env.sustain : 1.f; }
        ins.zones.push_back(z);
      }
    }
    if (!ins.zones.empty()) rep.instruments.push_back(std::move(ins));
  }
  std::sort(rep.instruments.begin(), rep.instruments.end(),
            [](const Instrument& a, const Instrument& b) { return a.bank != b.bank ? a.bank < b.bank : a.program < b.program; });
  if (rep.instruments.empty()) { rep.status = Status::Error; rep.message = "El SF2 no tiene presets con audio"; return false; }
  rep.status = Status::Ok;
  rep.message = std::to_string(rep.instruments.size()) + " preset(s)";
  return true;
}

}  // namespace jl
