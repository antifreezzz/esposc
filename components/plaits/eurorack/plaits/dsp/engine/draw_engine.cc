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
const float kMorphAlpha = 0.002f; // ~10.4 мс на 48 кГц для X/Y морфинга
const float kFoldAlpha = 0.002f;  // ~10.4 мс на 48 кГц для wavefolder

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

static inline float SmoothTarget(float cur, float target, float alpha) {
  float d = target - cur;
  return fabsf(d) < 1e-5f ? target : cur + d * alpha;
}

void DrawEngine::Init(BufferAllocator* allocator) {
  (void)allocator;
  phase_ = 0.0f;
  previous_f0_ = 0.0f;
  x_ = 0.0f;
  y_ = 0.0f;
  fold_ = 0.0f;
  lp_ = 0.0f;
  prev_w00_ = prev_w10_ = prev_w01_ = prev_w11_ = 0.0f;
  prev_x0_ = -1;
  prev_y0_ = -1;
  last_out_ = 0.0f;
  dc_err_ = 0.0f;
  primed_ = false;
  edit_snap_ = false;
  waves_ = NULL;
}

void DrawEngine::Reset() {
  // Фазу не трогаем: смена типа не должна щёлкать.
  lp_ = 0.0f;
  prev_x0_ = -1;
  prev_y0_ = -1;
  dc_err_ = 0.0f;
  primed_ = false;
  edit_snap_ = false;
}

void DrawEngine::LoadUserData(const uint8_t* user_data) {
  if (user_data) {
    waves_ = (const int16_t*)(user_data);
  } else {
    // Таблицы не загружены: первые 16 волн встроенного банка Plaits.
    waves_ = wav_integrated_waves;
  }
  prev_x0_ = -1;
  if (primed_) {
    edit_snap_ = true;
  }
}

inline float DrawEngine::ReadWave(int x, int y, int phase_i, float phase_f) const {
  const size_t cell = size_t(y * kDrawGrid + x);
  return InterpolateWaveHermite(
      waves_ + cell * (kDrawTableSize + kDrawGuard), phase_i, phase_f);
}

inline void DrawEngine::ReadCorners(int x0, int x1, int y0, int y1, float phase,
                                    float* w00, float* w10, float* w01, float* w11) const {
  const float p = phase * kDrawTableSizeF;
  int p_integral = int(p);
  CONSTRAIN(p_integral, 0, int(kDrawTableSize) - 1);
  const float p_fractional = p - float(p_integral);

  *w00 = ReadWave(x0, y0, p_integral, p_fractional);
  *w10 = ReadWave(x1, y0, p_integral, p_fractional);
  *w01 = ReadWave(x0, y1, p_integral, p_fractional);
  *w11 = ReadWave(x1, y1, p_integral, p_fractional);
}

inline void DrawEngine::PrimePrev(int x0, int x1, int y0, int y1, float prev_phase) {
  ReadCorners(x0, x1, y0, y1, prev_phase, &prev_w00_, &prev_w10_, &prev_w01_, &prev_w11_);
  prev_x0_ = x0;
  prev_y0_ = y0;
}

void DrawEngine::Render(
    const EngineParameters& parameters,
    float* out,
    float* aux,
    size_t size,
    bool* already_enveloped) {
  *already_enveloped = false;
  if (!waves_) {
    waves_ = wav_integrated_waves;
  }

  float target_f0 = NoteToFrequency(parameters.note);
  CONSTRAIN(target_f0, 1e-6f, 0.45f);
  float target_x = parameters.timbre * float(kDrawGrid - 1);
  float target_y = parameters.morph * float(kDrawGrid - 1);
  float target_fold = parameters.harmonics;
  CONSTRAIN(target_x, 0.0f, float(kDrawGrid - 1));
  CONSTRAIN(target_y, 0.0f, float(kDrawGrid - 1));
  CONSTRAIN(target_fold, 0.0f, 1.0f);

  if (!primed_) {
    previous_f0_ = target_f0;
    x_ = target_x;
    y_ = target_y;
    fold_ = target_fold;
    primed_ = true;
  }

  const bool f0_moving = fabsf(target_f0 - previous_f0_) > 1e-7f;
  const float f0_step = f0_moving ? (target_f0 - previous_f0_) * EspRcp(float(size)) : 0.0f;
  float f0 = previous_f0_;
  float gain = f0_moving ? 0.0f : EspRcp(f0 * 131072.0f) * (0.95f - f0);
  float cutoff = f0_moving ? 0.0f : min(kDrawTableSizeF * f0, 1.0f);

  const bool moving_xy = (x_ != target_x || y_ != target_y);
  const bool moving_fold = (fold_ != target_fold);

  int x0 = int(x_);
  CONSTRAIN(x0, 0, kDrawGrid - 1);
  int x1 = x0 + 1 < kDrawGrid ? x0 + 1 : kDrawGrid - 1;
  float xf = x_ - float(x0);

  int y0 = int(y_);
  CONSTRAIN(y0, 0, kDrawGrid - 1);
  int y1 = y0 + 1 < kDrawGrid ? y0 + 1 : kDrawGrid - 1;
  float yf = y_ - float(y0);

  float fold = fold_;
  bool do_fold = fold > 1e-5f;
  float fold_drive = 1.0f + fold * 5.0f;
  float fold_wet = fold < 0.25f ? fold * 4.0f : 1.0f;

  size_t rem = size;
  while (rem--) {
    if (moving_xy) {
      x_ = SmoothTarget(x_, target_x, kMorphAlpha);
      y_ = SmoothTarget(y_, target_y, kMorphAlpha);
      x0 = int(x_);
      CONSTRAIN(x0, 0, kDrawGrid - 1);
      x1 = x0 + 1 < kDrawGrid ? x0 + 1 : kDrawGrid - 1;
      xf = x_ - float(x0);
      y0 = int(y_);
      CONSTRAIN(y0, 0, kDrawGrid - 1);
      y1 = y0 + 1 < kDrawGrid ? y0 + 1 : kDrawGrid - 1;
      yf = y_ - float(y0);
    }

    if (f0_moving) {
      f0 += f0_step;
      gain = EspRcp(f0 * 131072.0f) * (0.95f - f0);
      cutoff = min(kDrawTableSizeF * f0, 1.0f);
    }

    const float prev_phase = phase_;
    phase_ += f0;
    if (phase_ >= 1.0f) {
      phase_ -= 1.0f;
    }

    if (x0 != prev_x0_ || y0 != prev_y0_) {
      PrimePrev(x0, x1, y0, y1, prev_phase);
    }

    float w00, w10, w01, w11;
    ReadCorners(x0, x1, y0, y1, phase_, &w00, &w10, &w01, &w11);

    const float d00 = w00 - prev_w00_;
    const float d10 = w10 - prev_w10_;
    const float d01 = w01 - prev_w01_;
    const float d11 = w11 - prev_w11_;
    prev_w00_ = w00;
    prev_w10_ = w10;
    prev_w01_ = w01;
    prev_w11_ = w11;

    const float top = d00 + (d10 - d00) * xf;
    const float bot = d01 + (d11 - d01) * xf;
    const float d = top + (bot - top) * yf;

    if (edit_snap_) {
      lp_ = d * gain;
    } else {
      ONE_POLE(lp_, d * gain, cutoff);
    }
    float s = lp_;

    if (moving_fold) {
      fold = SmoothTarget(fold_, target_fold, kFoldAlpha);
      fold_ = fold;
      do_fold = fold > 1e-5f;
      if (do_fold) {
        fold_drive = 1.0f + fold * 5.0f;
        fold_wet = fold < 0.25f ? fold * 4.0f : 1.0f;
      }
    }

    if (do_fold) {
      const float folded = FastSinFold(s * fold_drive);
      s += (folded - s) * fold_wet;
    }

    if (edit_snap_) {
      dc_err_ = last_out_ - s;
      edit_snap_ = false;
    }
    if (dc_err_ != 0.0f) {
      s += dc_err_;
      dc_err_ *= 0.985f;
      if (fabsf(dc_err_) < 1e-6f) {
        dc_err_ = 0.0f;
      }
    }
    last_out_ = s;

    *out++ = s;
    *aux++ = s;
  }

  previous_f0_ = target_f0;
}

}  // namespace plaits
