#pragma once
#include <stdint.h>

// Разбивка рендера по участкам в тактах, только в сборке стенда (ACID_PROFILE). Иначе макросы пустые.
// Ядро 0 пишет только CYM..LAYERS, ядро 1 - EVENTS..WAIT2: счётчики ядер не пересекаются.
enum {
    ACID_PROF_CYM,
    ACID_PROF_PERC,
    ACID_PROF_REVERB,
    ACID_PROF_SLOT1,
    ACID_PROF_LAYERS,
    ACID_PROF_EVENTS,
    ACID_PROF_SYNTH1,
    ACID_PROF_DRUMS,
    ACID_PROF_FX,
    ACID_PROF_PCM,
    ACID_PROF_WAIT1,
    ACID_PROF_WAIT2,
    ACID_PROF_FXMIX, // временная разбивка fx
    ACID_PROF_FXDELAY,
    ACID_PROF_FXRV,
    ACID_PROF_FXOTHER,
    ACID_PROF_FXSAT,
    ACID_PROF_N
};

#ifdef ACID_PROFILE
#include "esp_cpu.h"
extern uint32_t acid_prof[ACID_PROF_N];
#define ACID_PROF_T(t) uint32_t t = esp_cpu_get_cycle_count()
#define ACID_PROF_ADD(k, t)                                  \
    do {                                                     \
        uint32_t now_ = esp_cpu_get_cycle_count();           \
        acid_prof[k] += now_ - (t);                          \
        (t) = now_;                                          \
    } while (0)
// Участок от отметки a, без переноса самой отметки.
#define ACID_PROF_NOW() esp_cpu_get_cycle_count()
#define ACID_PROF_SPAN(k, a) (acid_prof[k] += esp_cpu_get_cycle_count() - (a))
#else
#define ACID_PROF_T(t) (void)0
#define ACID_PROF_ADD(k, t) (void)0
#define ACID_PROF_NOW() 0u
#define ACID_PROF_SPAN(k, a) (void)0
#endif
