// Copyright 2026 (esposc): DRAW - 2D-вейвтейбл 4x4 (16 своих волн) + wavefolder в реальном времени.
//
// Волны рисуются в редакторе DRAW на панели (acid_wt.c -> acid_wt_osc_build): 16 интегрированных
// таблиц по 128 точек + 4 стража Hermite, int16 (сетка 4x4, индекс y * 4 + x).
// TIMBRE - ось X (0..3), MORPH - ось Y (0..3), билинейная интерполяция по 4 соседним волнам.
// HARMONICS - гладкий wavefolder (до 3 полных сгибов без libm и без делений в цикле).

#ifndef PLAITS_DSP_ENGINE_DRAW_ENGINE_H_
#define PLAITS_DSP_ENGINE_DRAW_ENGINE_H_

#include "plaits/dsp/engine/engine.h"
#include "plaits/dsp/oscillator/wavetable_oscillator.h"

namespace plaits {

class DrawEngine : public Engine {
 public:
  DrawEngine() { }
  ~DrawEngine() { }

  virtual void Init(stmlib::BufferAllocator* allocator);
  virtual void Reset();
  virtual void LoadUserData(const uint8_t* user_data);
  virtual void Render(const EngineParameters& parameters,
      float* out,
      float* aux,
      size_t size,
      bool* already_enveloped);

 private:
  inline float ReadWave(int x, int y, int phase_i, float phase_f) const;
  inline void ReadCorners(int x0, int x1, int y0, int y1, float phase,
                          float* w00, float* w10, float* w01, float* w11) const;
  inline void PrimePrev(int x0, int x1, int y0, int y1, float prev_phase);

  float phase_;
  float previous_f0_;

  float x_;     // 0..3, плавно по TIMBRE
  float y_;     // 0..3, плавно по MORPH
  float fold_;  // 0..1, плавно по HARMONICS
  float lp_;    // сглаженная производная в уже нормированном масштабе

  float prev_w00_;
  float prev_w10_;
  float prev_w01_;
  float prev_w11_;
  int prev_x0_;
  int prev_y0_;

  float last_out_;
  float dc_err_;
  bool primed_;
  bool edit_snap_;

  const int16_t* waves_;

  DISALLOW_COPY_AND_ASSIGN(DrawEngine);
};

}  // namespace plaits

#endif  // PLAITS_DSP_ENGINE_DRAW_ENGINE_H_
