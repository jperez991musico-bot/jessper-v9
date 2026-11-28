// ================= Jessper · library/Library.cpp =================
#include "Library.h"

#include "Sf2Index.h"

namespace jl {

FileReport indexFile(const ByteSource& src, const std::string& ext, const std::string& fileName, const KontaktHints& hints) {
  FileReport rep;
  if (src.size() <= 0) { rep.format = ext; rep.status = Status::Error; rep.message = "Archivo vacío o sin permiso de lectura"; return rep; }
  if (ext == "sf2") indexSf2(src, rep);
  else if (ext == "nki" || ext == "nkm") indexKontakt(src, ext, fileName, hints, rep);
  else { rep.format = ext; rep.status = Status::Unsupported; rep.message = "Extensión no soportada: ." + ext; }
  return rep;
}

}  // namespace jl
