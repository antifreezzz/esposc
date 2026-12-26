#pragma once
#include "acid_filter.h"
#include "acid_noise.h"
#include "pl_shape.h"

// У лестницы с взаимной нагрузкой каскадов четыре состояния TPT.
// Диагональ (2,2,2,1) и соседние связи -1. Исключение справа налево.
typedef struct {
    float z[4], r[4], b[4], feedback, inv, input;
} acid_diode_t;

typedef struct {
    uint8_t raw[16];
    int mode;
    float fine, env, attack, duty, cutoff, resonance, saturation, wet;
    int tail;
    acid_svf_t svf;
    float ic1b, ic2b;
    acid_ladder_t ladder;
    acid_ladder_coefs_t lc;
    acid_diode_t diode;
} acid_shape_t;

void acid_shape_init(acid_shape_t *f);
void acid_shape_reset(acid_shape_t *f);
void acid_shape_prepare(acid_shape_t *f, float hz, float res, float sr, float pitch, int n);
void acid_shape_post(acid_shape_t *f, float *out, int n, float sr, float pitch, int accent);
float acid_shape_tick(acid_shape_t *f, float x);
int acid_shape_quiet(const acid_shape_t *f);
