#include "acid_poly_ep.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"
#include "acid_osc.h"

#define EPE_CTRL_BLOCK 16

// Таблица синуса 256 точек (int16, диапазон -32767..32767), линейная интерполяция без libm.
static const int16_t SINE256[256] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767, 32757, 32728, 32678, 32609, 32521, 32412, 32285, 32137, 31971, 31785, 31580, 31356, 31113, 30852, 30571,
    30273, 29956, 29621, 29268, 28898, 28510, 28105, 27683, 27245, 26790, 26319, 25832, 25329, 24811, 24279, 23731,
    23170, 22594, 22005, 21403, 20787, 20159, 19519, 18868, 18204, 17530, 16846, 16151, 15446, 14732, 14010, 13279,
    12539, 11793, 11039, 10278, 9512, 8739, 7962, 7179, 6393, 5602, 4808, 4011, 3212, 2410, 1608, 804,
    0, -804, -1608, -2410, -3212, -4011, -4808, -5602, -6393, -7179, -7962, -8739, -9512, -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530, -18204, -18868, -19519, -20159, -20787, -21403, -22005, -22594,
    -23170, -23731, -24279, -24811, -25329, -25832, -26319, -26790, -27245, -27683, -28105, -28510, -28898, -29268, -29621, -29956,
    -30273, -30571, -30852, -31113, -31356, -31580, -31785, -31971, -32137, -32285, -32412, -32521, -32609, -32678, -32728, -32757,
    -32767, -32757, -32728, -32678, -32609, -32521, -32412, -32285, -32137, -31971, -31785, -31580, -31356, -31113, -30852, -30571,
    -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683, -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731,
    -23170, -22594, -22005, -21403, -20787, -20159, -19519, -18868, -18204, -17530, -16846, -16151, -15446, -14732, -14010, -13279,
    -12539, -11793, -11039, -10278, -9512, -8739, -7962, -7179, -6393, -5602, -4808, -4011, -3212, -2410, -1608, -804,
};

static const uint8_t EP_DEFAULT[16] = {0, 0, 64, 64, 64, 67, 64, 64, 64, 64, 64, 64, 64, 0, 64, 0};

static inline float ep_sin(float phase)
{
    // phase - любое значение в циклах; берём дробную часть и линейно интерполируем таблицу.
    float f = phase * 256.0f;
    int ip = (int)f;
    float fr = f - (float)ip;
    if (fr < 0.0f) {
        fr += 1.0f;
        ip -= 1;
    }
    ip &= 255;
    int iq = (ip + 1) & 255;
    return ((float)SINE256[ip] + (float)(SINE256[iq] - SINE256[ip]) * fr) * (1.0f / 32768.0f);
}

static float ep_decay_coef(float tau_s, float sr)
{
    if (tau_s < 0.001f) {
        tau_s = 0.001f;
    }
    return acid_exp2_acc(-1.44269504f * acid_rcp(tau_s * sr));
}

static void ep_recalc_param(acid_poly_ep_t *e, int id)
{
    int v = e->raw[id];
    float x = (float)v * (1.0f / 127.0f);
    switch (id) {
    case ACID_PEP_CHAR: e->char_norm = x; break;
    case ACID_PEP_TINE: e->tine_norm = x; break;
    case ACID_PEP_BARK:
        e->bark_norm = x;
        e->bark_coef = ep_decay_coef(0.008f + 0.02f * x, e->sr);
        break;
    case ACID_PEP_BELL: e->bell_coef = ep_decay_coef(0.02f * acid_exp2_acc(x * 5.0f), e->sr); break;
    case ACID_PEP_DECAY: e->decay_coef = ep_decay_coef(0.10f * acid_exp2_acc(x * 5.3f), e->sr); break;
    case ACID_PEP_REL: e->rel_coef = ep_decay_coef(0.02f * acid_exp2_acc(x * 6.0f), e->sr); break;
    case ACID_PEP_TREM_R: e->trem_inc = (0.2f * acid_exp2_acc(x * 5.9f)) * e->inv_sr; break; // 0.2 .. 12 Гц
    case ACID_PEP_TREM_D: e->trem_depth = x * 0.8f; break;
    case ACID_PEP_BRIGHT: e->tilt = ((float)v - 64.0f) * (1.0f / 63.0f); break;
    case ACID_PEP_DETUNE: e->detune = acid_exp2_acc(((float)v - 64.0f) * (1.0f / 64.0f) * 0.022f); break;
    default: break; // TRANS хранит синт
    }
}

static void ep_recalc_all(acid_poly_ep_t *e)
{
    for (int i = 2; i <= 12; i++) {
        ep_recalc_param(e, i);
    }
    // Одно-полюсный tilt EQ: около 1.2 кГц, коэффициент зависит от частоты сэмплирования.
    e->tilt_coef = 1.0f - acid_exp2_acc(-9.0647f * 1200.0f * e->inv_sr);
}

void acid_poly_ep_init(acid_poly_ep_t *e, float sr)
{
    memset(e, 0, sizeof *e);
    e->sr = sr > 0.0f ? sr : 48000.0f;
    e->inv_sr = acid_rcp(e->sr);
    memcpy(e->raw, EP_DEFAULT, sizeof e->raw);
    ep_recalc_all(e);
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        e->v[k].note = -1;
    }
}

void acid_poly_ep_reset(acid_poly_ep_t *e)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        v->note = -1;
        v->gate = 0;
        v->stage = 3;
        v->active = 0;
        v->amp = 0.0f;
        v->tine_env = 0.0f;
        v->bark_env = 0.0f;
        v->phase1 = v->phase2 = v->mod_phase = 0.0f;
        v->lp = 0.0f;
    }
}

void acid_poly_ep_set_rate(acid_poly_ep_t *e, float sr)
{
    if (sr <= 0.0f) {
        sr = 48000.0f;
    }
    e->sr = sr;
    e->inv_sr = acid_rcp(sr);
    ep_recalc_all(e);
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        e->v[k].ctrl = 0;
    }
}

int acid_poly_ep_active(const acid_poly_ep_t *e)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        if (e->v[k].active) {
            return 1;
        }
    }
    return 0;
}

int acid_poly_ep_voices_active(const acid_poly_ep_t *e)
{
    int n = 0;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        n += e->v[k].active != 0;
    }
    return n;
}

static acid_poly_ep_voice_t *ep_alloc(acid_poly_ep_t *e)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        if (!e->v[k].active) {
            return &e->v[k];
        }
    }
    acid_poly_ep_voice_t *best = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        if (v->gate == 0 && (best == NULL || v->amp < best->amp)) {
            best = v;
        }
    }
    if (best) {
        return best;
    }
    best = &e->v[0];
    for (int k = 1; k < ACID_POLY_EP_VOICES; k++) {
        if (e->v[k].age < best->age) {
            best = &e->v[k];
        }
    }
    return best;
}

static void ep_voice_pitch(acid_poly_ep_t *e, acid_poly_ep_voice_t *v, int note)
{
    // Кейтрекинг индекса FM: на верхних нотах звон тише, иначе 14:1 уходит за Найквист.
    float t = ((float)note - 48.0f) * (1.0f / 48.0f);
    if (t < 0.0f) {
        t = 0.0f;
    } else if (t > 1.0f) {
        t = 1.0f;
    }
    v->keytrack = 1.0f - 0.75f * t;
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
    v->incm = base * 14.0f;
    if (v->incm > 0.45f) {
        v->incm = 0.45f;
    }
}

void acid_poly_ep_note_on(acid_poly_ep_t *e, int note, float hz, float vel, int accent)
{
    acid_poly_ep_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        if (e->v[k].active && e->v[k].note == note && e->v[k].gate) {
            v = &e->v[k];
            break;
        }
    }
    int reuse = v != NULL;
    if (!v) {
        v = ep_alloc(e);
    }
    if (vel < 0.0f) vel = 0.0f;
    if (vel > 1.0f) vel = 1.0f;
    v->age = ++e->age;
    v->note = note;
    v->gate = 1;
    v->stage = 0;
    v->active = 1;
    v->hz = hz;
    v->vel = vel;
    v->accent = accent ? 1.2f : 1.0f;
    if (!reuse) {
        v->phase1 = 0.0f;
        v->phase2 = 0.31f;
        v->mod_phase = 0.0f;
        v->lp = 0.0f;
    }
    v->amp = 0.0f;
    v->tine_env = 1.0f;
    v->bark_env = 1.0f;
    v->ctrl = 0;
    ep_voice_pitch(e, v, note);
    // Индекс FM с кейтрекингом, характером (Rhodes <-> DX), силой и щелчком tine/bark.
    float c = e->char_norm;
    float character = 0.25f + 0.85f * c;
    float tine = 0.12f + 1.55f * e->tine_norm;
    float vel_hard = 0.45f + 0.55f * vel + 0.5f * e->bark_norm * vel;
    v->fm_index = tine * character * vel_hard * v->keytrack;
    if (v->fm_index > 3.0f) {
        v->fm_index = 3.0f;
    }
}

void acid_poly_ep_note_off(acid_poly_ep_t *e, int note)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        if (v->active && v->note == note && v->gate) {
            v->gate = 0;
            v->stage = 3;
        }
    }
}

void acid_poly_ep_notes_off(acid_poly_ep_t *e)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        if (v->active && v->gate) {
            v->gate = 0;
            v->stage = 3;
        }
    }
}

void acid_poly_ep_retune(acid_poly_ep_t *e, int note, float hz)
{
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        if (v->active && v->gate && v->note == note) {
            v->hz = hz;
            v->ctrl = 0;
        }
    }
}

void acid_poly_ep_set_param(acid_poly_ep_t *e, int param_id, uint8_t raw_val)
{
    if (param_id < 0 || param_id >= 16 || raw_val > 127) {
        return;
    }
    e->raw[param_id] = raw_val;
    if (param_id >= 2 && param_id <= 12) {
        ep_recalc_param(e, param_id);
        for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
            e->v[k].ctrl = 0;
        }
    }
}

static void ep_voice_ctrl(acid_poly_ep_t *e, acid_poly_ep_voice_t *v)
{
    ep_voice_pitch(e, v, v->note);
    v->ctrl = EPE_CTRL_BLOCK;
}

int acid_poly_ep_render(acid_poly_ep_t *e, float *out, int n)
{
    if (!e || !out || n <= 0) {
        if (out && n > 0) {
            memset(out, 0, (size_t)n * sizeof *out);
        }
        return 0;
    }
    if (!acid_poly_ep_active(e)) {
        memset(out, 0, (size_t)n * sizeof *out);
        return 0;
    }
    int had = 0;
    float att_rate = acid_rcp(0.002f * e->sr);
    if (att_rate > 1.0f) {
        att_rate = 1.0f;
    }
    for (int i = 0; i < n; i++) {
        float sum = 0.0f;
        int any = 0;
        e->trem_phase += e->trem_inc;
        if (e->trem_phase >= 1.0f) {
            e->trem_phase -= 1.0f;
        }
        float trem = 1.0f - e->trem_depth * (0.5f - 0.5f * ep_sin(e->trem_phase));
        for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
            acid_poly_ep_voice_t *v = &e->v[k];
            if (!v->active) {
                continue;
            }
            if (v->ctrl <= 0) {
                ep_voice_ctrl(e, v);
            }
            v->ctrl--;
            if (v->gate) {
                if (v->stage == 0) {
                    v->amp += att_rate;
                    if (v->amp >= 1.0f) {
                        v->amp = 1.0f;
                        v->stage = 1;
                    }
                } else {
                    v->amp *= e->decay_coef;
                }
            } else {
                v->amp *= e->rel_coef;
            }
            if (v->amp < 1e-5f) {
                v->amp = 0.0f;
                v->active = 0;
                v->note = -1;
                v->gate = 0;
                v->stage = 3;
                continue;
            }
            v->tine_env *= e->bell_coef;
            v->bark_env *= e->bark_coef;
            if (v->tine_env < 1e-5f) {
                v->tine_env = 0.0f;
            }
            if (v->bark_env < 1e-5f) {
                v->bark_env = 0.0f;
            }
            float t1 = v->phase1, t2 = v->phase2, tm = v->mod_phase;
            v->phase1 = t1 + v->inc1;
            if (v->phase1 >= 1.0f) v->phase1 -= 1.0f;
            v->phase2 = t2 + v->inc2;
            if (v->phase2 >= 1.0f) v->phase2 -= 1.0f;
            v->mod_phase = tm + v->incm;
            if (v->mod_phase >= 1.0f) v->mod_phase -= 1.0f;
            float mod = ep_sin(tm);
            float fm = v->fm_index * (0.30f + 0.70f * v->tine_env);
            float c1 = ep_sin(t1 + fm * mod);
            float c2 = ep_sin(t2 + fm * mod * 0.82f);
            float body = 0.72f * c1 + 0.28f * c2;
            // Bark: короткий верхний щелчок атаки от силы удара.
            float bark = ep_sin(t1 * 2.0f) * (e->bark_norm * v->bark_env * v->vel * 0.45f);
            float y = body + bark;
            // Tilt EQ: количество верха по ручке BRIGHT.
            v->lp += e->tilt_coef * (y - v->lp);
            float hp = y - v->lp;
            y = v->lp + (1.0f + e->tilt) * hp;
            sum += y * v->amp * v->vel * v->accent * trem * 0.5f;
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
