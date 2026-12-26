#include "acid_shape.h"
#include <math.h>
#include <string.h>

void acid_shape_reset(acid_shape_t *f)
{
    uint8_t raw[16];
    memcpy(raw, f->raw, sizeof raw);
    memset(f, 0, sizeof *f);
    memcpy(f->raw, raw, sizeof raw);
    f->mode = raw[SH_FILTER];
    f->fine = (raw[SH_FINE] - 64) * (1.0f / 1200.0f);
    f->wet = 1;
}

void acid_shape_init(acid_shape_t *f)
{
    static const uint8_t initial[16] = PL_SHAPE_DEFAULT;
    memcpy(f->raw, initial, sizeof initial);
    acid_shape_reset(f);
}

// det(sI+A) = s^4 + 7s^3 + 15s^2 + 10s + 1. При w^2=10/7
// фаза равна -pi. Нормируем частоту и петлю относительно этого пика.
static void diode_prepare(acid_diode_t *d, float g, float res)
{
    g *= 0.83666003f;
    float b = 0, h = 1;
    for (int i = 3; i >= 0; i--) {
        d->r[i] = acid_rcp(1 + g * ((i == 3 ? 1.0f : 2.0f) - b));
        b = d->b[i] = g * d->r[i];
        h *= b;
    }
    d->feedback = 18.387755f * fminf(res, 1.03f);
    d->inv = acid_rcp(1 + h * d->feedback);
    d->input = 1 + 0.78f * d->feedback;
}

static inline float diode_tick(acid_diode_t *d, float x)
{
    const float *b = d->b;
    float a3 = d->z[3] * d->r[3];
    float a2 = d->z[2] * d->r[2] + b[2] * a3;
    float a1 = d->z[1] * d->r[1] + b[1] * a2;
    float a0 = d->z[0] * d->r[0] + b[0] * a1;
    float history = a3 + b[3] * (a2 + b[2] * (a1 + b[1] * a0));
    // Мягкое ограничение дифференциального входа с запасом для резонанса.
    float u = 3.0f * acid_tanh((d->input * x - d->feedback * history) * (d->inv * (1.0f / 3)));
    float y0 = a0 + b[0] * u;
    float y1 = a1 + b[1] * y0;
    float y2 = a2 + b[2] * y1;
    float y3 = a3 + b[3] * y2;
    d->z[0] = 2 * y0 - d->z[0];
    d->z[1] = 2 * y1 - d->z[1];
    d->z[2] = 2 * y2 - d->z[2];
    d->z[3] = 2 * y3 - d->z[3];
    return y3;
}

void acid_shape_prepare(acid_shape_t *f, float hz, float res, float sr, float pitch, int n)
{
    if (f->raw[SH_TRACK])
        hz *= acid_exp2_acc((pitch - 7.7813597f) * f->raw[SH_TRACK] * (1.0f / 127)); // A3
    hz = fminf(0.42f * sr, fmaxf(15, hz));
    float step = fminf(1, n * 350.0f * acid_rcp(sr));
    if (f->cutoff == 0) {
        f->cutoff = hz;
        f->resonance = res;
    }
    f->cutoff += (hz - f->cutoff) * step;
    f->resonance += (res - f->resonance) * step;
    f->saturation += (f->raw[SH_SAT] * (4.0f / 127) - f->saturation) * step;
    float g = acid_ladder_coef(f->cutoff, sr);
    res = f->resonance;
    if (f->mode == SH_DIODE) {
        diode_prepare(&f->diode, g, res);
    } else if (f->mode == SH_LADDER || f->mode == SH_FAT) {
        acid_ladder_prep(&f->lc, g, res);
        if (f->mode == SH_FAT) f->lc.comp = 1 + 0.75f * f->lc.k;
    } else {
        float depth = f->mode == SH_LP24 ? 0.87f : 1.28f;
        acid_svf_prep(&f->svf, g, 1.414214f - depth * fminf(res, 1));
    }
}

static inline float filter_sample(acid_shape_t *f, float x)
{
    if (f->saturation > 0.0001f) {
        float sat = acid_tanh(x * (1 + f->saturation));
        x += fminf(f->saturation, 1) * (sat - x);
    }
    if (f->mode == SH_DIODE) return diode_tick(&f->diode, x);
    if (f->mode == SH_LADDER || f->mode == SH_FAT) return acid_ladder_tick(&f->ladder, x, &f->lc);
    acid_svf_t *s = &f->svf;
    float a = x - s->ic2;
    float bp = s->a1 * s->ic1 + s->a2 * a;
    float lp = s->ic2 + s->a2 * s->ic1 + s->a3 * a;
    s->ic1 = 2 * bp - s->ic1;
    s->ic2 = 2 * lp - s->ic2;
    if (f->mode == SH_HP) return x - s->k * bp - lp;
    if (f->mode == SH_BP) return bp;
    if (f->mode == SH_LP24) {
        a = lp - f->ic2b;
        bp = s->a1 * f->ic1b + s->a2 * a;
        lp = f->ic2b + s->a2 * f->ic1b + s->a3 * a;
        f->ic1b = 2 * bp - f->ic1b;
        f->ic2b = 2 * lp - f->ic2b;
    }
    return lp;
}

float acid_shape_tick(acid_shape_t *f, float x)
{
    return filter_sample(f, x);
}

int acid_shape_quiet(const acid_shape_t *f)
{
    if (f->mode == SH_DIODE || f->mode == SH_LADDER || f->mode == SH_FAT) {
        const float *z = f->mode == SH_DIODE ? f->diode.z : f->ladder.s;
        for (int i = 0; i < 4; i++) if (fabsf(z[i]) > 1e-5f) return 0;
        return 1;
    }
    return fabsf(f->svf.ic1) + fabsf(f->svf.ic2) + fabsf(f->ic1b) + fabsf(f->ic2b) < 1e-5f;
}

// Один фильтр на сумму нот. Нулевой вход досчитываем до затухания.
void acid_shape_post(acid_shape_t *f, float *out, int n, float sr, float pitch, int accent)
{
    const uint8_t *p = f->raw;
    if (!f->tail) {
        int i = 0;
        while (i < n && out[i] == 0) i++;
        if (i == n) return;
    }
    float dt = n * acid_rcp(sr);
    float decay = 0.02f * acid_exp2_acc(p[SH_DEC] * (7.0f / 127));
    f->attack = p[SH_ATK] ? fminf(1, f->attack + dt * acid_rcp(0.5f * p[SH_ATK] * (1.0f / 127))) : 1;
    float env = f->env * f->attack * (p[SH_ENV] * (6.0f / 127) + (accent ? p[SH_ACC] * (2.0f / 127) : 0));
    f->env *= fmaxf(0, 1 - dt * acid_rcp(decay));
    float hz = 30 * acid_exp2_acc(p[SH_CUT] * (9.3f / 127) + env);
    acid_shape_prepare(f, hz, p[SH_RES] * (0.97f / 127), sr, pitch, n);
    for (int i = 0; i < n; i++) out[i] = filter_sample(f, out[i]);
    f->tail = !acid_shape_quiet(f);
}
