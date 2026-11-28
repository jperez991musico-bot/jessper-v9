// ================= Jessper · library/Instrument.h =================
// MODELO UNIFICADO: lo que sale de cualquier parser (SF2, NKI, NKM, WAV) tiene esta forma.
// Es exactamente lo que ya usa app.js en patches[].zonas (root, lo, hi, vlo, vhi, loop, ls, le),
// más una referencia perezosa al audio (SampleRef) y una envolvente ADSR opcional.
//
//   Instrumento ──< Zona >── SampleRef  (el PCM NO está aquí: se decodifica al activar el patch)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace jl {

// Cómo decodificar el audio de un SampleRef cuando el usuario active el instrumento.
enum class Codec : int {
  Wav = 1,        // archivo .wav externo (PCM 8/16/24/32, float32) — path → URI que resuelve el host
  Ncw = 2,        // archivo .ncw externo (Native Instruments Compressed Wave, sin pérdida)
  Sf2 = 3,        // PCM16 dentro del chunk smpl de un .sf2 (offset absoluto en bytes)
  Aiff = 4,       // reservado (se informa como no soportado)
};

struct SampleRef {
  Codec codec = Codec::Wav;
  std::string path;        // ruta tal como la guarda el instrumento (NKI) — el host la resuelve
  int64_t offset = 0;      // SF2: byte del primer frame (canal izquierdo/mono)
  int64_t offsetR = -1;    // SF2 estéreo enlazado: byte del canal derecho (-1 = mono)
  int64_t offset24 = -1;   // SF2 con sm24: byte del primer frame en sm24 (-1 = sin 24 bits)
  int64_t frames = 0;      // SF2: frames; externos: 0 = desconocido hasta cargar
  int rate = 0;            // SF2: frecuencia; externos: 0 = la del archivo
  int64_t embedLen = 0;    // >0: WAV/NCW/AIFF incrustado (monolito) en [offset, offset+embedLen) del mismo archivo
};

struct Envelope {
  bool present = false;
  float attackMs = 2, holdMs = 0, decayMs = 0, sustain = 1, releaseMs = 250;   // sustain 0..1 (lineal)
};

struct Zone {
  int sample = -1;              // índice en FileReport::samples
  int root = 60;
  int lo = 0, hi = 127, vlo = 0, vhi = 127;
  bool loop = false;
  int64_t ls = 0, le = 0;       // frames relativos al inicio del sample
  float tuneCents = 0;          // afinación extra de la zona
  float gainDb = 0;
  float pan = 0;                // -1..1 (informativo: el motor panea por canal)
  Envelope env;                 // si !present se usa la del instrumento
};

struct Instrument {
  std::string name;
  int bank = -1, program = -1;
  std::vector<Zone> zones;
  Envelope env;
  bool approximate = false;     // true = mapeo deducido (nombres de archivo), no leído del preset
  std::vector<int> looseSamples;// mapeo aproximado: samples sin zona (el host reparte el teclado)
  std::vector<std::string> warnings;
};

enum class Status { Ok, Partial, Approximate, Unsupported, Encrypted, Monolith, Error };

inline const char* statusName(Status s) {
  switch (s) {
    case Status::Ok: return "ok";
    case Status::Partial: return "parcial";
    case Status::Approximate: return "aproximado";
    case Status::Unsupported: return "no_soportado";
    case Status::Encrypted: return "encriptado";
    case Status::Monolith: return "monolito";
    default: return "error";
  }
}

struct FileReport {
  std::string format;           // "sf2" | "nki" | "nkm" | "wav"
  std::string version;          // p.ej. "Kontakt 2–4.1 (XML)"
  Status status = Status::Error;
  std::string message;          // texto amigable para la UI (español)
  std::vector<SampleRef> samples;
  std::vector<Instrument> instruments;
};

// Serializa el reporte a JSON compacto (lo consume Kotlin y luego JS).
std::string toJson(const FileReport& r);

}  // namespace jl
