#include "acid_poly_va.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"
#include "acid_osc.h"

#define PVA_CTRL_BLOCK 16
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

static void pva_recalc_all(acid_poly_va_t *e)
{
    for (int i = 2; i <= 12; i++) {
        pva_recalc_param(e, i);
    }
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
        e->v[k].ctrl = 0; // частоты и коэффициенты пересчитать на новой частоте
    }
}

int acid_poly_va_active(const acid_poly_va_t *e)
{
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
            return;
        }
    }
    acid_poly_va_voice_t *v = pva_alloc(e);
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
        for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
            e->v[k].ctrl = 0;
        }
    }
}

static void pva_voice_ctrl(acid_poly_va_t *e, acid_poly_va_voice_t *v)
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
    float cutoff = e->cutoff_hz * acid_exp2_acc(e->fenv_oct * v->fenv);
    float max_fc = 0.45f * e->sr;
    if (cutoff < 20.0f) {
        cutoff = 20.0f;
    } else if (cutoff > max_fc) {
        cutoff = max_fc;
    }
    float g = acid_tan_fine(3.14159265f * cutoff * e->inv_sr);
    float k = e->res_k;
    float a1 = acid_rcp(1.0f + g * (g + k));
    v->g = g;
    v->k = k;
    v->a1 = a1;
    v->a2 = g * a1;
    v->a3 = g * v->a2;
    v->ctrl = PVA_CTRL_BLOCK;
}

static inline float pva_blep_saw(float t, float inc, float idt)
{
    float y = 2.0f * t - 1.0f - acid_osc_blep(t, inc, idt);
    return y;
}

static inline float pva_blep_pulse(float t, float inc, float idt, float pw)
{
    float y = t < pw ? 1.0f : -1.0f;
    y += acid_osc_blep(t, inc, idt);
    float t2 = t + (1.0f - pw);
    if (t2 >= 1.0f) {
        t2 -= 1.0f;
    }
    y -= acid_osc_blep(t2, inc, idt);
    return y - (2.0f * pw - 1.0f); // без постоянной составляющей
}

static inline float pva_osc(int mode, float t, float inc, float idt, float pw)
{
    if (mode == 0) {
        return pva_blep_saw(t, inc, idt);
    }
    if (mode == 1) {
        return pva_blep_pulse(t, inc, idt, pw);
    }
    return 1.0f - 4.0f * fabsf(t - 0.5f);
}

int acid_poly_va_render(acid_poly_va_t *e, float *out, int n)
{
    if (!e || !out || n <= 0) {
        if (out && n > 0) {
            memset(out, 0, (size_t)n * sizeof *out);
        }
        return 0;
    }
    if (!acid_poly_va_active(e)) {
        memset(out, 0, (size_t)n * sizeof *out);
        return 0;
    }
    int had = 0;
    for (int i = 0; i < n; i++) {
        float sum = 0.0f;
        int any = 0;
        for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
            acid_poly_va_voice_t *v = &e->v[k];
            if (!v->active) {
                continue;
            }
            if (v->ctrl <= 0) {
                pva_voice_ctrl(e, v);
                v->wave_mode = e->wave_mode;
            }
            v->ctrl--;
            if (v->gate) {
                if (v->stage == 0) {
                    v->amp += e->att_rate;
                    if (v->amp >= 1.0f) {
                        v->amp = 1.0f;
                        v->stage = 1;
                    }
                } else {
                    v->amp = e->sus + (v->amp - e->sus) * e->dec_coef;
                    if (v->stage == 1 && fabsf(v->amp - e->sus) < PVA_SUS_EPS) {
                        v->stage = 2;
                    }
                }
            } else {
                v->amp *= e->rel_coef;
                if (v->amp < 1e-5f) {
                    v->amp = 0.0f;
                    v->active = 0;
                    v->note = -1;
                    v->gate = 0;
                    v->stage = 3;
                    continue;
                }
            }
            v->fenv *= e->fdec_coef;
            float t1 = v->phase1, t2 = v->phase2, t3 = v->phase3;
            v->phase1 = t1 + v->inc1;
            if (v->phase1 >= 1.0f) {
                v->phase1 -= 1.0f;
            }
            v->phase2 = t2 + v->inc2;
            if (v->phase2 >= 1.0f) {
                v->phase2 -= 1.0f;
            }
            v->phase3 = t3 + v->inc3;
            if (v->phase3 >= 1.0f) {
                v->phase3 -= 1.0f;
            }
            float o1 = pva_osc(v->wave_mode, t1, v->inc1, v->idt1, e->pw);
            float o2 = pva_osc(v->wave_mode, t2, v->inc2, v->idt2, e->pw);
            float o3 = 1.0f - 4.0f * fabsf(t3 - 0.5f); // саб треугольник: меньше алиасинга
            float in = (o1 + 0.55f * o2 + 0.35f * o3) * 0.58f;
            float v3 = in - v->ic2;
            float vv1 = v->a1 * v->ic1 + v->a2 * v3;
            float vv2 = v->ic2 + v->a2 * v->ic1 + v->a3 * v3;
            v->ic1 = 2.0f * vv1 - v->ic1;
            v->ic2 = 2.0f * vv2 - v->ic2;
            sum += vv2 * v->amp * v->vel * v->accent * 0.5f;
            any |= v->active;
        }
        out[i] = sum;
        had |= any;
        if (!any) {
            if (i + 1 < n) {
                memset(out + i + 1, 0, (size_t)(n - i - 1) * sizeof *out);
            }
            return had;
        }
    }
    return had;
}
