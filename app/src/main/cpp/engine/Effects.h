// ================= StageLoop · Effects.h =================
// Mezcla por canal y efectos de ENVÍO (portable, sin dependencias, sin reservas en el hilo de audio):
//   Strip (uno por canal):  COMP → EQ (graves/medios/agudos) → PAN → salida seca + 4 envíos
//   Sends (globales):       Reverb · Delay 1 · Delay 2 · Chorus   (devuelven solo la señal "mojada" al master)
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace sl {

// ---- Parámetros globales de los efectos (Engine::setFx) ----
enum FxParam { FX_REV_SIZE = 0, FX_REV_DAMP, FX_D1_TIME, FX_D1_FB, FX_D2_TIME, FX_D2_FB, FX_CHO_RATE, FX_CHO_DEPTH, FX_COUNT };
// ---- Parámetros por canal (Engine::setChParam) ----
enum ChParam { CH_PAN = 0, CH_SEND_REV, CH_SEND_D1, CH_SEND_D2, CH_SEND_CHO, CH_COMP, CH_EQ, CH_EQ_LOW, CH_EQ_MID, CH_EQ_HIGH, CH_COUNT };
constexpr int kSends = 4;   // 0 reverb, 1 delay1, 2 delay2, 3 chorus

struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  inline float run(float x) {
    const float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  void set(float nb0, float nb1, float nb2, float na0, float na1, float na2) {
    b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
  }
  void shelf(float sr, float f, float db, bool high) {
    const float A = std::pow(10.0f, db / 40.0f), w = 2.0f * 3.14159265f * f / sr;
    const float cs = std::cos(w), sn = std::sin(w), be = 2.0f * std::sqrt(A) * (sn / 2.0f) * 0.7071f * 1.4142f;
    if (high)
      set(A * ((A + 1) + (A - 1) * cs + be), -2 * A * ((A - 1) + (A + 1) * cs), A * ((A + 1) + (A - 1) * cs - be),
          (A + 1) - (A - 1) * cs + be, 2 * ((A - 1) - (A + 1) * cs), (A + 1) - (A - 1) * cs - be);
    else
      set(A * ((A + 1) - (A - 1) * cs + be), 2 * A * ((A - 1) - (A + 1) * cs), A * ((A + 1) - (A - 1) * cs - be),
          (A + 1) + (A - 1) * cs + be, -2 * ((A - 1) + (A + 1) * cs), (A + 1) + (A - 1) * cs - be);
  }
  void peak(float sr, float f, float db, float q) {
    const float A = std::pow(10.0f, db / 40.0f), w = 2.0f * 3.14159265f * f / sr;
    const float cs = std::cos(w), al = std::sin(w) / (2.0f * q);
    set(1 + al * A, -2 * cs, 1 - al * A, 1 + al / A, -2 * cs, 1 - al / A);
  }
};

// ---------------------------------------------------------------------------------------------
// Tira de canal
// ---------------------------------------------------------------------------------------------
class Strip {
 public:
  void init(int sr) { sr_ = sr; atk_ = 1.0f - std::exp(-1.0f / (0.005f * sr)); rel_ = 1.0f - std::exp(-1.0f / (0.12f * sr)); eqCoef(); }
  void set(int id, float v) {
    switch (id) {
      case CH_PAN: panT = std::max(-1.0f, std::min(1.0f, v)); break;
      case CH_SEND_REV: case CH_SEND_D1: case CH_SEND_D2: case CH_SEND_CHO:
        sendT[id - CH_SEND_REV] = std::max(0.0f, std::min(1.5f, v)); break;
      case CH_COMP: comp = v > 0.5f; break;
      case CH_EQ: eq = v > 0.5f; break;
      case CH_EQ_LOW: db[0] = v; eqCoef(); break;
      case CH_EQ_MID: db[1] = v; eqCoef(); break;
      case CH_EQ_HIGH: db[2] = v; eqCoef(); break;
    }
  }
  // buf: estéreo intercalado, se procesa en sitio y se acumula en out y en los 4 buses de envío.
  void process(float* buf, int n, float* out, float* const sendBus[kSends]) {
    const float p0 = pan_, dp = (panT - p0) / static_cast<float>(std::max(1, n));
    float s0[kSends], ds[kSends];
    for (int k = 0; k < kSends; ++k) { s0[k] = send_[k]; ds[k] = (sendT[k] - s0[k]) / static_cast<float>(std::max(1, n)); }
    for (int i = 0; i < n; ++i) {
      float l = buf[2 * i], r = buf[2 * i + 1];
      if (eq) {
        l = hi_[0].run(mid_[0].run(lo_[0].run(l)));
        r = hi_[1].run(mid_[1].run(lo_[1].run(r)));
      }
      if (comp) {
        const float lvl = std::max(std::fabs(l), std::fabs(r));
        env_ += (lvl > env_ ? atk_ : rel_) * (lvl - env_);
        float g = 1.0f;
        if (env_ > kThr) g = std::exp2(std::log2(env_ / kThr) * (1.0f / 3.0f - 1.0f));   // ratio 4:1
        g *= 1.26f;                                                                       // +3 dB de ganancia de compensación
        l *= g; r *= g;
      }
      const float pn = p0 + dp * i;                                                      // balance: el centro no cambia el nivel
      l *= pn > 0 ? 1.0f - pn : 1.0f; r *= pn < 0 ? 1.0f + pn : 1.0f;
      out[2 * i] += l; out[2 * i + 1] += r;
      for (int k = 0; k < kSends; ++k) {
        const float sv = s0[k] + ds[k] * i;
        if (sv > 0.0005f) { sendBus[k][2 * i] += l * sv; sendBus[k][2 * i + 1] += r * sv; }
      }
    }
    for (int k = 0; k < kSends; ++k) send_[k] = sendT[k];
    pan_ = panT;
  }
  float panT = 0.0f, sendT[kSends] = {0, 0, 0, 0};
  bool comp = false, eq = false;

 private:
  static constexpr float kThr = 0.25f;                                                  // -18 dBFS
  void eqCoef() {
    for (int c = 0; c < 2; ++c) {
      lo_[c].shelf(static_cast<float>(sr_), 120.0f, db[0], false);
      mid_[c].peak(static_cast<float>(sr_), 1000.0f, db[1], 0.9f);
      hi_[c].shelf(static_cast<float>(sr_), 5000.0f, db[2], true);
    }
  }
  int sr_ = 48000;
  float atk_ = 0.01f, rel_ = 0.001f, env_ = 0.0f, pan_ = 0.0f, send_[kSends] = {0, 0, 0, 0}, db[3] = {0, 0, 0};
  Biquad lo_[2], mid_[2], hi_[2];
};

// ---------------------------------------------------------------------------------------------
// Efectos de envío
// ---------------------------------------------------------------------------------------------
class Sends {
 public:
  explicit Sends(int sr) : sr_(sr) {
    const double k = sr / 44100.0;
    static const int cT[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
    static const int aT[4] = {556, 441, 341, 225};
    for (int c = 0; c < 2; ++c) {
      for (int i = 0; i < 8; ++i) comb_[c][i].init(static_cast<int>((cT[i] + (c ? 23 : 0)) * k));
      for (int i = 0; i < 4; ++i) ap_[c][i].init(static_cast<int>((aT[i] + (c ? 23 : 0)) * k));
      for (auto& d : dly_) d[c].assign(static_cast<size_t>(sr * 2.0) + 4, 0.0f);
      cho_[c].assign(static_cast<size_t>(sr * 0.08) + 4, 0.0f);
    }
    t_[0] = 0.32f; t_[1] = 0.50f; fb_[0] = 0.35f; fb_[1] = 0.35f;
    cur_[0] = t_[0]; cur_[1] = t_[1];
    recompute();
  }
  void set(int id, float v) {
    if (!std::isfinite(v)) return;
    switch (id) {
      case FX_REV_SIZE: size_ = v; break;
      case FX_REV_DAMP: damp_ = v; break;
      case FX_D1_TIME: t_[0] = v; break;
      case FX_D1_FB: fb_[0] = v; break;
      case FX_D2_TIME: t_[1] = v; break;
      case FX_D2_FB: fb_[1] = v; break;
      case FX_CHO_RATE: rate_ = v; break;
      case FX_CHO_DEPTH: depth_ = v; break;
      default: return;
    }
    recompute();
  }
  // Suma las señales "mojadas" en out (estéreo intercalado). Los buses son estéreo intercalados.
  void process(float* out, float* const bus[kSends], int n) {
    const float lfoInc = 6.2831853f * rate_ / sr_;
    const size_t cLen = cho_[0].size();
    const float base = 0.014f * sr_, dep = depth_ * 0.006f * sr_;
    for (int i = 0; i < n; ++i) {
      float y[2] = {0, 0};
      // Reverb
      {
        const float in = (bus[0][2 * i] + bus[0][2 * i + 1]) * 0.015f;
        for (int c = 0; c < 2; ++c) {
          float acc = 0;
          for (int k = 0; k < 8; ++k) acc += comb_[c][k].run(in, rFb_, rDamp_);
          for (int k = 0; k < 4; ++k) acc = ap_[c][k].run(acc);
          y[c] += acc * 3.0f;
        }
      }
      // Delays 1 y 2 (ping-pong)
      for (int d = 0; d < 2; ++d) {
        cur_[d] += (std::min(1.95f, std::max(0.02f, t_[d])) - cur_[d]) * 0.0008f;
        const size_t len = dly_[d][0].size();
        float rp = static_cast<float>(pos_[d]) - cur_[d] * sr_;
        while (rp < 0) rp += static_cast<float>(len);
        const size_t i0 = static_cast<size_t>(rp) % len, i1 = (i0 + 1) % len;
        const float fr = rp - std::floor(rp), fb = std::min(0.92f, std::max(0.0f, fb_[d]));
        float w[2];
        for (int c = 0; c < 2; ++c) w[c] = dly_[d][c][i0] + (dly_[d][c][i1] - dly_[d][c][i0]) * fr;
        dly_[d][0][pos_[d]] = bus[1 + d][2 * i] + w[1] * fb;
        dly_[d][1][pos_[d]] = bus[1 + d][2 * i + 1] + w[0] * fb;
        y[0] += w[0]; y[1] += w[1];
        pos_[d] = (pos_[d] + 1) % len;
      }
      // Chorus
      for (int c = 0; c < 2; ++c) {
        cho_[c][cPos_] = bus[3][2 * i + c];
        const float d = base + dep * std::sin(lfo_ + (c ? 1.5707963f : 0.0f));
        float rp = static_cast<float>(cPos_) - d;
        while (rp < 0) rp += static_cast<float>(cLen);
        const size_t i0 = static_cast<size_t>(rp) % cLen, i1 = (i0 + 1) % cLen;
        const float fr = rp - std::floor(rp);
        y[c] += cho_[c][i0] + (cho_[c][i1] - cho_[c][i0]) * fr;
      }
      cPos_ = (cPos_ + 1) % cLen;
      lfo_ += lfoInc; if (lfo_ > 6.2831853f) lfo_ -= 6.2831853f;

      out[2 * i] += y[0]; out[2 * i + 1] += y[1];
    }
  }

 private:
  struct Comb {
    std::vector<float> buf; size_t pos = 0; float store = 0;
    void init(int n) { buf.assign(static_cast<size_t>(std::max(8, n)), 0.0f); pos = 0; store = 0; }
    inline float run(float in, float fb, float damp) {
      const float o = buf[pos];
      store = o * (1.0f - damp) + store * damp;
      buf[pos] = in + store * fb;
      if (++pos >= buf.size()) pos = 0;
      return o;
    }
  };
  struct Allpass {
    std::vector<float> buf; size_t pos = 0;
    void init(int n) { buf.assign(static_cast<size_t>(std::max(8, n)), 0.0f); pos = 0; }
    inline float run(float in) {
      const float b = buf[pos], o = -in + b;
      buf[pos] = in + b * 0.5f;
      if (++pos >= buf.size()) pos = 0;
      return o;
    }
  };
  void recompute() {
    rFb_ = 0.70f + 0.28f * std::max(0.0f, std::min(1.0f, size_));
    rDamp_ = 0.05f + 0.85f * std::max(0.0f, std::min(1.0f, damp_));
    rate_ = std::max(0.05f, rate_);
  }
  const int sr_;
  float size_ = 0.7f, damp_ = 0.5f, rate_ = 0.8f, depth_ = 0.5f, rFb_ = 0.8f, rDamp_ = 0.4f;
  float t_[2], fb_[2], cur_[2];
  Comb comb_[2][8];
  Allpass ap_[2][4];
  std::vector<float> dly_[2][2], cho_[2];
  size_t pos_[2] = {0, 0}, cPos_ = 0;
  float lfo_ = 0.0f;
};

}  // namespace sl
