// ================= Jessper · library/Sf2Index.h =================
#pragma once
#include "ByteSource.h"
#include "Instrument.h"

namespace jl {
// Indexa presets/zonas sin leer el audio. Devuelve false (y rep.status/message) si falla.
bool indexSf2(const ByteSource& src, FileReport& rep);
}  // namespace jl
