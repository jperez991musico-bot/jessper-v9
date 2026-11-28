// ================= Jessper · android/library_jni.cpp =================
// JNI de LibraryBridge.kt → módulo portable cpp/library. Kotlin abre el documento con SAF
// (ParcelFileDescriptor) y pasa el fd; aquí se lee con pread() sin copiar el archivo.
// Todas las llamadas corren en hilos de fondo de Kotlin, nunca en el hilo de audio.
#include <jni.h>

#include <cstring>
#include <new>
#include <sstream>
#include <string>

#include "AudioEngine.h"
#include "Library.h"

sl::Engine* jessper_engine();   // native_audio.cpp

namespace {

std::string jstr(JNIEnv* env, jstring s) {
  if (!s) return std::string();
  const char* c = env->GetStringUTFChars(s, nullptr);
  std::string r(c ? c : "");
  if (c) env->ReleaseStringUTFChars(s, c);
  return r;
}

jstring jout(JNIEnv* env, const std::string& s) {
  // NewStringUTF exige "Modified UTF-8": se pasa por UTF-16 para aceptar cualquier UTF-8 válido.
  std::u16string u;
  u.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp; int n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); n = 2; }
    else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); n = 3; }
    else if ((c >> 3) == 30 && i + 3 < s.size()) { cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); n = 4; }
    else { cp = 0xFFFD; n = 1; }
    if (cp >= 0x10000) { cp -= 0x10000; u += static_cast<char16_t>(0xD800 + (cp >> 10)); u += static_cast<char16_t>(0xDC00 + (cp & 0x3FF)); }
    else u += static_cast<char16_t>(cp);
    i += n;
  }
  return env->NewString(reinterpret_cast<const jchar*>(u.data()), static_cast<jsize>(u.size()));
}

std::string jsonEsc(const std::string& s) {
  std::string o;
  for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if (static_cast<unsigned char>(c) >= 0x20) o += c; }
  return o;
}

jl::SampleRef refOf(jint codec, jlong off, jlong offR, jlong frames, jint rate, jlong len) {
  jl::SampleRef r;
  r.codec = static_cast<jl::Codec>(codec);
  r.offset = off;
  r.offsetR = offR;
  r.frames = frames;
  r.rate = rate;
  r.embedLen = len;
  return r;
}

}  // namespace

extern "C" {

JNIEXPORT jstring JNICALL Java_com_jessper_app_LibraryBridge_nIndexFile(JNIEnv* env, jobject, jint fd, jstring ext, jstring name,
    jboolean protegida, jint nInst, jstring siblings, jint oct) {
  try {
    jl::FdSource src(fd);
    jl::KontaktHints h;
    h.libraryProtected = protegida == JNI_TRUE;
    h.instrumentsInFolder = nInst;
    h.octaveOffset = oct;
    std::stringstream ss(jstr(env, siblings));
    for (std::string line; std::getline(ss, line);) if (!line.empty()) h.siblingSamples.push_back(line);
    return jout(env, jl::toJson(jl::indexFile(src, jstr(env, ext), jstr(env, name), h)));
  } catch (const std::bad_alloc&) {
    return jout(env, R"({"format":"","version":"","status":"error","message":"Sin memoria al leer el archivo","samples":[],"instruments":[]})");
  }
}

// Decodifica y carga directamente en el motor Oboe. Devuelve JSON con los datos reales del audio.
JNIEXPORT jstring JNICALL Java_com_jessper_app_LibraryBridge_nLoadSample(JNIEnv* env, jobject, jint engineId, jint fd, jint codec,
    jlong off, jlong offR, jlong frames, jint rate, jlong len) {
  sl::Engine* eng = jessper_engine();
  if (!eng) return jout(env, R"({"ok":false,"err":"motor nativo inactivo"})");
  try {
    jl::FdSource src(fd);
    jl::DecodedAudio a;
    std::string err;
    if (!jl::decodeSample(src, refOf(codec, off, offR, frames, rate, len), a, err))
      return jout(env, "{\"ok\":false,\"err\":\"" + jsonEsc(err) + "\"}");
    if (!eng->loadSampleInt16(engineId, a.pcm.data(), static_cast<int>(a.frames), a.channels, a.rate))
      return jout(env, "{\"ok\":false,\"err\":\"el motor rechazó la muestra: id fuera de rango o vacía\"}");
    eng->collectGarbage();
    std::string o = "{\"ok\":true,\"frames\":" + std::to_string(a.frames) + ",\"ch\":" + std::to_string(a.channels) +
                    ",\"sr\":" + std::to_string(a.rate) + ",\"root\":" + std::to_string(a.smplRoot) +
                    ",\"ls\":" + std::to_string(a.smplLoopStart) + ",\"le\":" + std::to_string(a.smplLoopEnd) + "}";
    return jout(env, o);
  } catch (const std::bad_alloc&) {
    return jout(env, R"({"ok":false,"err":"sin memoria para esta muestra"})");
  }
}

// Para Web Audio (sin motor nativo): cabecera de 6 int32 LE (sr, ch, frames, root, ls, le) + PCM int16 LE.
JNIEXPORT jbyteArray JNICALL Java_com_jessper_app_LibraryBridge_nDecodePcm(JNIEnv* env, jobject, jint fd, jint codec,
    jlong off, jlong offR, jlong frames, jint rate, jlong len) {
  try {
    jl::FdSource src(fd);
    jl::DecodedAudio a;
    std::string err;
    if (!jl::decodeSample(src, refOf(codec, off, offR, frames, rate, len), a, err)) return nullptr;
    const int32_t head[6] = {a.rate, a.channels, static_cast<int32_t>(a.frames), a.smplRoot,
                             static_cast<int32_t>(a.smplLoopStart), static_cast<int32_t>(a.smplLoopEnd)};
    const jsize total = static_cast<jsize>(sizeof head + a.pcm.size() * 2);
    jbyteArray arr = env->NewByteArray(total);
    if (!arr) return nullptr;
    env->SetByteArrayRegion(arr, 0, sizeof head, reinterpret_cast<const jbyte*>(head));
    env->SetByteArrayRegion(arr, sizeof head, static_cast<jsize>(a.pcm.size() * 2), reinterpret_cast<const jbyte*>(a.pcm.data()));
    return arr;
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

JNIEXPORT jstring JNICALL Java_com_jessper_app_LibraryBridge_nExtractXml(JNIEnv* env, jobject, jint fd) {
  jl::FdSource src(fd);
  std::string xml, err;
  return jout(env, jl::extractKontaktXml(src, xml, err) ? xml : "ERROR: " + err);
}

}  // extern "C"
