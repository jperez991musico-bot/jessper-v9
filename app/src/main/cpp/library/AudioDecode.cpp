// ================= Jessper · library/AudioDecode.cpp =================
// WAV (PCM 8/16/24/32 + float32, WAVE_FORMAT_EXTENSIBLE, chunk smpl), NCW y PCM de SF2.
//
// NCW (Native Instruments Compressed Wave) — formato documentado por ingeniería inversa
// (monomadic/ncw FORMAT.md, ConvertWithMoss NcwFile). Resumen:
//   cabecera 120 bytes LE: firma(8) canales(2) bits(2) rate(4) frames(4) blocksOff(4) dataOff(4) dataSize(4) …
//   tabla de offsets de bloque (u32) desde blocksOff; bloques de 512 frames; por bloque, un
//   sub-bloque por canal con cabecera de 16 bytes: firma 16 0C 9A 3E · base(i32) · bits(i16) · flags(u16) · ?(u32)
//     bits > 0  → DPCM: out[0]=base, out[i]=out[i-1]+delta (delta con signo, `bits` de ancho, LSB primero)
//     bits < 0  → PCM truncado a |bits| con signo
//     bits == 0 → PCM a la profundidad del archivo (no validado públicamente)
//   flags bit0 = mid/side (L = M + S, R = M − S) · bit1 = muestras float32 (patrón de bits)
#include "AudioDecode.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace jl {
namespace {

inline int16_t clip16(int32_t v) { return static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
inline int16_t f2i16(float f) {
  if (!(f == f)) return 0;
  f = f < -1.f ? -1.f : f > 1.f ? 1.f : f;
  return static_cast<int16_t>(std::lrintf(f * 32767.f));
}
inline int32_t sext(uint32_t v, int bits) {
  if (bits >= 32) return static_cast<int32_t>(v);
  const uint32_t m = 1u << (bits - 1);
  v &= (bits == 32 ? 0xFFFFFFFFu : ((1u << bits) - 1));
  return static_cast<int32_t>((v ^ m) - m);
}

// Lector de bits LSB-primero (el primer valor ocupa los bits bajos del primer byte)
struct BitReader {
  const uint8_t* p; size_t n; size_t bit = 0;
  uint32_t get(int w) {
    uint64_t v = 0;
    for (int k = 0; k < w; ++k, ++bit) {
      const size_t byte = bit >> 3;
      if (byte >= n) break;
      v |= static_cast<uint64_t>((p[byte] >> (bit & 7)) & 1u) << k;
    }
    return static_cast<uint32_t>(v);
  }
};

}  // namespace

// ------------------------------------------------------------------------------------------------
// WAV
// ------------------------------------------------------------------------------------------------
bool wavProbe(const ByteSource& src, WavInfo& w, std::string& err) {
  if (src.size() < 12 || src.fourcc(0) != "RIFF" || src.fourcc(8) != "WAVE") {
    err = (src.fourcc(0) == "RF64") ? "WAV RF64 (>4 GB) no soportado" : "no es un WAV RIFF";
    return false;
  }
  bool haveFmt = false, haveData = false;
  for (int64_t o = 12; o + 8 <= src.size();) {
    const std::string id = src.fourcc(o);
    const int64_t sz = src.u32le(o + 4);
    const int64_t body = o + 8;
    if (id == "fmt ") {
      w.format = src.u16le(body);
      w.channels = src.u16le(body + 2);
      w.rate = static_cast<int>(src.u32le(body + 4));
      w.blockAlign = src.u16le(body + 12);
      w.bits = src.u16le(body + 14);
      if (w.format == 0xFFFE && sz >= 26) w.format = src.u16le(body + 24);   // SubFormat GUID (2 primeros bytes)
      haveFmt = true;
    } else if (id == "data") {
      w.dataOffset = body;
      w.dataBytes = std::min<int64_t>(sz, src.size() - body);      // archivos truncados: lo que haya
      haveData = true;
    } else if (id == "smpl" && sz >= 36) {
      const int unity = static_cast<int>(src.u32le(body + 12));
      if (unity >= 0 && unity <= 127) w.smplRoot = unity;
      const uint32_t nLoops = src.u32le(body + 28);
      if (nLoops > 0 && sz >= 36 + 24) {
        const int64_t a = src.u32le(body + 36 + 8), b = src.u32le(body + 36 + 12);
        if (b > a) { w.loopStart = a; w.loopEnd = b + 1; }                    // 'end' del smpl es inclusivo
      }
    }
    o = body + sz + (sz & 1);
    if (sz < 0) break;
  }
  if (!haveFmt || !haveData) { err = "WAV sin chunk fmt/data"; return false; }
  if (w.format != 1 && w.format != 3) { err = "WAV comprimido (formato " + std::to_string(w.format) + ") no soportado"; return false; }
  if (w.channels < 1 || w.rate <= 0 || (w.bits != 8 && w.bits != 16 && w.bits != 24 && w.bits != 32)) {
    err = "WAV con parámetros no soportados"; return false;
  }
  if (w.blockAlign <= 0) w.blockAlign = w.channels * w.bits / 8;
  return true;
}

static bool decodeWav(const ByteSource& src, DecodedAudio& out, std::string& err, int64_t maxFrames) {
  WavInfo w;
  if (!wavProbe(src, w, err)) return false;
  int64_t frames = w.dataBytes / w.blockAlign;
  if (maxFrames > 0) frames = std::min(frames, maxFrames);
  const int outCh = std::min(w.channels, 2);          // >2 canales: se usan los dos primeros
  out.channels = outCh;
  out.rate = w.rate;
  out.frames = frames;
  out.smplRoot = w.smplRoot;
  out.smplLoopStart = w.loopStart;
  out.smplLoopEnd = w.loopEnd;
  out.pcm.resize(static_cast<size_t>(frames) * outCh);

  const int bps = w.bits / 8;
  const int64_t chunkFrames = 16384;                  // lee en trozos: no duplica el archivo en RAM
  std::vector<uint8_t> buf(static_cast<size_t>(chunkFrames * w.blockAlign));
  for (int64_t f0 = 0; f0 < frames; f0 += chunkFrames) {
    const int64_t nf = std::min(chunkFrames, frames - f0);
    const size_t got = src.read(w.dataOffset + f0 * w.blockAlign, buf.data(), static_cast<size_t>(nf * w.blockAlign));
    const int64_t okf = static_cast<int64_t>(got) / w.blockAlign;
    for (int64_t i = 0; i < nf; ++i)
      for (int c = 0; c < outCh; ++c) {
        int16_t s = 0;
        if (i < okf) {
          const uint8_t* p = buf.data() + i * w.blockAlign + c * bps;
          if (w.format == 3 && w.bits == 32) { float f; std::memcpy(&f, p, 4); s = f2i16(f); }
          else if (w.bits == 8) s = static_cast<int16_t>((static_cast<int>(p[0]) - 128) << 8);
          else if (w.bits == 16) s = static_cast<int16_t>(p[0] | (p[1] << 8));
          else if (w.bits == 24) s = static_cast<int16_t>(p[1] | (p[2] << 8));          // toma los 16 bits altos
          else s = static_cast<int16_t>(p[2] | (p[3] << 8));
        }
        out.pcm[static_cast<size_t>((f0 + i) * outCh + c)] = s;
      }
  }
  return true;
}

// ------------------------------------------------------------------------------------------------
// NCW
// ------------------------------------------------------------------------------------------------
static const uint8_t kNcwSig[4] = {0x01, 0xA8, 0x9E, 0xD6};
static const uint8_t kNcwBlockSig[4] = {0x16, 0x0C, 0x9A, 0x3E};

bool ncwProbe(const ByteSource& src, int& ch, int& bits, int& rate, int64_t& frames, std::string& err) {
  uint8_t h[24];
  if (!src.readExact(0, h, sizeof h) || std::memcmp(h, kNcwSig, 4) != 0) { err = "no es un NCW"; return false; }
  ch = h[8] | (h[9] << 8);
  bits = h[10] | (h[11] << 8);
  rate = static_cast<int>(src.u32le(12));
  frames = src.u32le(16);
  if (ch < 1 || ch > 2 || rate <= 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
    err = "NCW con parámetros no soportados"; return false;
  }
  return true;
}

static bool decodeNcw(const ByteSource& src, DecodedAudio& out, std::string& err, int64_t maxFrames) {
  int ch, bits, rate; int64_t frames;
  if (!ncwProbe(src, ch, bits, rate, frames, err)) return false;
  const int64_t blocksOff = src.u32le(20), dataOff = src.u32le(24);
  const int64_t nBlocks = (frames + 511) / 512;
  if (blocksOff < 120 || dataOff > src.size() || blocksOff + 4 * nBlocks > src.size()) { err = "NCW: cabecera inconsistente"; return false; }
  if (maxFrames > 0) frames = std::min(frames, maxFrames);
  const int64_t needBlocks = (frames + 511) / 512;

  out.channels = ch; out.rate = rate; out.frames = frames;
  out.pcm.assign(static_cast<size_t>(frames) * ch, 0);

  // Escala a int16 según la profundidad del archivo
  const int shift = bits > 16 ? bits - 16 : 0;
  const int up = bits < 16 ? 16 - bits : 0;
  std::vector<int32_t> blk[2] = {std::vector<int32_t>(512), std::vector<int32_t>(512)};
  bool isFloat[2] = {false, false};
  std::vector<uint8_t> body;

  for (int64_t b = 0; b < needBlocks && b < nBlocks; ++b) {
    int64_t pos = dataOff + src.u32le(blocksOff + 4 * b);
    bool midSide = false;
    for (int c = 0; c < ch; ++c) {
      uint8_t hd[16];
      if (!src.readExact(pos, hd, 16) || std::memcmp(hd, kNcwBlockSig, 4) != 0) {
        err = "NCW: bloque " + std::to_string(b) + " dañado"; return false;
      }
      const int32_t base = static_cast<int32_t>(hd[4] | (hd[5] << 8) | (hd[6] << 16) | (uint32_t(hd[7]) << 24));
      const int16_t bw = static_cast<int16_t>(hd[8] | (hd[9] << 8));
      const uint16_t flags = static_cast<uint16_t>(hd[10] | (hd[11] << 8));
      if (c == 0) midSide = (flags & 1) != 0;
      isFloat[c] = (flags & 2) != 0;
      pos += 16;
      const int w = bw > 0 ? bw : bw < 0 ? -bw : bits;
      if (w < 1 || w > 32) { err = "NCW: ancho de bits inválido"; return false; }
      const size_t bytes = static_cast<size_t>(64) * w;         // 512 valores × w bits / 8
      body.resize(bytes);
      if (!src.readExact(pos, body.data(), bytes)) { err = "NCW truncado"; return false; }
      pos += static_cast<int64_t>(bytes);
      BitReader br{body.data(), bytes};
      auto& o = blk[c];
      if (bw > 0) {                                             // DPCM
        int32_t prev = base;
        o[0] = base;
        for (int i = 1; i < 512; ++i) { prev = static_cast<int32_t>(static_cast<uint32_t>(prev) + static_cast<uint32_t>(sext(br.get(w), w))); o[i] = prev; }
      } else {                                                  // truncado / crudo
        for (int i = 0; i < 512; ++i) o[i] = sext(br.get(w), w);
      }
    }
    if (midSide && ch == 2)
      for (int i = 0; i < 512; ++i) {
        const int32_t m = blk[0][i], s = blk[1][i];
        blk[0][i] = static_cast<int32_t>(static_cast<uint32_t>(m) + static_cast<uint32_t>(s));
        blk[1][i] = static_cast<int32_t>(static_cast<uint32_t>(m) - static_cast<uint32_t>(s));
      }
    const int64_t f0 = b * 512, n = std::min<int64_t>(512, frames - f0);
    for (int64_t i = 0; i < n; ++i)
      for (int c = 0; c < ch; ++c) {
        int32_t v = blk[c][i];
        int16_t s;
        if (isFloat[c]) { float f; std::memcpy(&f, &v, 4); s = f2i16(f); }
        else s = clip16(shift ? (v >> shift) : v * (1 << up));
        out.pcm[static_cast<size_t>((f0 + i) * ch + c)] = s;
      }
  }
  return true;
}

// ------------------------------------------------------------------------------------------------
// PCM dentro de un SF2 (chunk smpl, int16 LE; estéreo = dos samples enlazados)
// ------------------------------------------------------------------------------------------------
static bool decodeSf2(const ByteSource& src, const SampleRef& r, DecodedAudio& out, std::string& err, int64_t maxFrames) {
  int64_t frames = r.frames;
  if (frames <= 0 || r.offset < 0) { err = "SF2: sample vacío"; return false; }
  if (maxFrames > 0) frames = std::min(frames, maxFrames);
  const int ch = r.offsetR >= 0 ? 2 : 1;
  out.channels = ch; out.rate = r.rate > 0 ? r.rate : 44100; out.frames = frames;
  out.pcm.assign(static_cast<size_t>(frames) * ch, 0);
  std::vector<uint8_t> raw(static_cast<size_t>(frames) * 2);
  for (int c = 0; c < ch; ++c) {
    const int64_t off = c == 0 ? r.offset : r.offsetR;
    const size_t got = src.read(off, raw.data(), raw.size());
    if (got < raw.size()) std::memset(raw.data() + got, 0, raw.size() - got);
    for (int64_t i = 0; i < frames; ++i)
      out.pcm[static_cast<size_t>(i * ch + c)] = static_cast<int16_t>(raw[2 * i] | (raw[2 * i + 1] << 8));
  }
  return true;
}


// ------------------------------------------------------------------------------------------------
// AIFF / AIFF-C (PCM big-endian 8/16/24/32, 'sowt' little-endian, 'fl32' float). INST+MARK → loop/raíz.
// ------------------------------------------------------------------------------------------------
static double readExtended(const uint8_t* p) {         // IEEE 754 80 bits (frecuencia de muestreo)
  const int exp = ((p[0] & 0x7F) << 8) | p[1];
  uint64_t mant = 0;
  for (int i = 0; i < 8; ++i) mant = (mant << 8) | p[2 + i];
  if (exp == 0 && mant == 0) return 0;
  const double v = std::ldexp(static_cast<double>(mant), exp - 16383 - 63);
  return (p[0] & 0x80) ? -v : v;
}

static bool decodeAiff(const ByteSource& src, DecodedAudio& out, std::string& err, int64_t maxFrames) {
  const std::string kind = src.fourcc(8);
  if (src.fourcc(0) != "FORM" || (kind != "AIFF" && kind != "AIFC")) { err = "no es un AIFF"; return false; }
  int ch = 0, bits = 0, rate = 0; int64_t frames = 0, ssnd = -1;
  std::string comp = "NONE";
  int baseNote = -1, loopBeginId = -1, loopEndId = -1, loopMode = 0;
  std::vector<std::pair<int, int64_t>> markers;
  for (int64_t o = 12; o + 8 <= src.size();) {
    const std::string id = src.fourcc(o);
    const int64_t sz = src.u32be(o + 4), body = o + 8;
    if (id == "COMM") {
      uint8_t c[26] = {0};
      src.readExact(body, c, std::min<int64_t>(sz, 26));
      ch = (c[0] << 8) | c[1];
      frames = (static_cast<uint32_t>(c[2]) << 24) | (c[3] << 16) | (c[4] << 8) | c[5];
      bits = (c[6] << 8) | c[7];
      rate = static_cast<int>(std::lround(readExtended(c + 8)));
      if (kind == "AIFC" && sz >= 22) comp = std::string(reinterpret_cast<char*>(c + 18), 4);
    } else if (id == "SSND") {
      ssnd = body + 8 + src.u32be(body);
    } else if (id == "MARK" && sz >= 2) {
      const auto m = src.readVec(body, static_cast<size_t>(sz));
      const int count = (m[0] << 8) | m[1];
      size_t q = 2;
      for (int k = 0; k < count && q + 7 <= m.size(); ++k) {
        const int mid = (m[q] << 8) | m[q + 1];
        const int64_t pos = (static_cast<uint32_t>(m[q + 2]) << 24) | (m[q + 3] << 16) | (m[q + 4] << 8) | m[q + 5];
        const size_t len = m[q + 6];
        markers.emplace_back(mid, pos);
        q += 7 + len;
        if (((1 + len) & 1) != 0) ++q;                    // pstring (1 + len) rellenado a longitud par
      }
    } else if (id == "INST" && sz >= 20) {
      uint8_t in[20];
      src.readExact(body, in, 20);
      baseNote = in[0];
      loopMode = (in[8] << 8) | in[9];
      loopBeginId = (in[10] << 8) | in[11];
      loopEndId = (in[12] << 8) | in[13];
    }
    o = body + sz + (sz & 1);
  }
  const bool le = comp == "sowt", fl = comp == "fl32" || comp == "FL32";
  if (ch < 1 || rate <= 0 || ssnd < 0 || (comp != "NONE" && comp != "twos" && !le && !fl)) {
    err = "AIFF con compresión o parámetros no soportados (" + comp + ")"; return false;
  }
  if (bits != 8 && bits != 16 && bits != 24 && bits != 32) { err = "AIFF de " + std::to_string(bits) + " bits no soportado"; return false; }
  if (maxFrames > 0) frames = std::min(frames, maxFrames);
  const int bps = (bits + 7) / 8, outCh = std::min(ch, 2);
  const int64_t frameBytes = static_cast<int64_t>(bps) * ch;
  frames = std::min<int64_t>(frames, (src.size() - ssnd) / frameBytes);
  out.channels = outCh; out.rate = rate; out.frames = frames;
  out.pcm.resize(static_cast<size_t>(frames) * outCh);
  std::vector<uint8_t> buf(static_cast<size_t>(16384 * frameBytes));
  for (int64_t f0 = 0; f0 < frames; f0 += 16384) {
    const int64_t nf = std::min<int64_t>(16384, frames - f0);
    src.read(ssnd + f0 * frameBytes, buf.data(), static_cast<size_t>(nf * frameBytes));
    for (int64_t i = 0; i < nf; ++i)
      for (int c = 0; c < outCh; ++c) {
        const uint8_t* p = buf.data() + i * frameBytes + c * bps;
        int16_t s;
        if (fl) { uint32_t u = (static_cast<uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; float f; std::memcpy(&f, &u, 4); s = f2i16(f); }
        else if (bits == 8) s = static_cast<int16_t>(static_cast<int8_t>(p[0]) * 256);
        else if (le) s = static_cast<int16_t>(p[bps - 2] | (p[bps - 1] << 8));
        else s = static_cast<int16_t>((p[0] << 8) | p[1]);
        out.pcm[static_cast<size_t>((f0 + i) * outCh + c)] = s;
      }
  }
  if (baseNote >= 0 && baseNote <= 127) out.smplRoot = baseNote;
  if (loopMode != 0) {
    int64_t a = -1, b = -1;
    for (auto& m : markers) { if (m.first == loopBeginId) a = m.second; if (m.first == loopEndId) b = m.second; }
    if (a >= 0 && b > a) { out.smplLoopStart = a; out.smplLoopEnd = b; }
  }
  return true;
}

bool decodeSample(const ByteSource& src, const SampleRef& ref, DecodedAudio& out, std::string& err, int64_t maxFrames) {
  constexpr int64_t kTope = 30000000;                    // ~11 min a 44.1 kHz: protege de cabeceras corruptas
  if (maxFrames <= 0 || maxFrames > kTope) maxFrames = kTope;
  if (ref.embedLen > 0 && ref.codec != Codec::Sf2) {          // monolito: el archivo de audio vive dentro del NKI
    SubSource sub(src, ref.offset, ref.embedLen);
    SampleRef plain = ref;
    plain.embedLen = 0;
    return decodeSample(sub, plain, out, err, maxFrames);
  }
  switch (ref.codec) {
    case Codec::Wav:
    case Codec::Ncw:
    case Codec::Aiff: {
      // Se decide por el CONTENIDO, no por la extensión: Kontakt referencia "x.wav" y la
      // librería puede traer "x.ncw" (o al revés).
      uint8_t sig[4] = {0};
      src.readExact(0, sig, 4);
      if (std::memcmp(sig, kNcwSig, 4) == 0) return decodeNcw(src, out, err, maxFrames);
      if (std::memcmp(sig, "FORM", 4) == 0) return decodeAiff(src, out, err, maxFrames);
      return decodeWav(src, out, err, maxFrames);
    }
    case Codec::Sf2: return decodeSf2(src, ref, out, err, maxFrames);
    default: err = "códec de audio desconocido"; return false;
  }
}

}  // namespace jl
