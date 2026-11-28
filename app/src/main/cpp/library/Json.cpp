// ================= Jessper · library/Json.cpp =================
#include <cmath>
#include <cstdio>
#include <string>

#include "Instrument.h"

namespace jl {
namespace {

void str(std::string& o, const std::string& s) {
  o += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += static_cast<char>(c);   // UTF-8 pasa tal cual
    }
  }
  o += '"';
}
void num(std::string& o, double v) {
  if (!std::isfinite(v) || v == 0) v = 0;   // también normaliza -0
  char b[32];
  if (v == std::floor(v) && std::fabs(v) < 9e15) std::snprintf(b, sizeof b, "%.0f", v);
  else std::snprintf(b, sizeof b, "%.4g", v);
  o += b;
}
void kv(std::string& o, const char* k) { o += '"'; o += k; o += "\":"; }

void env(std::string& o, const Envelope& e) {
  o += "{";
  kv(o, "a"); num(o, e.attackMs); o += ',';
  kv(o, "h"); num(o, e.holdMs); o += ',';
  kv(o, "d"); num(o, e.decayMs); o += ',';
  kv(o, "s"); num(o, e.sustain); o += ',';
  kv(o, "r"); num(o, e.releaseMs);
  o += "}";
}

}  // namespace

std::string toJson(const FileReport& r) {
  std::string o;
  o.reserve(256 + r.samples.size() * 96 + r.instruments.size() * 512);
  o += '{';
  kv(o, "format"); str(o, r.format); o += ',';
  kv(o, "version"); str(o, r.version); o += ',';
  kv(o, "status"); str(o, statusName(r.status)); o += ',';
  kv(o, "message"); str(o, r.message); o += ',';
  kv(o, "samples"); o += '[';
  for (size_t i = 0; i < r.samples.size(); ++i) {
    const auto& s = r.samples[i];
    if (i) o += ',';
    o += '{';
    kv(o, "codec"); num(o, static_cast<int>(s.codec)); o += ',';
    kv(o, "path"); str(o, s.path); o += ',';
    kv(o, "off"); num(o, static_cast<double>(s.offset)); o += ',';
    kv(o, "offR"); num(o, static_cast<double>(s.offsetR)); o += ',';
    kv(o, "off24"); num(o, static_cast<double>(s.offset24)); o += ',';
    kv(o, "frames"); num(o, static_cast<double>(s.frames)); o += ',';
    kv(o, "rate"); num(o, s.rate); o += ',';
    kv(o, "len"); num(o, static_cast<double>(s.embedLen));
    o += '}';
  }
  o += "],";
  kv(o, "instruments"); o += '[';
  for (size_t i = 0; i < r.instruments.size(); ++i) {
    const auto& in = r.instruments[i];
    if (i) o += ',';
    o += '{';
    kv(o, "name"); str(o, in.name); o += ',';
    kv(o, "bank"); num(o, in.bank); o += ',';
    kv(o, "program"); num(o, in.program); o += ',';
    kv(o, "approx"); o += in.approximate ? "true" : "false"; o += ',';
    if (in.env.present) { kv(o, "env"); env(o, in.env); o += ','; }
    kv(o, "loose"); o += '[';
    for (size_t k = 0; k < in.looseSamples.size(); ++k) { if (k) o += ','; num(o, in.looseSamples[k]); }
    o += "],";
    kv(o, "warnings"); o += '[';
    for (size_t k = 0; k < in.warnings.size(); ++k) { if (k) o += ','; str(o, in.warnings[k]); }
    o += "],";
    kv(o, "zones"); o += '[';
    for (size_t k = 0; k < in.zones.size(); ++k) {
      const auto& z = in.zones[k];
      if (k) o += ',';
      o += '{';
      kv(o, "s"); num(o, z.sample); o += ',';
      kv(o, "root"); num(o, z.root); o += ',';
      kv(o, "lo"); num(o, z.lo); o += ',';
      kv(o, "hi"); num(o, z.hi); o += ',';
      kv(o, "vlo"); num(o, z.vlo); o += ',';
      kv(o, "vhi"); num(o, z.vhi); o += ',';
      kv(o, "loop"); o += z.loop ? "true" : "false"; o += ',';
      kv(o, "ls"); num(o, static_cast<double>(z.ls)); o += ',';
      kv(o, "le"); num(o, static_cast<double>(z.le)); o += ',';
      kv(o, "tune"); num(o, z.tuneCents); o += ',';
      kv(o, "gain"); num(o, z.gainDb); o += ',';
      kv(o, "pan"); num(o, z.pan);
      if (z.env.present) { o += ','; kv(o, "env"); env(o, z.env); }
      o += '}';
    }
    o += "]}";
  }
  o += "]}";
  return o;
}

}  // namespace jl
