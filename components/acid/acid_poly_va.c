#include "acid_poly_va.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"
#include "acid_osc.h"

#define PVA_SUS_EPS 1e-4f

static const uint8_t PVA_DEFAULT[16] = {0, 0, 64, 64, 64, 64, 64, 67, 64, 64, 64, 64, 64, 0, 64, 0};

static float pva_time(float s)
{
    return s < 0.001f ? 0.001f : s;
}

// Коэффициент экспоненциального спада за сэмпл: 2^(-1/(ln2 * tau * sr)).
static float pva_decay_coef(float tau_s, float sr)
{
    tau_s = pva_time(tau_s);
    return acid_exp2_acc(-1.44269504f * acid_rcp(tau_s * sr));
}

static void pva_recalc_param(acid_poly_va_t *e, int id)
{
    int v = e->raw[id];
    float x = (float)v * (1.0f / 127.0f);
    switch (id) {
    case ACID_PVA_WAVE:
        e->wave_mode = v < 43 ? 0 : v < 86 ? 1 : 2;
        break;
    case ACID_PVA_PW_DET:
        e->pw = 0.5f - 0.42f * x; // 0.5 .. 0.08
        e->detune = acid_exp2_acc(((float)v - 64.0f) * (1.0f / 64.0f) * 0.025f); // +/- ~31 цент
        break;
    case ACID_PVA_CUTOFF:
        e->cutoff_hz = 60.0f * acid_exp2_acc(x * 7.5f); // 60 Гц .. ~10.8 кГц
        break;
    case ACID_PVA_RESO: {
        float q = 0.6f * acid_exp2_acc(x * 3.7f); // 0.6 .. 7.8
        e->res_k = acid_rcp(q);
        break;
    }
    case ACID_PVA_FENV: e->fenv_oct = x * 5.0f; break;
    case ACID_PVA_FDEC: e->fdec_coef = pva_decay_coef(0.02f * acid_exp2_acc(x * 7.0f), e->sr); break;
    case ACID_PVA_ATK: {
        float s = pva_time(0.002f * acid_exp2_acc(x * 6.0f));
        e->att_rate = acid_rcp(s * e->sr);
        if (e->att_rate > 1.0f) {
            e->att_rate = 1.0f;
        }
        break;
    }
    case ACID_PVA_DEC: e->dec_coef = pva_decay_coef(0.01f * acid_exp2_acc(x * 7.5f), e->sr); break;
    case ACID_PVA_SUS: e->sus = x; break;
    case ACID_PVA_REL: e->rel_coef = pva_decay_coef(0.01f * acid_exp2_acc(x * 7.0f), e->sr); break;
    default: break; // TRANS хранит синт
    }
}

// Кеш SVF на fenv = 0: base-коэффициенты не зависят от огибающей фильтра.
static void pva_recalc_base(acid_poly_va_t *e)
{
    float cutoff = e->cutoff_hz;
    float max_fc = 0.45f * e->sr;
    if (cutoff < 20.0f) {
        cutoff = 20.0f;
    } else if (cutoff > max_fc) {
        cutoff = max_fc;
    }
    float g = acid_tan_fine(3.14159265f * cutoff * e->inv_sr);
    float k = e->res_k;
    float a1 = acid_rcp(1.0f + g * (g + k));
    e->base_a1 = a1;
    e->base_a2 = g * a1;
    e->base_a3 = g * e->base_a2;
}

static void pva_recalc_all(acid_poly_va_t *e)
{
    for (int i = 2; i <= 12; i++) {
        pva_recalc_param(e, i);
    }
    pva_recalc_base(e);
}

// Приращения и idt кешируются на контрольных событиях, не в рендере.
static void pva_voice_pitch(acid_poly_va_t *e, acid_poly_va_voice_t *v)
{
    float base = v->hz * e->inv_sr;
    if (base < 1e-7f) {
        base = 1e-7f;
    } else if (base > 0.45f) {
        base = 0.45f;
    }
    v->inc1 = base;
    v->inc2 = base * e->detune;
    if (v->inc2 > 0.45f) {
        v->inc2 = 0.45f;
    }
    v->inc3 = base * 0.5f;
    v->idt1 = acid_rcp(v->inc1);
    v->idt2 = acid_rcp(v->inc2);
    v->idt3 = acid_rcp(v->inc3);
}

void acid_poly_va_init(acid_poly_va_t *e, float sr)
{
    memset(e, 0, sizeof *e);
    e->sr = sr > 0.0f ? sr : 48000.0f;
    e->inv_sr = acid_rcp(e->sr);
    memcpy(e->raw, PVA_DEFAULT, sizeof e->raw);
    pva_recalc_all(e);
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        e->v[k].note = -1;
    }
}

void acid_poly_va_reset(acid_poly_va_t *e)
{
    e->tail = (acid_poly_tail_t){0};
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        v->note = -1;
        v->gate = 0;
        v->stage = 3;
        v->active = 0;
        v->amp = 0.0f;
        v->fenv = 0.0f;
        v->ic1 = v->ic2 = 0.0f;
        v->phase1 = v->phase2 = v->phase3 = 0.0f;
        v->ctrl = 0;
    }
}

void acid_poly_va_set_rate(acid_poly_va_t *e, float sr)
{
    if (sr <= 0.0f) {
        sr = 48000.0f;
    }
    e->sr = sr;
    e->inv_sr = acid_rcp(sr);
    pva_recalc_all(e);
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (v->active) {
            pva_voice_pitch(e, v);
        }
        v->ctrl = 0; // частоты и коэффициенты пересчитать на новой частоте
    }
}

int acid_poly_va_active(const acid_poly_va_t *e)
{
    if (e->tail.left) return 1;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        if (e->v[k].active) {
            return 1;
        }
    }
    return 0;
}

int acid_poly_va_voices_active(const acid_poly_va_t *e)
{
    int n = 0;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        n += e->v[k].active != 0;
    }
    return n;
}

static acid_poly_va_voice_t *pva_alloc(acid_poly_va_t *e)
{
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        if (!e->v[k].active) {
            return &e->v[k];
        }
    }
    // 1) отпущенный голос с наименьшей огибающей; 2) самый старый удерживаемый.
    acid_poly_va_voice_t *best = NULL;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (v->gate == 0 && (best == NULL || v->amp < best->amp)) {
            best = v;
        }
    }
    if (best) {
        return best;
    }
    best = &e->v[0];
    for (int k = 1; k < ACID_POLY_VA_VOICES; k++) {
        if (e->v[k].age < best->age) {
            best = &e->v[k];
        }
    }
    return best;
}

void acid_poly_va_note_on(acid_poly_va_t *e, int note, float hz, float vel, int accent)
{
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        if (e->v[k].active && e->v[k].note == note && e->v[k].gate) {
            // Та же нота повторно: перезапускаем атаку на этом же голосе.
            acid_poly_va_voice_t *v = &e->v[k];
            v->stage = 0;
            v->fenv = 1.0f;
            v->age = ++e->age;
            v->vel = vel < 0.0f ? 0.0f : vel > 1.0f ? 1.0f : vel;
            v->accent = accent ? 1.35f : 1.0f;
            v->hz = hz;
            v->ctrl = 0;
            pva_voice_pitch(e, v);
            v->wave_mode = e->wave_mode;
            return;
        }
    }
    acid_poly_va_voice_t *v = pva_alloc(e);
    if (v->active) acid_poly_tail_add(&e->tail, v->last, e->sr);
    v->last = 0.0f;
    v->age = ++e->age;
    v->note = note;
    v->gate = 1;
    v->stage = 0;
    v->active = 1;
    v->hz = hz;
    v->vel = vel < 0.0f ? 0.0f : vel > 1.0f ? 1.0f : vel;
    v->accent = accent ? 1.35f : 1.0f;
    v->phase1 = 0.0f;
    v->phase2 = 0.37f;
    v->phase3 = 0.0f;
    v->amp = 0.0f;
    v->fenv = 1.0f;
    v->ic1 = v->ic2 = 0.0f;
    v->ctrl = 0;
    v->wave_mode = e->wave_mode;
    pva_voice_pitch(e, v);
}

void acid_poly_va_note_off(acid_poly_va_t *e, int note)
{
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (v->active && v->note == note && v->gate) {
            v->gate = 0;
            v->stage = 3;
        }
    }
}

void acid_poly_va_notes_off(acid_poly_va_t *e)
{
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (v->active && v->gate) {
            v->gate = 0;
            v->stage = 3;
        }
    }
}

void acid_poly_va_retune(acid_poly_va_t *e, int note, float hz)
{
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (v->active && v->gate && v->note == note) {
            v->hz = hz;
            pva_voice_pitch(e, v);
            v->ctrl = 0;
        }
    }
}

void acid_poly_va_set_param(acid_poly_va_t *e, int param_id, uint8_t raw_val)
{
    if (param_id < 0 || param_id >= 16 || raw_val > 127) {
        return;
    }
    e->raw[param_id] = raw_val;
    if (param_id >= 2 && param_id <= 12) {
        pva_recalc_param(e, param_id);
        if (param_id == ACID_PVA_CUTOFF || param_id == ACID_PVA_RESO) {
            pva_recalc_base(e);
        }
        for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
            acid_poly_va_voice_t *v = &e->v[k];
            v->ctrl = 0;
            if (param_id == ACID_PVA_PW_DET) {
                pva_voice_pitch(e, v);
            } else if (param_id == ACID_PVA_WAVE) {
                v->wave_mode = e->wave_mode;
            }
        }
    }
}

// PolyBLEP с весом осциллятора: умножение на вес только в редкой ненулевой поправке.
static inline float pva_blep_w(float t, float inc, float idt, float w)
{
    if (t < inc) {
        t *= idt;
        return w * (t + t - t * t - 1.0f);
    }
    if (t > 1.0f - inc) {
        t = (t - 1.0f) * idt;
        return w * (t * t + t + t + 1.0f);
    }
    return 0.0f;
}

static inline float pva_blep_saw_w(float t, float inc, float idt, float wa, float wb, float w)
{
    return wa * t + wb - pva_blep_w(t, inc, idt, w);
}

static inline float pva_blep_pulse_w(float t, float inc, float idt, float pw, float pwt, float pwb, float w)
{
    float d = t - pw;
    float y;
    if (d < 0.0f) {
        y = pwt;
        d += 1.0f;
    } else {
        y = pwb;
    }
    y += pva_blep_w(t, inc, idt, w);
    y -= pva_blep_w(d, inc, idt, w);
    return y;
}

// base^n раз за кусок: огибающая фильтра обновляется после цикла по сэмплам.
static inline float pva_pow(float base, int n)
{
    float r = 1.0f;
    while (n > 0) {
        if (n & 1) {
            r *= base;
        }
        base *= base;
        n >>= 1;
    }
    return r;
}

#define PVA_RENDER_VOICE(OSC1, OSC2)                                                                          \
    do {                                                                                                      \
        for (int i = 0; i < n; i++) {                                                                         \
            if (gate) {                                                                                       \
                if (stage == 0) {                                                                             \
                    amp += att_rate;                                                                          \
                    if (amp >= 1.0f) {                                                                        \
                        amp = 1.0f;                                                                           \
                        stage = 1;                                                                            \
                    }                                                                                         \
                } else {                                                                                      \
                    amp = sus + (amp - sus) * dec_coef;                                                        \
                }                                                                                             \
            } else {                                                                                          \
                amp *= rel_coef;                                                                              \
                if (amp < 1e-5f) {                                                                            \
                    amp = 0.0f;                                                                               \
                    active = 0;                                                                               \
                    note = -1;                                                                                \
                    gate = 0;                                                                                 \
                    stage = 3;                                                                                \
                    produced = i;                                                                             \
                    break;                                                                                    \
                }                                                                                             \
            }                                                                                                 \
            float o1 = (OSC1);                                                                                \
            float o2 = (OSC2);                                                                                \
            float in = o1 + o2 + (0.35f - 1.4f * fabsf(t3 - 0.5f));                                           \
            float v3 = in - ic2;                                                                              \
            float vv1 = a1 * ic1 + a2 * v3;                                                                   \
            float vv2 = ic2 + a2 * ic1 + a3 * v3;                                                             \
            ic1 = 2.0f * vv1 - ic1;                                                                           \
            ic2 = 2.0f * vv2 - ic2;                                                                           \
            out[i] += vv2 * amp * gain;                                                                       \
            t1 += inc1;                                                                                       \
            if (t1 >= 1.0f) {                                                                                 \
                t1 -= 1.0f;                                                                                   \
            }                                                                                                 \
            t2 += inc2;                                                                                       \
            if (t2 >= 1.0f) {                                                                                 \
                t2 -= 1.0f;                                                                                   \
            }                                                                                                 \
            t3 += inc3;                                                                                       \
            if (t3 >= 1.0f) {                                                                                 \
                t3 -= 1.0f;                                                                                   \
            }                                                                                                 \
        }                                                                                                     \
    } while (0)

int acid_poly_va_render(acid_poly_va_t *e, float *out, int n)
{
    if (!e || !out || n <= 0) {
        if (out && n > 0) {
            memset(out, 0, (size_t)n * sizeof *out);
        }
        return 0;
    }
    memset(out, 0, (size_t)n * sizeof *out);
    int had = e->tail.left > 0;
    const float pw = e->pw;
    const float poff = 1.0f - pw;
    const float pwt = 2.0f * poff;
    const float pwb = -2.0f * pw;
    const float pwt2 = 0.55f * pwt;
    const float pwb2 = 0.55f * pwb;
    const float sus = e->sus;
    const float att_rate = e->att_rate;
    const float dec_coef = e->dec_coef;
    const float rel_coef = e->rel_coef;
    const float fdec_coef = e->fdec_coef;
    const float fenv_oct = e->fenv_oct;
    const float cutoff_hz = e->cutoff_hz;
    const float inv_sr = e->inv_sr;
    const float max_fc = 0.45f * e->sr;
    const float pi_inv_sr = 3.14159265f * inv_sr;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        acid_poly_va_voice_t *v = &e->v[k];
        if (!v->active) {
            continue;
        }
        // Коэффициенты фильтра обновляются раз на кусок (n <= 32), не каждые 16 сэмплов.
        float a1, a2, a3;
        if (fenv_oct == 0.0f || v->fenv < 1e-4f) {
            a1 = e->base_a1;
            a2 = e->base_a2;
            a3 = e->base_a3;
        } else {
            float cutoff = cutoff_hz * acid_exp2_acc(fenv_oct * v->fenv);
            if (cutoff < 20.0f) {
                cutoff = 20.0f;
            } else if (cutoff > max_fc) {
                cutoff = max_fc;
            }
            float g = acid_tan_fine(pi_inv_sr * cutoff);
            float kk = e->res_k;
            a1 = acid_rcp(1.0f + g * (g + kk));
            a2 = g * a1;
            a3 = g * a2;
        }
        float t1 = v->phase1, t2 = v->phase2, t3 = v->phase3;
        const float inc1 = v->inc1, inc2 = v->inc2, inc3 = v->inc3;
        const float idt1 = v->idt1, idt2 = v->idt2;
        float amp = v->amp, ic1 = v->ic1, ic2 = v->ic2;
        float gain = v->vel * v->accent * 0.29f; // 0.5 * 0.58: 0.58 внесён в усиление фильтра
        int gate = v->gate, stage = v->stage, note = v->note, active = v->active;
        float previous_sum = out[n - 1];
        int produced = n;
        had = 1;
        switch (v->wave_mode) {
        case 0:
            PVA_RENDER_VOICE(pva_blep_saw_w(t1, inc1, idt1, 2.0f, -1.0f, 1.0f),
                             pva_blep_saw_w(t2, inc2, idt2, 1.1f, -0.55f, 0.55f));
            break;
        case 1:
            PVA_RENDER_VOICE(pva_blep_pulse_w(t1, inc1, idt1, pw, pwt, pwb, 1.0f),
                             pva_blep_pulse_w(t2, inc2, idt2, pw, pwt2, pwb2, 0.55f));
            break;
        default:
            PVA_RENDER_VOICE(1.0f - 4.0f * fabsf(t1 - 0.5f), 0.55f - 2.2f * fabsf(t2 - 0.5f));
            break;
        }
        if (stage == 1 && active && fabsf(amp - sus) < PVA_SUS_EPS) {
            stage = 2;
        }
        v->fenv = v->fenv * pva_pow(fdec_coef, produced);
        v->phase1 = t1;
        v->phase2 = t2;
        v->phase3 = t3;
        v->amp = amp;
        v->ic1 = ic1;
        v->ic2 = ic2;
        v->a1 = a1;
        v->a2 = a2;
        v->a3 = a3;
        v->active = active;
        v->gate = gate;
        v->stage = stage;
        v->note = note;
        v->last = out[n - 1] - previous_sum;
    }
    acid_poly_tail_mix(&e->tail, out, n);
    return had;
}
