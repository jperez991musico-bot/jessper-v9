// ================= Jessper · library/Library.h =================
// Punto de entrada único del módulo: elige el parser por extensión y devuelve el modelo unificado.
#pragma once
#include <string>

#include "AudioDecode.h"
#include "ByteSource.h"
#include "Instrument.h"
#include "KontaktReader.h"

namespace jl {

// ext: "sf2" | "nki" | "nkm" (sin punto, minúsculas). Nunca lanza: los fallos van en rep.status/message.
FileReport indexFile(const ByteSource& src, const std::string& ext, const std::string& fileName, const KontaktHints& hints);

}  // namespace jl
