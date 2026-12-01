#include "acid_drums.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"

#define PI_F 3.14159265f
#define HAT_HZ ACID_HAT_HZ
#define HAT_CLOSED_S ACID_HAT_CLOSED_S
#define HAT_OPEN_S ACID_HAT_OPEN_S
#define CLAP_HZ ACID_CLAP_HZ
#define CLAP_Q 1.5f
#define CLAP_BURST_S 0.003f
#define CLAP_TAIL_S ACID_CLAP_TAIL_S
#define CLAP_BURSTS 3
#define SILENT 1e-5f
#define SNARE_TUNE_HZ ACID_SNARE_TUNE_HZ
#define SNARE_SNAPPY ACID_SNARE_SNAPPY
#define SNARE_DECAY_S ACID_SNARE_DECAY_S
#define SNARE_NOISE_HZ 2000.0f
#define SNARE_PITCH_S 0.02f

static float coef(float tau_s, float sr)
{
    return expf(-1.0f / (tau_s * sr));
}

void acid_hat_init(acid_hat_t *h, float sr)
{
    h->rng = 0x9e3779b9u;
    h->svf = (acid_svf_t){0};
    h->k = 1.4f;
    h->env = 0.0f;
    h->sr = sr;
    h->coef = h->coef_closed = 0.0f;
    h->coef_open = 1.0f;
    acid_hat_set(h, HAT_HZ, HAT_CLOSED_S, HAT_OPEN_S);
    h->coef = h->coef_closed;
}

void acid_hat_set(acid_hat_t *h, float tone_hz, float closed_s, float open_s)
{
    int was_open = h->coef == h->coef_open;
    h->g = tanf(PI_F * tone_hz / h->sr);
    h->coef_closed = coef(closed_s, h->sr);
    h->coef_open = coef(open_s, h->sr);
    h->coef = was_open ? h->coef_open : h->coef_closed;
}

void acid_hat_trigger(acid_hat_t *h, int open)
{
    h->env = 1.0f;
    h->coef = open ? h->coef_open : h->coef_closed;
}

float acid_hat_next(acid_hat_t *h)
{
    if (h->env < SILENT) {
        h->env = 0.0f;
        return 0.0f;
    }
    float bp, hp;
    acid_svf_bp_hp(&h->svf, acid_noise(&h->rng), h->g, h->k, &bp, &hp);
    float y = hp * h->env;
    h->env *= h->coef;
    return y;
}

void acid_clap_init(acid_clap_t *c, float sr)
{
    c->rng = 0x85ebca6bu;
    c->svf = (acid_svf_t){0};
    c->k = 1.0f / CLAP_Q;
    c->env = 0.0f;
    c->burst_coef = coef(CLAP_BURST_S, sr);
    c->t = -1;
    c->burst_step = (int)(0.01f * sr);
    c->sr = sr;
    acid_clap_set(c, CLAP_HZ, CLAP_TAIL_S);
}

void acid_clap_set(acid_clap_t *c, float tone_hz, float tail_s)
{
    c->g = tanf(PI_F * tone_hz / c->sr);
    c->tail_coef = coef(tail_s, c->sr);
}

void acid_clap_trigger(acid_clap_t *c)
{
    c->t = 0;
}

float acid_clap_next(acid_clap_t *c)
{
    if (c->t < 0) {
        return 0.0f;
    }
    int last_burst = (CLAP_BURSTS - 1) * c->burst_step;
    if (c->t <= last_burst && c->t % c->burst_step == 0) {
        c->env = 1.0f;
    }
    float bp, hp;
    acid_svf_bp_hp(&c->svf, acid_noise(&c->rng), c->g, c->k, &bp, &hp);
    float y = bp * c->env;
    // Всплески гаснут быстро, последний переходит в длинный хвост.
    c->env *= c->t < last_burst ? c->burst_coef : c->tail_coef;
    c->t++;
    if (c->t > last_burst && c->env < SILENT) {
        c->env = 0.0f;
        c->t = -1;
    }
    return y;
}

void acid_snare_init(acid_snare_t *s, float sr)
{
    s->rng = 0x27d4eb2du;
    s->svf = (acid_svf_t){0};
    s->g = tanf(PI_F * SNARE_NOISE_HZ / sr);
    s->k = 1.4f;
    s->phase = 0.0f;
    s->pitch_env = 0.0f;
    s->pitch_coef = coef(SNARE_PITCH_S, sr);
    s->body_env = s->noise_env = 0.0f;
    s->sr = sr;
    s->inv_sr = 1.0f / sr;
    acid_snare_set(s, SNARE_TUNE_HZ, SNARE_SNAPPY, SNARE_DECAY_S);
}

void acid_snare_set(acid_snare_t *s, float tune_hz, float snappy, float decay_s)
{
    s->tune_hz = tune_hz;
    s->snappy = snappy;
    s->noise_coef = coef(decay_s, s->sr);
    s->body_coef = coef(decay_s * 0.5f, s->sr); // корпус короче пружин
}

void acid_snare_trigger(acid_snare_t *s)
{
    s->phase = 0.0f;
    s->pitch_env = 1.0f;
    s->body_env = s->noise_env = 1.0f;
}

float acid_snare_next(acid_snare_t *s)
{
    if (s->body_env < SILENT && s->noise_env < SILENT) {
        s->body_env = s->noise_env = 0.0f;
        return 0.0f;
    }
    float body = acid_sin2pi(s->phase) * s->body_env; // без libm и деления
    s->phase += s->tune_hz * (1.0f + 0.5f * s->pitch_env) * s->inv_sr;
    if (s->phase >= 1.0f) {
        s->phase -= 1.0f;
    }
    float bp, hp;
    acid_svf_bp_hp(&s->svf, acid_noise(&s->rng), s->g, s->k, &bp, &hp);
    float y = body * (1.0f - 0.7f * s->snappy) + hp * s->noise_env * s->snappy;
    s->pitch_env *= s->pitch_coef;
    s->body_env *= s->body_coef;
    s->noise_env *= s->noise_coef;
    return y;
}

// Куски голосов: те же сэмплы, что n вызовов next, без вызовов по сэмплу и лишних делений в SVF.
void acid_hat_run(acid_hat_t *h, float gain, float *out, int n)
{
    if (n <= 0) {
        return;
    }
    if (h->env < SILENT) {
        h->env = 0.0f;
        memset(out, 0, (size_t)n * sizeof *out);
        return;
    }
    acid_svf_prep(&h->svf, h->g, h->k);
    float env = h->env;
    const float coef = h->coef, k = h->k;
    const float a1 = h->svf.a1, a2 = h->svf.a2, a3 = h->svf.a3;
    float ic1 = h->svf.ic1, ic2 = h->svf.ic2;
    uint32_t rng = h->rng;
    for (int i = 0; i < n; i++) {
        if (env < SILENT) {
            env = 0.0f;
            memset(out + i, 0, (size_t)(n - i) * sizeof *out);
            break;
        }
        float in = acid_noise(&rng);
        float v3 = in - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        float hp = in - k * v1 - v2;
        out[i] = gain * (hp * env);
        env *= coef;
    }
    h->env = env;
    h->svf.ic1 = ic1;
    h->svf.ic2 = ic2;
    h->rng = rng;
}

void acid_clap_run(acid_clap_t *c, float gain, float *out, int n)
{
    if (n <= 0) {
        return;
    }
    if (c->t < 0) {
        memset(out, 0, (size_t)n * sizeof *out);
        return;
    }
    acid_svf_prep(&c->svf, c->g, c->k);
    float env = c->env;
    const float burst_coef = c->burst_coef, tail_coef = c->tail_coef;
    const float a1 = c->svf.a1, a2 = c->svf.a2, a3 = c->svf.a3;
    float ic1 = c->svf.ic1, ic2 = c->svf.ic2;
    uint32_t rng = c->rng;
    int t = c->t;
    const int step = c->burst_step > 0 ? c->burst_step : 1;
    const int last_burst = (CLAP_BURSTS - 1) * step;
    int i = 0;
    if (t <= last_burst) {
        int m = last_burst - t + 1;
        if (m > n) {
            m = n;
        }
        int mod = t % step;
        int rem = mod == 0 ? 0 : step - mod;
        for (; i < m; i++) {
            if (rem == 0) {
                env = 1.0f;
                rem = step;
            }
            rem--;
            float in = acid_noise(&rng);
            float v3 = in - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            out[i] = gain * (v1 * env);
            env *= t < last_burst ? burst_coef : tail_coef;
            t++;
            if (t > last_burst && env < SILENT) {
                env = 0.0f;
                t = -1;
                if (i + 1 < n) {
                    memset(out + i + 1, 0, (size_t)(n - i - 1) * sizeof *out);
                }
                i = n;
                break;
            }
        }
    }
    if (t >= 0) {
        for (; i < n; i++) {
            float in = acid_noise(&rng);
            float v3 = in - ic2;
            float v1 = a1 * ic1 + a2 * v3;
            float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            out[i] = gain * (v1 * env);
            env *= tail_coef;
            t++;
            if (env < SILENT) {
                env = 0.0f;
                t = -1;
                if (i + 1 < n) {
                    memset(out + i + 1, 0, (size_t)(n - i - 1) * sizeof *out);
                }
                break;
            }
        }
    }
    c->env = env;
    c->t = t;
    c->svf.ic1 = ic1;
    c->svf.ic2 = ic2;
    c->rng = rng;
}

void acid_snare_run(acid_snare_t *s, float gain, float *out, int n)
{
    if (n <= 0) {
        return;
    }
    if (s->body_env < SILENT && s->noise_env < SILENT) {
        s->body_env = s->noise_env = 0.0f;
        memset(out, 0, (size_t)n * sizeof *out);
        return;
    }
    acid_svf_prep(&s->svf, s->g, s->k);
    float phase = s->phase, pitch_env = s->pitch_env, body_env = s->body_env, noise_env = s->noise_env;
    const float tune_hz = s->tune_hz, inv_sr = s->inv_sr, pitch_coef = s->pitch_coef;
    const float body_coef = s->body_coef, noise_coef = s->noise_coef, snappy = s->snappy;
    const float k = s->k, a1 = s->svf.a1, a2 = s->svf.a2, a3 = s->svf.a3;
    const float body_mix = 1.0f - 0.7f * snappy;
    float ic1 = s->svf.ic1, ic2 = s->svf.ic2;
    uint32_t rng = s->rng;
    for (int i = 0; i < n; i++) {
        if (body_env < SILENT && noise_env < SILENT) {
            body_env = noise_env = 0.0f;
            memset(out + i, 0, (size_t)(n - i) * sizeof *out);
            break;
        }
        float body = acid_sin2pi(phase) * body_env;
        phase += tune_hz * (1.0f + 0.5f * pitch_env) * inv_sr;
        if (phase >= 1.0f) {
            phase -= 1.0f;
        }
        float in = acid_noise(&rng);
        float v3 = in - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        float hp = in - k * v1 - v2;
        float y = body * body_mix + hp * noise_env * snappy;
        out[i] = gain * y;
        pitch_env *= pitch_coef;
        body_env *= body_coef;
        noise_env *= noise_coef;
    }
    s->phase = phase;
    s->pitch_env = pitch_env;
    s->body_env = body_env;
    s->noise_env = noise_env;
    s->svf.ic1 = ic1;
    s->svf.ic2 = ic2;
    s->rng = rng;
}
