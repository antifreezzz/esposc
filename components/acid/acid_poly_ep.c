#include "acid_poly_ep.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"
#include "acid_osc.h"

static void ep_voice_pitch(acid_poly_ep_t *e, acid_poly_ep_voice_t *v, int note);

// Таблица синуса 256+1 точек в готовом float (последняя = первой для интерполяции без маски iq).
static const float SINE256[257] = {
    0.0f, 0.0245361328f, 0.0490722656f, 0.0735473633f, 0.0980224609f, 0.122406006f, 0.146728516f, 0.170959473f,
    0.195098877f, 0.219085693f, 0.242980957f, 0.266693115f, 0.290283203f, 0.313659668f, 0.336883545f, 0.359893799f,
    0.382659912f, 0.40524292f, 0.42755127f, 0.449584961f, 0.471374512f, 0.492889404f, 0.514099121f, 0.534973145f,
    0.555541992f, 0.575805664f, 0.595672607f, 0.615203857f, 0.634368896f, 0.653167725f, 0.671539307f, 0.68951416f,
    0.707092285f, 0.724212646f, 0.740936279f, 0.757171631f, 0.772979736f, 0.788330078f, 0.803192139f, 0.817565918f,
    0.831451416f, 0.844818115f, 0.857696533f, 0.870056152f, 0.881896973f, 0.893188477f, 0.903961182f, 0.91418457f,
    0.923858643f, 0.932952881f, 0.94152832f, 0.949493408f, 0.95690918f, 0.963745117f, 0.970001221f, 0.97567749f,
    0.980743408f, 0.98526001f, 0.989135742f, 0.992462158f, 0.995147705f, 0.997253418f, 0.998779297f, 0.999664307f,
    0.999969482f, 0.999664307f, 0.998779297f, 0.997253418f, 0.995147705f, 0.992462158f, 0.989135742f, 0.98526001f,
    0.980743408f, 0.97567749f, 0.970001221f, 0.963745117f, 0.95690918f, 0.949493408f, 0.94152832f, 0.932952881f,
    0.923858643f, 0.91418457f, 0.903961182f, 0.893188477f, 0.881896973f, 0.870056152f, 0.857696533f, 0.844818115f,
    0.831451416f, 0.817565918f, 0.803192139f, 0.788330078f, 0.772979736f, 0.757171631f, 0.740936279f, 0.724212646f,
    0.707092285f, 0.68951416f, 0.671539307f, 0.653167725f, 0.634368896f, 0.615203857f, 0.595672607f, 0.575805664f,
    0.555541992f, 0.534973145f, 0.514099121f, 0.492889404f, 0.471374512f, 0.449584961f, 0.42755127f, 0.40524292f,
    0.382659912f, 0.359893799f, 0.336883545f, 0.313659668f, 0.290283203f, 0.266693115f, 0.242980957f, 0.219085693f,
    0.195098877f, 0.170959473f, 0.146728516f, 0.122406006f, 0.0980224609f, 0.0735473633f, 0.0490722656f, 0.0245361328f,
    0.0f, -0.0245361328f, -0.0490722656f, -0.0735473633f, -0.0980224609f, -0.122406006f, -0.146728516f, -0.170959473f,
    -0.195098877f, -0.219085693f, -0.242980957f, -0.266693115f, -0.290283203f, -0.313659668f, -0.336883545f, -0.359893799f,
    -0.382659912f, -0.40524292f, -0.42755127f, -0.449584961f, -0.471374512f, -0.492889404f, -0.514099121f, -0.534973145f,
    -0.555541992f, -0.575805664f, -0.595672607f, -0.615203857f, -0.634368896f, -0.653167725f, -0.671539307f, -0.68951416f,
    -0.707092285f, -0.724212646f, -0.740936279f, -0.757171631f, -0.772979736f, -0.788330078f, -0.803192139f, -0.817565918f,
    -0.831451416f, -0.844818115f, -0.857696533f, -0.870056152f, -0.881896973f, -0.893188477f, -0.903961182f, -0.91418457f,
    -0.923858643f, -0.932952881f, -0.94152832f, -0.949493408f, -0.95690918f, -0.963745117f, -0.970001221f, -0.97567749f,
    -0.980743408f, -0.98526001f, -0.989135742f, -0.992462158f, -0.995147705f, -0.997253418f, -0.998779297f, -0.999664307f,
    -0.999969482f, -0.999664307f, -0.998779297f, -0.997253418f, -0.995147705f, -0.992462158f, -0.989135742f, -0.98526001f,
    -0.980743408f, -0.97567749f, -0.970001221f, -0.963745117f, -0.95690918f, -0.949493408f, -0.94152832f, -0.932952881f,
    -0.923858643f, -0.91418457f, -0.903961182f, -0.893188477f, -0.881896973f, -0.870056152f, -0.857696533f, -0.844818115f,
    -0.831451416f, -0.817565918f, -0.803192139f, -0.788330078f, -0.772979736f, -0.757171631f, -0.740936279f, -0.724212646f,
    -0.707092285f, -0.68951416f, -0.671539307f, -0.653167725f, -0.634368896f, -0.615203857f, -0.595672607f, -0.575805664f,
    -0.555541992f, -0.534973145f, -0.514099121f, -0.492889404f, -0.471374512f, -0.449584961f, -0.42755127f, -0.40524292f,
    -0.382659912f, -0.359893799f, -0.336883545f, -0.313659668f, -0.290283203f, -0.266693115f, -0.242980957f, -0.219085693f,
    -0.195098877f, -0.170959473f, -0.146728516f, -0.122406006f, -0.0980224609f, -0.0735473633f, -0.0490722656f, -0.0245361328f,
    0.0f,
};

// Разности соседних точек таблицы: наклон сегмента без вычитания в рендере.
static const float SINE256_DIFF[256] = {
    0.0245361328f, 0.0245361328f, 0.0244750977f, 0.0244750976f, 0.0243835451f, 0.02432251f, 0.024230957f, 0.024139404f,
    0.023986816f, 0.023895264f, 0.023712158f, 0.023590088f, 0.023376465f, 0.023223877f, 0.023010254f, 0.022766113f,
    0.022583008f, 0.02230835f, 0.022033691f, 0.021789551f, 0.021514892f, 0.021209717f, 0.020874024f, 0.020568847f,
    0.020263672f, 0.019866943f, 0.01953125f, 0.019165039f, 0.018798829f, 0.018371582f, 0.017974853f, 0.017578125f,
    0.017120361f, 0.016723633f, 0.016235352f, 0.015808105f, 0.015350342f, 0.014862061f, 0.014373779f, 0.013885498f,
    0.013366699f, 0.012878418f, 0.012359619f, 0.011840821f, 0.011291504f, 0.010772705f, 0.010223388f, 0.009674073f,
    0.009094238f, 0.008575439f, 0.007965088f, 0.007415772f, 0.006835937f, 0.006256104f, 0.005676269f, 0.005065918f,
    0.004516602f, 0.003875732f, 0.003326416f, 0.002685547f, 0.002105713f, 0.001525879f, 0.00088501f, 0.000305175f,
    -0.000305175f, -0.00088501f, -0.001525879f, -0.002105713f, -0.002685547f, -0.003326416f, -0.003875732f, -0.004516602f,
    -0.005065918f, -0.005676269f, -0.006256104f, -0.006835937f, -0.007415772f, -0.007965088f, -0.008575439f, -0.009094238f,
    -0.009674073f, -0.010223388f, -0.010772705f, -0.011291504f, -0.011840821f, -0.012359619f, -0.012878418f, -0.013366699f,
    -0.013885498f, -0.014373779f, -0.014862061f, -0.015350342f, -0.015808105f, -0.016235352f, -0.016723633f, -0.017120361f,
    -0.017578125f, -0.017974853f, -0.018371582f, -0.018798829f, -0.019165039f, -0.01953125f, -0.019866943f, -0.020263672f,
    -0.020568847f, -0.020874024f, -0.021209717f, -0.021514892f, -0.021789551f, -0.022033691f, -0.02230835f, -0.022583008f,
    -0.022766113f, -0.023010254f, -0.023223877f, -0.023376465f, -0.023590088f, -0.023712158f, -0.023895264f, -0.023986816f,
    -0.024139404f, -0.024230957f, -0.02432251f, -0.0243835451f, -0.0244750976f, -0.0244750977f, -0.0245361328f, -0.0245361328f,
    -0.0245361328f, -0.0245361328f, -0.0244750977f, -0.0244750976f, -0.0243835451f, -0.02432251f, -0.024230957f, -0.024139404f,
    -0.023986816f, -0.023895264f, -0.023712158f, -0.023590088f, -0.023376465f, -0.023223877f, -0.023010254f, -0.022766113f,
    -0.022583008f, -0.02230835f, -0.022033691f, -0.021789551f, -0.021514892f, -0.021209717f, -0.020874024f, -0.020568847f,
    -0.020263672f, -0.019866943f, -0.01953125f, -0.019165039f, -0.018798829f, -0.018371582f, -0.017974853f, -0.017578125f,
    -0.017120361f, -0.016723633f, -0.016235352f, -0.015808105f, -0.015350342f, -0.014862061f, -0.014373779f, -0.013885498f,
    -0.013366699f, -0.012878418f, -0.012359619f, -0.011840821f, -0.011291504f, -0.010772705f, -0.010223388f, -0.009674073f,
    -0.009094238f, -0.008575439f, -0.007965088f, -0.007415772f, -0.006835937f, -0.006256104f, -0.005676269f, -0.005065918f,
    -0.004516602f, -0.003875732f, -0.003326416f, -0.002685547f, -0.002105713f, -0.001525879f, -0.00088501f, -0.000305175f,
    0.000305175f, 0.00088501f, 0.001525879f, 0.002105713f, 0.002685547f, 0.003326416f, 0.003875732f, 0.004516602f,
    0.005065918f, 0.005676269f, 0.006256104f, 0.006835937f, 0.007415772f, 0.007965088f, 0.008575439f, 0.009094238f,
    0.009674073f, 0.010223388f, 0.010772705f, 0.011291504f, 0.011840821f, 0.012359619f, 0.012878418f, 0.013366699f,
    0.013885498f, 0.014373779f, 0.014862061f, 0.015350342f, 0.015808105f, 0.016235352f, 0.016723633f, 0.017120361f,
    0.017578125f, 0.017974853f, 0.018371582f, 0.018798829f, 0.019165039f, 0.01953125f, 0.019866943f, 0.020263672f,
    0.020568847f, 0.020874024f, 0.021209717f, 0.021514892f, 0.021789551f, 0.022033691f, 0.02230835f, 0.022583008f,
    0.022766113f, 0.023010254f, 0.023223877f, 0.023376465f, 0.023590088f, 0.023712158f, 0.023895264f, 0.023986816f,
    0.024139404f, 0.024230957f, 0.02432251f, 0.0243835451f, 0.0244750976f, 0.0244750977f, 0.0245361328f, 0.0245361328f,
};

static const uint8_t EP_DEFAULT[16] = {0, 0, 64, 64, 64, 67, 64, 64, 64, 64, 64, 64, 64, 0, 64, 0};

// Таблица в единицах таблицы: фаза уже умножена на 256 и сдвинута на +16 циклов (+4096),
// поэтому (int) равен floor без ветвления, лишних констант и делений.
static inline float ep_sin_tab(float p)
{
    int ip = (int)p;
    float fr = p - (float)ip;
    int idx = ip & 255;
    return SINE256[idx] + SINE256_DIFF[idx] * fr;
}

static inline float ep_sin(float phase)
{
    return ep_sin_tab((phase + 16.0f) * 256.0f);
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
    e->att_rate = acid_rcp(0.002f * e->sr);
    if (e->att_rate > 1.0f) {
        e->att_rate = 1.0f;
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
    e->tail = (acid_poly_tail_t){0};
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
    }
    e->lp = 0.0f;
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
        acid_poly_ep_voice_t *v = &e->v[k];
        if (v->active) {
            ep_voice_pitch(e, v, v->note);
        }
        v->ctrl = 0;
    }
}

int acid_poly_ep_active(const acid_poly_ep_t *e)
{
    if (e->tail.left) return 1;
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
    if (v->active) acid_poly_tail_add(&e->tail, v->last, e->sr);
    v->last = 0.0f;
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
            ep_voice_pitch(e, v, v->note);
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
            acid_poly_ep_voice_t *v = &e->v[k];
            if (v->active) {
                ep_voice_pitch(e, v, v->note);
            }
            v->ctrl = 0;
        }
    }
}

int acid_poly_ep_render(acid_poly_ep_t *e, float *out, int n)
{
    if (!e || !out || n <= 0) {
        if (out && n > 0) {
            memset(out, 0, (size_t)n * sizeof *out);
        }
        return 0;
    }
    memset(out, 0, (size_t)n * sizeof *out);
    int had = e->tail.left > 0;
    const float att_rate = e->att_rate;
    const float decay_coef = e->decay_coef;
    const float rel_coef = e->rel_coef;
    const float bell_coef = e->bell_coef;
    const float bark_coef = e->bark_coef;
    const float bark_norm = e->bark_norm;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        acid_poly_ep_voice_t *v = &e->v[k];
        if (!v->active) {
            continue;
        }
        float t1 = (v->phase1 + 16.0f) * 256.0f;
        float t2 = (v->phase2 + 16.0f) * 256.0f;
        float tm = (v->mod_phase + 16.0f) * 256.0f;
        const float inc1 = v->inc1 * 256.0f, inc2 = v->inc2 * 256.0f, incm = v->incm * 256.0f;
        float amp = v->amp, tine_env = v->tine_env, bark_env = v->bark_env;
        const float fm_index = v->fm_index;
        const float gain = v->vel * v->accent * 0.5f;
        const float bark_gain = bark_norm * v->vel * 0.45f;
        const float fm0_tab = fm_index * (0.30f * 256.0f);
        const float fm1_tab = fm_index * (0.70f * 256.0f);
        int gate = v->gate, stage = v->stage, note = v->note, active = v->active;
        float previous_sum = out[n - 1];
        if (had == 0) {
            had = 1;
        }
        for (int i = 0; i < n; i++) {
            if (gate) {
                if (stage == 0) {
                    amp += att_rate;
                    if (amp >= 1.0f) {
                        amp = 1.0f;
                        stage = 1;
                    }
                } else {
                    amp *= decay_coef;
                    if (amp < 1e-5f) {
                        amp = 0.0f;
                        active = 0;
                        note = -1;
                        gate = 0;
                        stage = 3;
                        break;
                    }
                }
            } else {
                amp *= rel_coef;
                if (amp < 1e-5f) {
                    amp = 0.0f;
                    active = 0;
                    note = -1;
                    gate = 0;
                    stage = 3;
                    break;
                }
            }
            tine_env *= bell_coef;
            if (tine_env < 1e-5f) {
                tine_env = 0.0f;
            }
            bark_env *= bark_coef;
            if (bark_env < 1e-5f) {
                bark_env = 0.0f;
            }
            float mod = ep_sin_tab(tm);
            float fm_tab = fm0_tab + fm1_tab * tine_env;
            float off = fm_tab * mod;
            float c1 = ep_sin_tab(t1 + off);
            float c2 = ep_sin_tab(t2 + off * 0.82f);
            float y = c1 + 0.28f * (c2 - c1);
            // Bark: короткий верхний щелчок атаки от силы удара; при нулевой огибающей не считаем.
            if (bark_env > 0.0f) {
                y += ep_sin_tab(t1 + t1) * (bark_gain * bark_env);
            }
            out[i] += y * amp * gain;
            t1 += inc1;
            if (t1 >= 4352.0f) {
                t1 -= 256.0f;
            }
            t2 += inc2;
            if (t2 >= 4352.0f) {
                t2 -= 256.0f;
            }
            tm += incm;
            if (tm >= 4352.0f) {
                tm -= 256.0f;
            }
        }
        v->phase1 = t1 * (1.0f / 256.0f) - 16.0f;
        v->phase2 = t2 * (1.0f / 256.0f) - 16.0f;
        v->mod_phase = tm * (1.0f / 256.0f) - 16.0f;
        v->amp = amp;
        v->tine_env = tine_env;
        v->bark_env = bark_env;
        v->active = active;
        v->gate = gate;
        v->stage = stage;
        v->note = note;
        v->last = out[n - 1] - previous_sum;
    }
    acid_poly_tail_mix(&e->tail, out, n);
    if (!had) {
        return 0;
    }
    // Моно-постобработка куска: линейные tilt EQ и тремоло (LFO с линейной рампой на кусок).
    float p_start = e->trem_phase + e->trem_inc;
    if (p_start >= 1.0f) {
        p_start -= 1.0f;
    }
    float p_end = e->trem_phase + (float)n * e->trem_inc;
    while (p_end >= 1.0f) {
        p_end -= 1.0f;
    }
    e->trem_phase = p_end;
    float depth = e->trem_depth;
    float trem0 = 1.0f - depth * (0.5f - 0.5f * ep_sin(p_start));
    float trem1 = 1.0f - depth * (0.5f - 0.5f * ep_sin(p_end));
    float dstep = (trem1 - trem0) * acid_rcp((float)n);
    float lp = e->lp;
    float k = e->tilt_coef;
    float tilt_gain = 1.0f + e->tilt;
    float trem = trem0;
    for (int i = 0; i < n; i++) {
        float y = out[i];
        lp += k * (y - lp);
        float hp = y - lp;
        out[i] = (lp + tilt_gain * hp) * trem;
        trem += dstep;
    }
    e->lp = lp;
    return had;
}
