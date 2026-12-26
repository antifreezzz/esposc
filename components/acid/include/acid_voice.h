#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "acid_engine.h"
#include "acid_synth.h"

// Звучащая высота: на лесенке pitch_log2 уже идёт ступенями;
// на полулесенке первую половину ступени держим, вторую едем к следующей.
static inline float acid_voice_pitch_out(const acid_voice_t *v)
{
    if (!v->gramp || v->gstep == 0.0f || !v->gliding || v->gphase <= 0.5f) {
        return v->pitch_log2;
    }
    float f = 2.0f * (v->gphase - 0.5f);
    float diff = v->target_log2 - v->pitch_log2;
    float step = fabsf(diff) <= v->gstep ? diff : (diff > 0.0f ? v->gstep : -v->gstep);
    return v->pitch_log2 + f * step;
}

// Частота, на которой считается слот: у слоя на половинной частоте вдвое ниже.
static inline float acid_voice_slot_sr(const acid_synth_t *s, const acid_voice_t *v)
{
    return v->half ? 0.5f * s->sr : s->sr;
}

// Слой звучит: тип не OFF, идёт уход в OFF или ждёт смены типа.
static inline int acid_voice_layer_on(const acid_voice_t *lv)
{
    return lv->type != ACID_TYPE_OFF || lv->fade != 0 || lv->switch_pending != 0;
}

// Высота ноты с учетом строя и тональности (только на событиях, не в рендере).
float acid_voice_note_log2(const acid_synth_t *s, const acid_voice_t *v, int note);
float acid_voice_note_hz(const acid_synth_t *s, const acid_voice_t *v, int note);
int acid_voice_slot_note(const acid_synth_t *s, const acid_voice_t *v, int note);

// Стек удерживаемых нот и отпускание.
void acid_voice_held_remove(acid_voice_t *v, int note);
void acid_voice_note_release(acid_synth_t *s, acid_voice_t *v, int note);

// Время голоса: отложенное отпускание короткой ноты.
void acid_voice_slot_tick(acid_synth_t *s, acid_voice_t *v);

// Сэмпл голоса (отложенное отпускание и смена типа идут по сэмплу).
float acid_voice_next(acid_synth_t *s, acid_voice_t *v, int gate);
// Куском: разбор типа раз на кусок, внутри без межфайловых вызовов на сэмпл.
void acid_voice_run(acid_synth_t *s, acid_voice_t *v, float *out, int n);
// Голос voice[k] поверх out: полная и половинная частота считаются кусками.
void acid_voice_voice_mix(acid_synth_t *s, int k, float *out, size_t n);
// Слой синта k (голос 2+k) поверх out.
void acid_voice_layer_mix(acid_synth_t *s, int k, float *out, size_t n);
