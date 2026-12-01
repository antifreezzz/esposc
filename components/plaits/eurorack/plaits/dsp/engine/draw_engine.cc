// Copyright 2026 (esposc): DRAW - 2D-вейвтейбл 4x4 + гладкий wavefolder (см. draw_engine.h).

#include "plaits/dsp/engine/draw_engine.h"

#include <algorithm>
#include <cmath>

#include "plaits/resources.h"

namespace plaits {

using namespace std;
using namespace stmlib;

const size_t kDrawTableSize = 128;
const size_t kDrawGuard = 4;
const float kDrawTableSizeF = float(kDrawTableSize);
const int kDrawGrid = 4;

// Гладкий периодический wavefolder: аппроксимация sin(pi/2 * u) через треугольник и кубический полином.
// На u = +-1 производная равна 0, поэтому сгибы мягкие; без вызовов libm и без делений.
static inline float FastSinFold(float u) {
  float t = u * 0.25f + 0.25f;
  int ti = int(t);
  if (t < 0.0f && float(ti) != t) {
    ti -= 1;
  }
  t -= float(ti);
  float d = t - 0.5f;
  float tri = 1.0f - 4.0f * (d < 0.0f ? -d : d);
  return tri * (1.5f - 0.5f * tri * tri);
}

void DrawEngine::Init(BufferAllocator* allocator) {
  (void)allocator;
  phase_ = 0.0f;
  x_ = 0.0f;
  y_ = 0.0f;
  fold_ = 0.0f;
  waves_ = NULL;
  diff_out_.Init();
}

void DrawEngine::Reset() {
  // Фазу не трогаем: смена типа не должна щёлкать.
}

void DrawEngine::LoadUserData(const uint8_t* user_data) {
  if (user_data) {
    waves_ = (const int16_t*)(user_data);
  } else {
    // Таблицы не загружены: первые 16 волн встроенного банка Plaits.
    waves_ = wav_integrated_waves;
  }
}

inline float DrawEngine::ReadWave(int x, int y, int phase_i, float phase_f) const {
  const size_t cell = size_t(y * kDrawGrid + x);
  return InterpolateWaveHermite(
      waves_ + cell * (kDrawTableSize + kDrawGuard), phase_i, phase_f);
}

void DrawEngine::Render(
    const EngineParameters& parameters,
    float* out,
    float* aux,
    size_t size,
    bool* already_enveloped) {
  *already_enveloped = false;

  const float f0 = NoteToFrequency(parameters.note);

  ONE_POLE(x_, parameters.timbre * float(kDrawGrid - 1), 0.25f);
  ONE_POLE(y_, parameters.morph * float(kDrawGrid - 1), 0.25f);
  ONE_POLE(fold_, parameters.harmonics, 0.15f);

  CONSTRAIN(x_, 0.0f, float(kDrawGrid - 1));
  CONSTRAIN(y_, 0.0f, float(kDrawGrid - 1));
  CONSTRAIN(fold_, 0.0f, 1.0f);

  const float gain = (1.0f / (f0 * 131072.0f)) * (0.95f - f0);
  const float cutoff = min(kDrawTableSizeF * f0, 1.0f);

  const int x0 = int(x_);
  const int x1 = x0 + 1 < kDrawGrid ? x0 + 1 : kDrawGrid - 1;
  const float xf = x_ - float(x0);

  const int y0 = int(y_);
  const int y1 = y0 + 1 < kDrawGrid ? y0 + 1 : kDrawGrid - 1;
  const float yf = y_ - float(y0);

  const bool do_fold = fold_ > 0.001f;
  const float fold_drive = 1.0f + fold_ * 5.0f;
  const float fold_wet = fold_ < 0.25f ? fold_ * 4.0f : 1.0f;

  while (size--) {
    phase_ += f0;
    if (phase_ >= 1.0f) {
      phase_ -= 1.0f;
    }

    const float p = phase_ * kDrawTableSizeF;
    int p_integral = int(p);
    CONSTRAIN(p_integral, 0, int(kDrawTableSize) - 1);
    const float p_fractional = p - float(p_integral);

    const float w00 = ReadWave(x0, y0, p_integral, p_fractional);
    const float w10 = ReadWave(x1, y0, p_integral, p_fractional);
    const float w01 = ReadWave(x0, y1, p_integral, p_fractional);
    const float w11 = ReadWave(x1, y1, p_integral, p_fractional);

    const float top = w00 + (w10 - w00) * xf;
    const float bot = w01 + (w11 - w01) * xf;
    float s = diff_out_.Process(cutoff, top + (bot - top) * yf) * gain;

    if (do_fold) {
      const float folded = FastSinFold(s * fold_drive);
      s += (folded - s) * fold_wet;
    }

    *out++ = s;
    *aux++ = s;
  }
}

}  // namespace plaits
