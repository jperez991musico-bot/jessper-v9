// ================= Jessper · tools/jlprobe.cpp =================
// Herramienta de PC para probar el parser con TUS archivos antes de compilar el APK.
//   g++ -std=c++17 -O2 -I app/src/main/cpp/library tools/jlprobe.cpp app/src/main/cpp/library/*.cpp -lz -o jlprobe
//   ./jlprobe index  Piano.nki  [carpeta_de_samples]   → JSON del instrumento (lo mismo que recibe la app)
//   ./jlprobe xml    Piano.nki                          → XML interno (Kontakt 1–4.2.1)
//   ./jlprobe decode Piano.nki <n> salida.wav [carpeta] → decodifica la muestra n a WAV 16 bits
//   ./jlprobe ncw    muestra.ncw salida.wav             → convierte un NCW suelto
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

#include "Library.h"

using namespace jl;

static std::string extOf(const std::string& p) {
  const size_t d = p.find_last_of('.');
  std::string e = d == std::string::npos ? "" : p.substr(d + 1);
  for (auto& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return e;
}
static std::string baseOf(const std::string& p) { const size_t k = p.find_last_of("/\\:"); return k == std::string::npos ? p : p.substr(k + 1); }
static std::string lowerOf(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

static void listAudio(const std::string& dir, const std::string& rel, std::vector<std::string>& out) {
  DIR* d = opendir(dir.c_str());
  if (!d) return;
  while (dirent* e = readdir(d)) {
    const std::string n = e->d_name;
    if (n == "." || n == "..") continue;
    const std::string full = dir + "/" + n, r = rel.empty() ? n : rel + "/" + n;
    if (e->d_type == DT_DIR) listAudio(full, r, out);
    else { const std::string x = extOf(n); if (x == "wav" || x == "ncw" || x == "aif" || x == "aiff") out.push_back(r); }
  }
  closedir(d);
}

static bool writeWav(const std::string& path, const DecodedAudio& a) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const uint32_t data = static_cast<uint32_t>(a.pcm.size() * 2), rate = static_cast<uint32_t>(a.rate);
  const uint16_t ch = static_cast<uint16_t>(a.channels), bits = 16, align = static_cast<uint16_t>(ch * 2), fmt = 1;
  const uint32_t riff = 36 + data, fmtSize = 16, byteRate = rate * align;
  std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
  std::fwrite(&fmtSize, 4, 1, f); std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f);
  std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f);
  std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f); std::fwrite(a.pcm.data(), 2, a.pcm.size(), f);
  std::fclose(f);
  return true;
}

// Igual que el resolvedor de Kotlin: por nombre de archivo, con .wav ⇄ .ncw intercambiables.
static std::string resolve(const std::string& ref, const std::string& dir, const std::vector<std::string>& pool) {
  const std::string b = lowerOf(baseOf(ref));
  const std::string stem = b.substr(0, b.find_last_of('.'));
  for (const auto& p : pool) if (lowerOf(baseOf(p)) == b) return dir + "/" + p;
  for (const auto& p : pool) { const std::string pb = lowerOf(baseOf(p)); if (pb.substr(0, pb.find_last_of('.')) == stem) return dir + "/" + p; }
  return std::string();
}

int main(int argc, char** argv) {
  if (argc < 3) { std::fprintf(stderr, "uso: jlprobe index|xml|decode|ncw archivo …\n"); return 2; }
  const std::string cmd = argv[1], file = argv[2];
  FileSource src(file);
  if (!src.ok()) { std::fprintf(stderr, "no se pudo abrir %s\n", file.c_str()); return 1; }

  if (cmd == "xml") {
    std::string xml, err;
    if (!extractKontaktXml(src, xml, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::fwrite(xml.data(), 1, xml.size(), stdout);
    return 0;
  }
  if (cmd == "ncw") {
    if (argc < 4) return 2;
    SampleRef r; r.codec = Codec::Ncw;
    DecodedAudio a; std::string err;
    if (!decodeSample(src, r, a, err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::printf("%d canales, %d Hz, %lld frames\n", a.channels, a.rate, static_cast<long long>(a.frames));
    return writeWav(argv[3], a) ? 0 : 1;
  }

  const std::string dirArg = cmd == "decode" ? (argc > 5 ? argv[5] : "") : (argc > 3 ? argv[3] : "");
  const std::string dir = dirArg.empty() ? (file.find_last_of('/') == std::string::npos ? "." : file.substr(0, file.find_last_of('/'))) : dirArg;
  KontaktHints hints;
  listAudio(dir, "", hints.siblingSamples);
  if (DIR* d = opendir(dir.c_str())) {                    // librería de Native Access en la carpeta
    while (dirent* e = readdir(d)) { const std::string x = extOf(e->d_name); if (x == "nicnt" || x == "nkx" || x == "nkc" || x == "nkr") hints.libraryProtected = true; }
    closedir(d);
  }
  FileReport rep = indexFile(src, extOf(file), baseOf(file), hints);

  if (cmd == "index") { std::printf("%s\n", toJson(rep).c_str()); return rep.status == Status::Error ? 1 : 0; }
  if (cmd == "decode" && argc >= 5) {
    const int n = std::atoi(argv[3]);
    if (n < 0 || n >= static_cast<int>(rep.samples.size())) { std::fprintf(stderr, "muestra %d fuera de rango (%zu)\n", n, rep.samples.size()); return 1; }
    const SampleRef& r = rep.samples[n];
    DecodedAudio a; std::string err;
    bool ok;
    if (r.codec == Codec::Sf2 || r.embedLen > 0) ok = decodeSample(src, r, a, err);
    else {
      const std::string path = resolve(r.path, dir, hints.siblingSamples);
      if (path.empty()) { std::fprintf(stderr, "no encuentro %s en %s\n", r.path.c_str(), dir.c_str()); return 1; }
      FileSource s2(path);
      ok = decodeSample(s2, r, a, err);
    }
    if (!ok) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    std::printf("%s: %d canales, %d Hz, %lld frames\n", r.path.c_str(), a.channels, a.rate, static_cast<long long>(a.frames));
    return writeWav(argv[4], a) ? 0 : 1;
  }
  std::fprintf(stderr, "comando desconocido\n");
  return 2;
}
