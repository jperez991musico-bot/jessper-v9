// ================= Jessper · library/KontaktReader.h =================
// Lector de instrumentos Kontakt (.nki) y multis (.nkm), versiones 1 a 8, SIN encriptar.
//
//   Versión               Formato interno                         Qué se extrae
//   ───────────────────── ─────────────────────────────────────── ─────────────────────────────────────
//   Kontakt 1 / 1.5       cabecera + XML comprimido con zlib      zonas, grupos, raíz, rangos, loops, rutas
//   Kontakt 2 – 4.2.1     cabecera + XML comprimido con zlib      ídem (NKM: un instrumento por programa)
//   Kontakt 4.2.2 – 8     contenedor binario NI (hsin/DSIN/4KIN)  nombres de muestras → mapeo APROXIMADO
//   Monolito 5 – 8        "NI FC" + archivos incrustados          muestras incrustadas reales + mapeo APROXIMADO
//   Native Access         encriptado                              se detecta y se informa; no se abre
#pragma once
#include <string>
#include <vector>

#include "ByteSource.h"
#include "Instrument.h"

namespace jl {

struct KontaktHints {
  bool libraryProtected = false;            // la carpeta tiene .nicnt/.nkx/.nkc/.nkr (librería de Native Access)
  int instrumentsInFolder = 1;              // cuántos .nki/.nkm comparten la carpeta
  std::vector<std::string> siblingSamples;  // audio de la carpeta del NKI y su subcarpeta Samples/ (rutas relativas)
  int octaveOffset = 1;                     // misma convención que ajustes.oct de app.js para "C3" en nombres
};

enum class KontaktKind { Kontakt1, Kontakt15, Kontakt2to421, NiContainer, Monolith, Unknown };

struct KontaktHeader {
  KontaktKind kind = KontaktKind::Unknown;
  bool bigEndian = false;
  std::string label;
};

KontaktHeader detectKontakt(const ByteSource& src);
bool indexKontakt(const ByteSource& src, const std::string& ext, const std::string& fileName,
                  const KontaktHints& hints, FileReport& rep);
// Para depurar: devuelve el XML interno de un NKI/NKM de Kontakt 1–4.2.1.
bool extractKontaktXml(const ByteSource& src, std::string& xml, std::string& err);
// Nota MIDI a partir del nombre ("Piano_C#3.wav", "Bass_060.wav"); -1 si no hay.
int noteFromName(const std::string& name, int octaveOffset);

}  // namespace jl
