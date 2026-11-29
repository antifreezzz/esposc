#pragma once
#include <stdint.h>

#include "pl_proto.h"

// Своя форма модулятора MOD1..4 на панели: 128 точек, 128 - ноль. Те же формулы, что у acid_draw
// (тест сверяет обе стороны), чтобы пресет на панели и на синте звучал одинаково.

enum { PL_WAVE_SIN, PL_WAVE_TRI, PL_WAVE_SAW, PL_WAVE_SQR, PL_WAVE_PRESETS };

void pl_wave_init(uint8_t pt[PL_WAVE_SLOTS][PL_WAVE_POINTS]);
void pl_wave_preset(uint8_t pt[PL_WAVE_POINTS], int preset); // preset вне списка - SIN
void pl_wave_clear(uint8_t pt[PL_WAVE_POINTS]);
void pl_wave_smooth(uint8_t pt[PL_WAVE_POINTS]);
void pl_wave_normalize(uint8_t pt[PL_WAVE_POINTS]);
// Значение в фазе 0..1, -1..1.
float pl_wave_value(const uint8_t pt[PL_WAVE_POINTS], float phase);
