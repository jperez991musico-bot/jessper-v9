// ================= Jessper · library/ByteSource.h =================
// Lectura aleatoria de archivos SIN cargarlos enteros en RAM.
//   · FdSource   → Android (Storage Access Framework entrega un file descriptor) y POSIX
//   · FileSource → PC / iOS / pruebas (ruta normal)
//   · MemSource  → buffers ya descomprimidos (XML de Kontakt, tests)
// Todo es portable C++17; no depende de Android.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(__unix__) || defined(__APPLE__) || defined(__ANDROID__)
#include <sys/stat.h>
#include <unistd.h>
#define JL_HAS_PREAD 1
#endif

namespace jl {

class ByteSource {
 public:
  virtual ~ByteSource() = default;
  virtual int64_t size() const = 0;
  // Lee hasta n bytes desde off. Devuelve los bytes leídos (0 si off está fuera).
  virtual size_t read(int64_t off, void* dst, size_t n) const = 0;

  bool readExact(int64_t off, void* dst, size_t n) const { return n == 0 || read(off, dst, n) == n; }
  std::vector<uint8_t> readVec(int64_t off, size_t n) const {
    std::vector<uint8_t> v(n);
    v.resize(read(off, v.data(), n));
    return v;
  }
  uint32_t u32le(int64_t off) const { uint8_t b[4] = {0}; readExact(off, b, 4); return b[0] | (b[1] << 8) | (b[2] << 16) | (uint32_t(b[3]) << 24); }
  uint32_t u32be(int64_t off) const { uint8_t b[4] = {0}; readExact(off, b, 4); return (uint32_t(b[0]) << 24) | (b[1] << 16) | (b[2] << 8) | b[3]; }
  uint16_t u16le(int64_t off) const { uint8_t b[2] = {0}; readExact(off, b, 2); return uint16_t(b[0] | (b[1] << 8)); }
  std::string fourcc(int64_t off) const { char c[4] = {0}; readExact(off, c, 4); return std::string(c, 4); }
};

#ifdef JL_HAS_PREAD
// El fd NO se cierra aquí: lo cierra quien lo abrió (Kotlin: ParcelFileDescriptor.close()).
class FdSource : public ByteSource {
 public:
  explicit FdSource(int fd) : fd_(fd) {
    struct stat st{};
    size_ = (fd >= 0 && fstat(fd, &st) == 0) ? static_cast<int64_t>(st.st_size) : 0;
  }
  int64_t size() const override { return size_; }
  size_t read(int64_t off, void* dst, size_t n) const override {
    if (off < 0 || off >= size_) return 0;
    size_t got = 0;
    auto* p = static_cast<uint8_t*>(dst);
    while (got < n) {
      ssize_t r = pread(fd_, p + got, n - got, static_cast<off_t>(off + got));
      if (r <= 0) break;
      got += static_cast<size_t>(r);
    }
    return got;
  }
 private:
  int fd_;
  int64_t size_ = 0;
};
#endif

class FileSource : public ByteSource {
 public:
  explicit FileSource(const std::string& path) {
    f_ = std::fopen(path.c_str(), "rb");
    if (f_) { std::fseek(f_, 0, SEEK_END); size_ = std::ftell(f_); }
  }
  ~FileSource() override { if (f_) std::fclose(f_); }
  bool ok() const { return f_ != nullptr; }
  int64_t size() const override { return size_; }
  size_t read(int64_t off, void* dst, size_t n) const override {
    if (!f_ || off < 0 || off >= size_) return 0;
    std::fseek(f_, static_cast<long>(off), SEEK_SET);
    return std::fread(dst, 1, n, f_);
  }
 private:
  std::FILE* f_ = nullptr;
  int64_t size_ = 0;
};

class MemSource : public ByteSource {
 public:
  explicit MemSource(std::vector<uint8_t> d) : d_(std::move(d)) {}
  MemSource(const uint8_t* p, size_t n) : d_(p, p + n) {}
  int64_t size() const override { return static_cast<int64_t>(d_.size()); }
  size_t read(int64_t off, void* dst, size_t n) const override {
    if (off < 0 || off >= size()) return 0;
    const size_t k = std::min(n, d_.size() - static_cast<size_t>(off));
    std::memcpy(dst, d_.data() + off, k);
    return k;
  }
  const std::vector<uint8_t>& data() const { return d_; }
 private:
  std::vector<uint8_t> d_;
};

// Ventana [off, off+len) de otra fuente: muestras incrustadas en un monolito sin copiarlas.
class SubSource : public ByteSource {
 public:
  SubSource(const ByteSource& base, int64_t off, int64_t len) : b_(base), off_(off), len_(len) {}
  int64_t size() const override { return len_; }
  size_t read(int64_t off, void* dst, size_t n) const override {
    if (off < 0 || off >= len_) return 0;
    return b_.read(off_ + off, dst, static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(n), len_ - off)));
  }
 private:
  const ByteSource& b_;
  int64_t off_, len_;
};

}  // namespace jl
