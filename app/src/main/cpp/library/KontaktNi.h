// ================= Jessper · library/KontaktNi.h =================
// Lector EXACTO de Kontakt 4.2 – 8 (formato binario), portado a C++ desde ConvertWithMoss
// (c) Jürgen Moßgraber – https://github.com/git-moss/ConvertWithMoss – LGPL-3.0.
// Este archivo y KontaktNi.cpp son obra derivada y se distribuyen bajo la LGPL-3.0
// (ver app/src/main/cpp/library/LICENSE-LGPL-3.0.txt). El resto de Jessper no queda afectado:
// el módulo se compila como biblioteca compartida aparte (libjessper_kontakt.so).
//
//   Kontakt 4.2.x      cabecera K2 (versión 0x110) + preset comprimido FastLZ
//   Kontakt 5 – 8      contenedor NI ("hsin") → [sub-árbol FastLZ] → Preset Chunk → Program/Group/Zone
//   Monolito 5 – 8     "/\ NI FC MTD /\" + tabla de contenidos + archivos (.nki + .wav/.ncw)
#pragma once
#include <string>

#include "ByteSource.h"
#include "Instrument.h"

namespace jl {

enum class NiResult { Ok, NotKontakt, Encrypted, Failed };

// Contenedor NI (Kontakt 5–8, también .nkm): rellena rep con zonas exactas.
NiResult readNiContainerFile(const ByteSource& src, const std::string& fileName, FileReport& rep, std::string& err);
// Monolito de Kontakt 5–8: el audio queda referenciado dentro del mismo archivo (offset + tamaño).
NiResult readNiMonolith(const ByteSource& src, const std::string& fileName, FileReport& rep, std::string& err);
// Kontakt 4.2.x (cabecera 0x110 con preset FastLZ).
NiResult readKontakt42(const ByteSource& src, bool bigEndian, const std::string& fileName, FileReport& rep, std::string& err);
// "@b d007Samples F00000000000Piano C3.wav" → "../Samples/Piano C3.wav" (rutas de Kontakt 1–4)
std::string decodeKontaktPath(const std::string& encoded);

}  // namespace jl
