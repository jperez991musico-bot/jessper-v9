// ================= Jessper · library/AudioDecode.h =================
// Decodificación PEREZOSA: se llama solo cuando el usuario activa un instrumento.
// Salida única para todo: PCM int16 intercalado (mono o estéreo). En el motor cada sample
// ocupa la mitad de RAM que en float32, y 16 bits es de sobra para tocar en vivo.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ByteSource.h"
#include "Instrument.h"

namespace jl {

struct DecodedAudio {
  std::vector<int16_t> pcm;    // intercalado L R L R… (o mono)
  int channels = 1;
  int rate = 44100;
  int64_t frames = 0;
  // Metadatos del propio WAV (chunk 'smpl'), útiles cuando el instrumento no trae loop/raíz
  int smplRoot = -1;
  int64_t smplLoopStart = -1, smplLoopEnd = -1;
};

struct WavInfo {
  int format = 0;              // 1 = PCM, 3 = float
  int channels = 0, rate = 0, bits = 0, blockAlign = 0;
  int64_t dataOffset = 0, dataBytes = 0;
  int smplRoot = -1;
  int64_t loopStart = -1, loopEnd = -1;   // loopEnd exclusivo
};

bool wavProbe(const ByteSource& src, WavInfo& info, std::string& err);
bool ncwProbe(const ByteSource& src, int& channels, int& bits, int& rate, int64_t& frames, std::string& err);

// Decodifica según ref.codec. `maxFrames` (0 = sin límite) evita reventar la RAM con samples gigantes.
bool decodeSample(const ByteSource& src, const SampleRef& ref, DecodedAudio& out, std::string& err,
                  int64_t maxFrames = 0);

}  // namespace jl
