// ================= StageLoop · android/native_audio.cpp =================
// Oboe (AAudio/OpenSL) + JNI. NO compilado en este entorno: es plantilla para tu proyecto Android.
// Requiere Oboe >= 1.8 (prefab) y la carpeta ../engine.
#include <jni.h>
#include <oboe/Oboe.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include "AudioEngine.h"

// Modos de latencia (los elige el usuario en ⚙️ Ajustes → ⚡ LATENCIA):
//   0 baja  → 1 ráfaga (lo mínimo); si hay un corte sube sola hasta 3 ráfagas
//   1 media → ≥3 ráfagas / 10 ms; si hay un corte sube sola (estable en vivo)
//   2 alta  → ≥6 ráfagas / 25 ms, modo compartido; si hay un corte sube sola (máxima seguridad)
namespace {
std::unique_ptr<sl::Engine> g_engine;
std::shared_ptr<oboe::AudioStream> g_stream;
std::mutex g_streamMx;                       // abrir / cerrar / reabrir (nunca en el hilo de audio)
std::atomic<int> g_modo{1};
std::atomic<int> g_minFrames{0}, g_maxFrames{0};
std::atomic<int> g_lastXrun{0};              // cortes vistos en el stream actual
std::atomic<int> g_xrunPrev{0};              // cortes acumulados de streams anteriores
oboe::SharingMode g_sharingReq = oboe::SharingMode::Exclusive;

oboe::SharingMode sharingDe(int modo) { return modo == 2 ? oboe::SharingMode::Shared : oboe::SharingMode::Exclusive; }

// Si el hilo de audio no llega a tiempo (xrun), agranda el búfer una ráfaga (hasta el máximo del modo).
void afinar(oboe::AudioStream* s) {
  auto x = s->getXRunCount();
  if (!x) return;
  const int n = x.value();
  if (n <= g_lastXrun.load(std::memory_order_relaxed)) return;
  g_lastXrun.store(n, std::memory_order_relaxed);
  const int cur = s->getBufferSizeInFrames(), burst = std::max(1, s->getFramesPerBurst());
  const int next = std::min(cur + burst, g_maxFrames.load(std::memory_order_relaxed));
  if (next > cur) s->setBufferSizeInFrames(next);
}

bool openLocked(int modo);   // requiere g_streamMx tomado

class Callback : public oboe::AudioStreamDataCallback, public oboe::AudioStreamErrorCallback {
 public:
  oboe::DataCallbackResult onAudioReady(oboe::AudioStream* s, void* data, int32_t frames) override {
    g_engine->render(static_cast<float*>(data), frames);   // estéreo float intercalado
    afinar(s);
    return oboe::DataCallbackResult::Continue;
  }
  // Se desconectaron los audífonos / cambió la salida: reabre el stream con el mismo modo.
  void onErrorAfterClose(oboe::AudioStream*, oboe::Result) override {
    std::lock_guard<std::mutex> l(g_streamMx);
    if (g_engine) openLocked(g_modo.load());
  }
};
std::shared_ptr<Callback> g_cb = std::make_shared<Callback>();

// Ajusta el tamaño del búfer del stream abierto según el modo.
void aplicarBufer(int modo) {
  auto s = g_stream;
  if (!s) return;
  const int burst = std::max(1, s->getFramesPerBurst()), sr = s->getSampleRate();
  const int cap = s->getBufferCapacityInFrames();
  auto redondea = [&](int f) { return ((f + burst - 1) / burst) * burst; };
  auto enMs = [&](double ms) { return redondea(static_cast<int>(sr * ms / 1000.0)); };
  int mn, mx;
  switch (modo) {
    case 0:  mn = burst;                                mx = burst * 3; break;
    case 2:  mn = std::max(burst * 6, enMs(25.0));      mx = cap > 0 ? cap : mn * 2; break;
    default: mn = std::max(burst * 3, enMs(10.0));      mx = cap > 0 ? cap : mn * 2; break;
  }
  if (cap > 0) { mn = std::min(mn, cap); mx = std::min(std::max(mx, mn), cap); }
  g_minFrames.store(mn); g_maxFrames.store(mx);
  auto x = s->getXRunCount();
  g_lastXrun.store(x ? x.value() : 0);
  s->setBufferSizeInFrames(mn);
}

void cerrarLocked() {
  if (!g_stream) return;
  auto x = g_stream->getXRunCount();
  if (x) g_xrunPrev.fetch_add(x.value());
  g_stream->stop();
  g_stream->close();
  g_stream.reset();
}

bool openLocked(int modo) {
  cerrarLocked();
  for (int pasada = 0; pasada < 2; ++pasada) {
    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Output)
        ->setPerformanceMode(oboe::PerformanceMode::LowLatency)   // camino rápido de AAudio
        ->setSharingMode(sharingDe(modo))                         // si el dispositivo no lo da, Oboe cae a Shared
        ->setFormat(oboe::AudioFormat::Float)
        ->setChannelCount(oboe::ChannelCount::Stereo)
        ->setUsage(oboe::Usage::Media)
        ->setDataCallback(g_cb)
        ->setErrorCallback(g_cb);
    // Pasada 0: frecuencia nativa del dispositivo (sin remuestreo). Pasada 1 (solo si el motor ya existe
    // con otra frecuencia, p. ej. tras cambiar de altavoz a Bluetooth): se fuerza la del motor.
    if (pasada == 1 && g_engine)
      b.setSampleRate(g_engine->sampleRate())->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium);
    std::shared_ptr<oboe::AudioStream> s;
    if (b.openStream(s) != oboe::Result::OK) return false;
    if (!g_engine) g_engine = std::make_unique<sl::Engine>(s->getSampleRate());
    else if (s->getSampleRate() != g_engine->sampleRate()) { s->close(); continue; }
    g_stream = s;
    g_sharingReq = sharingDe(modo);
    aplicarBufer(modo);
    return s->requestStart() == oboe::Result::OK;
  }
  return false;
}

std::string jstr(JNIEnv* env, jstring s) {
  const char* c = env->GetStringUTFChars(s, nullptr);
  std::string r(c);
  env->ReleaseStringUTFChars(s, c);
  return r;
}
}  // namespace

// Lo usa library_jni.cpp para cargar muestras decodificadas en C++ directamente en el motor.
sl::Engine* jessper_engine() { return g_engine.get(); }

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_jessper_app_NativeAudioBridge_nStart(JNIEnv*, jobject) {
  std::lock_guard<std::mutex> l(g_streamMx);
  if (g_stream) return JNI_TRUE;
  return openLocked(g_modo.load()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nStop(JNIEnv*, jobject) {
  std::lock_guard<std::mutex> l(g_streamMx);
  cerrarLocked();
  g_engine.reset();
}

// ---- Latencia: 0 baja · 1 media · 2 alta. Se aplica al instante (solo reabre el stream si cambia el modo de compartición) ----
JNIEXPORT jboolean JNICALL Java_com_jessper_app_NativeAudioBridge_nSetLatency(JNIEnv*, jobject, jint modo) {
  const int m = std::min(2, std::max(0, static_cast<int>(modo)));
  g_modo.store(m);
  std::lock_guard<std::mutex> l(g_streamMx);
  if (!g_stream) return JNI_TRUE;                       // se aplicará al abrir el stream
  if (g_sharingReq != sharingDe(m)) return openLocked(m) ? JNI_TRUE : JNI_FALSE;
  aplicarBufer(m);
  return JNI_TRUE;
}

JNIEXPORT jstring JNICALL Java_com_jessper_app_NativeAudioBridge_nLatencyInfo(JNIEnv* env, jobject) {
  std::unique_lock<std::mutex> l(g_streamMx, std::try_to_lock);
  if (!l.owns_lock() || !g_stream) return env->NewStringUTF("{}");
  auto x = g_stream->getXRunCount();
  const int xr = g_xrunPrev.load() + (x ? x.value() : 0);
  const std::string j = "{\"frames\":" + std::to_string(g_stream->getBufferSizeInFrames()) +
      ",\"burst\":" + std::to_string(g_stream->getFramesPerBurst()) +
      ",\"sr\":" + std::to_string(g_stream->getSampleRate()) +
      ",\"xruns\":" + std::to_string(xr) +
      ",\"modo\":" + std::to_string(g_modo.load()) + "}";
  return env->NewStringUTF(j.c_str());
}

// ---- Mensajes de JS: todos son "encolar y volver" (no bloquean el hilo del WebView) ----
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nPlay(JNIEnv*, jobject, jint voice, jint sample,
    jfloat rate, jfloat gain, jint ch, jint ls, jint le) { if (g_engine) g_engine->play(voice, sample, rate, gain, ch, ls, le); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nStop2(JNIEnv*, jobject, jint voice, jint ms) { if (g_engine) g_engine->stop(voice, ms); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nStopAll(JNIEnv*, jobject, jint ms) { if (g_engine) g_engine->stopAll(ms); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nChGain(JNIEnv*, jobject, jint ch, jfloat g) { if (g_engine) g_engine->setChannelGain(ch, g); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nMaster(JNIEnv*, jobject, jfloat g) { if (g_engine) g_engine->setMaster(g); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nChp(JNIEnv*, jobject, jint ch, jint id, jfloat v) { if (g_engine) g_engine->setChParam(ch, id, v); }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nFx(JNIEnv*, jobject, jint id, jfloat v) { if (g_engine) g_engine->setFx(id, v); }

// ---- Precarga: se llama desde un hilo de fondo (ver Kotlin), nunca al pulsar ----
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nLoad(JNIEnv* env, jobject, jint id, jint sr, jint ch,
    jint frames, jstring b64) { if (g_engine) { g_engine->loadSampleInt16B64(id, sr, ch, frames, jstr(env, b64)); g_engine->collectGarbage(); } }
JNIEXPORT void JNICALL Java_com_jessper_app_NativeAudioBridge_nUnload(JNIEnv*, jobject, jint id) { if (g_engine) g_engine->unloadSample(id); }

}  // extern "C"
