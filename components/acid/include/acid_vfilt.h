#pragma once

#include "acid_env.h"
#include "acid_filter.h"
#include "acid_noise.h"

// Режим общего фильтра голоса: выбирается раз на кусок, не внутри сэмпла.
enum {
    ACID_VFILT_BYPASS = 0,
    ACID_VFILT_303,
    ACID_VFILT_SVF_LP,
    ACID_VFILT_SVF_BP,
    ACID_VFILT_SVF_HP,
};

// Общий фильтр и огибающая голоса: 303 ladder + экспоненциальный спад или TPT SVF (LP/BP/HP).
typedef struct {
    int mode;
    acid_ladder_t ladder;
    acid_ladder_coefs_t ladder_c;
    acid_svf_t svf;
    acid_decay_t decay;
    acid_amp_t amp;
} acid_vfilt_t;

// Инлайн-обёртки примитивов: 303 и PETRI в acid_synth.c идут через них без смены арифметики.
static inline void acid_vfilt_ladder_reset(acid_ladder_t *f)
{
    acid_ladder_reset(f);
}

static inline float acid_vfilt_ladder_coef(float cutoff_hz, float sr)
{
    return acid_ladder_coef(cutoff_hz, sr);
}

static inline void acid_vfilt_ladder_prep(acid_ladder_coefs_t *c, float g, float res)
{
    acid_ladder_prep(c, g, res);
}

static inline float acid_vfilt_ladder_tick(acid_ladder_t *f, float in, const acid_ladder_coefs_t *c)
{
    return acid_ladder_tick(f, in, c);
}

static inline void acid_vfilt_decay_init(acid_decay_t *e, float decay_s, float sr)
{
    acid_decay_init(e, decay_s, sr);
}

static inline void acid_vfilt_decay_set(acid_decay_t *e, float decay_s, float sr)
{
    acid_decay_set(e, decay_s, sr);
}

static inline void acid_vfilt_decay_trigger(acid_decay_t *e, float level)
{
    acid_decay_trigger(e, level);
}

static inline float acid_vfilt_decay_next(acid_decay_t *e)
{
    return acid_decay_next(e);
}

static inline float acid_vfilt_decay_next2(acid_decay_t *e)
{
    return acid_decay_next2(e);
}

static inline void acid_vfilt_amp_init(acid_amp_t *e, float attack_s, float release_s, float sr)
{
    acid_amp_init(e, attack_s, release_s, sr);
}

static inline void acid_vfilt_amp_gate(acid_amp_t *e, int on)
{
    acid_amp_gate(e, on);
}

static inline float acid_vfilt_amp_next(acid_amp_t *e)
{
    return acid_amp_next(e);
}

static inline float acid_vfilt_amp_next2(acid_amp_t *e)
{
    return acid_amp_next2(e);
}

// Инициализация обёртки общим фильтром: состояние нулевое, режим задан.
static inline void acid_vfilt_init(acid_vfilt_t *vf, int mode)
{
    vf->mode = mode;
    acid_ladder_reset(&vf->ladder);
    vf->ladder_c = (acid_ladder_coefs_t){0};
    vf->svf = (acid_svf_t){0};
    vf->decay = (acid_decay_t){0};
    vf->amp = (acid_amp_t){0};
}

// Сброс состояния фильтра без потери коэффициентов: смена голоса/типа.
static inline void acid_vfilt_reset(acid_vfilt_t *vf)
{
    acid_ladder_reset(&vf->ladder);
    vf->svf.ic1 = 0.0f;
    vf->svf.ic2 = 0.0f;
    vf->decay.value = 0.0f;
    vf->amp.value = 0.0f;
}

// Коэффициенты 303 ladder и огибающей на управляющей частоте.
static inline void acid_vfilt_prep_303(acid_vfilt_t *vf, float g, float res)
{
    acid_ladder_prep(&vf->ladder_c, g, res);
}

static inline float acid_vfilt_tick_303(acid_vfilt_t *vf, float in)
{
    return acid_ladder_tick(&vf->ladder, in, &vf->ladder_c);
}

static inline float acid_vfilt_decay_tick(acid_vfilt_t *vf)
{
    return acid_decay_next(&vf->decay);
}

static inline float acid_vfilt_decay_tick2(acid_vfilt_t *vf)
{
    return acid_decay_next2(&vf->decay);
}

// g = tan(pi*fc/sr), cutoff ограничен [20, 0.45*sr]: считать на управляющей частоте.
// Без float-деления (acid_rcp): функцию зовут из рендера раз на CTRL_BLOCK.
static inline float acid_vfilt_svf_g(float cutoff_hz, float sr)
{
    float max_fc = 0.45f * sr;
    cutoff_hz = cutoff_hz < 20.0f ? 20.0f : (cutoff_hz > max_fc ? max_fc : cutoff_hz);
    return acid_tan_fine(3.14159265f * cutoff_hz * acid_rcp(sr));
}

static inline void acid_vfilt_prep_svf(acid_vfilt_t *vf, float g, float k)
{
    acid_svf_prep(&vf->svf, g, k);
}

// Тики TPT SVF без ветвлений по сэмплу: та же арифметика, что acid_svf_tick.
static inline float acid_vfilt_svf_tick_lp(acid_vfilt_t *vf, float in)
{
    acid_svf_t *f = &vf->svf;
    float a1 = f->a1, a2 = f->a2, a3 = f->a3;
    float v3 = in - f->ic2;
    float v1 = a1 * f->ic1 + a2 * v3;
    float v2 = f->ic2 + a2 * f->ic1 + a3 * v3;
    f->ic1 = 2.0f * v1 - f->ic1;
    f->ic2 = 2.0f * v2 - f->ic2;
    return v2;
}

static inline float acid_vfilt_svf_tick_bp(acid_vfilt_t *vf, float in)
{
    acid_svf_t *f = &vf->svf;
    float a1 = f->a1, a2 = f->a2, a3 = f->a3;
    float v3 = in - f->ic2;
    float v1 = a1 * f->ic1 + a2 * v3;
    float v2 = f->ic2 + a2 * f->ic1 + a3 * v3;
    f->ic1 = 2.0f * v1 - f->ic1;
    f->ic2 = 2.0f * v2 - f->ic2;
    return v1;
}

static inline float acid_vfilt_svf_tick_hp(acid_vfilt_t *vf, float in)
{
    acid_svf_t *f = &vf->svf;
    float a1 = f->a1, a2 = f->a2, a3 = f->a3;
    float k = f->k;
    float v3 = in - f->ic2;
    float v1 = a1 * f->ic1 + a2 * v3;
    float v2 = f->ic2 + a2 * f->ic1 + a3 * v3;
    f->ic1 = 2.0f * v1 - f->ic1;
    f->ic2 = 2.0f * v2 - f->ic2;
    return in - k * v1 - v2;
}

// Кусок на месте: режим разбирается один раз снаружи цикла. Байпас - нулевая работа.
static inline void acid_vfilt_run(acid_vfilt_t *vf, float *buf, int n)
{
    switch (vf->mode) {
    case ACID_VFILT_BYPASS:
        return;
    case ACID_VFILT_303:
        for (int i = 0; i < n; i++) {
            buf[i] = acid_vfilt_tick_303(vf, buf[i]);
        }
        break;
    case ACID_VFILT_SVF_LP:
        for (int i = 0; i < n; i++) {
            buf[i] = acid_vfilt_svf_tick_lp(vf, buf[i]);
        }
        break;
    case ACID_VFILT_SVF_BP:
        for (int i = 0; i < n; i++) {
            buf[i] = acid_vfilt_svf_tick_bp(vf, buf[i]);
        }
        break;
    case ACID_VFILT_SVF_HP:
        for (int i = 0; i < n; i++) {
            buf[i] = acid_vfilt_svf_tick_hp(vf, buf[i]);
        }
        break;
    default:
        break;
    }
}

// Затих ли ladder ниже порога (энергия < eps^2). Разобрать состояние голоса раз на кусок.
static inline float acid_vfilt_ladder_energy(const acid_ladder_t *f)
{
    float e = 0.0f;
    for (int i = 0; i < 4; i++) {
        e += f->s[i] * f->s[i];
    }
    return e;
}

static inline int acid_vfilt_ladder_quiet(const acid_ladder_t *f, float eps)
{
    return acid_vfilt_ladder_energy(f) < eps * eps;
}

// Энергия состояния фильтра и огибающей для сна голоса: звать раз на кусок, не на сэмпл.
static inline float acid_vfilt_state_energy(const acid_vfilt_t *vf)
{
    float e = vf->decay.value * vf->decay.value + vf->amp.value * vf->amp.value;
    if (vf->mode == ACID_VFILT_303) {
        for (int i = 0; i < 4; i++) {
            e += vf->ladder.s[i] * vf->ladder.s[i];
        }
    } else if (vf->mode != ACID_VFILT_BYPASS) {
        e += vf->svf.ic1 * vf->svf.ic1 + vf->svf.ic2 * vf->svf.ic2;
    }
    return e;
}

// Затих ли фильтр ниже порога (энергия < eps^2). У байпаса работы нет.
static inline int acid_vfilt_quiet(const acid_vfilt_t *vf, float eps)
{
    if (vf->mode == ACID_VFILT_BYPASS) {
        return 1;
    }
    return acid_vfilt_state_energy(vf) < eps * eps;
}
