#pragma once
#include "pl_console.h"
#include "acid_poly_va.h"
#include "acid_poly_ep.h"
#include "acid_drums.h"
#include "acid_kick.h"

// Отдельная линия задержки и четыре коротких линии ревербератора, 16 кГц.
typedef struct {
    float echo[3840], comb[4][800];
    acid_poly_va_t va;
    acid_poly_ep_t ep;
    acid_kick_t kick;
    acid_hat_t hat;
    acid_snare_t snare;
} acid_console_mem_t;
typedef struct {
    acid_console_mem_t *mem;
    int track, sample, step, fade, cursor;
    float music[16];
    int pos, index[4], warm, sub;
    uint32_t rng;
    uint8_t serial,event;
    float mix, phase, sweep, env, low, left, right, motor;
} acid_console_t;
void acid_console_init(acid_console_t *a,acid_console_mem_t *mem);
void acid_console_mix(acid_console_t *a,const pl_game_pad_t *p,const pl_game_sound_t *s,
                      float *l,float *r,int n);
