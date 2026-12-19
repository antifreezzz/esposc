#include "acid.h"
#include "acid_math.h"
#include "acid_vfilt.h"
#include "test.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define SR 48000.0f
#define PI_F 3.14159265f

// Отношение RMS выхода к RMS входа на установившемся синусе.
static float sine_gain(float sine_hz, float amp, float cutoff, float res)
{
    acid_ladder_t f;
    acid_ladder_reset(&f);
    int settle = (int)(0.1f * SR), measure = (int)(0.2f * SR);
    double in_sq = 0.0, out_sq = 0.0;
    for (int i = 0; i < settle + measure; i++) {
        float x = amp * sinf(2.0f * PI_F * sine_hz * (float)i / SR);
        float y = acid_ladder_process(&f, x, cutoff, res, SR);
        if (i >= settle) {
            in_sq += (double)x * x;
            out_sq += (double)y * y;
        }
    }
    return (float)sqrt(out_sq / in_sq);
}

TEST(test_ladder_passes_low)
{
    float g = sine_gain(100.0f, 0.5f, 2000.0f, 0.0f);
    CHECK(g >= 0.8f);
    CHECK(g <= 1.2f);
}

TEST(test_ladder_cuts_high)
{
    CHECK(sine_gain(8000.0f, 0.5f, 500.0f, 0.0f) < 0.01f);
}

TEST(test_ladder_resonance_peak)
{
    float flat = sine_gain(1000.0f, 0.1f, 1000.0f, 0.0f);
    float peak = sine_gain(1000.0f, 0.1f, 1000.0f, 0.8f);
    CHECK(peak > 2.0f * flat);
}

// Верх ручки резонанса: фильтр заводится сам и свистит после удара, но не разносит.
static float tail_after_ping(float res)
{
    acid_ladder_t f;
    acid_ladder_reset(&f);
    float g = acid_ladder_coef(1000.0f, SR), pk = 0.0f;
    for (int i = 0; i < (int)SR; i++) {
        float y = acid_ladder_run(&f, i == 0 ? 0.5f : 0.0f, g, res);
        if (i > (int)(0.8f * SR)) {
            pk = fabsf(y) > pk ? fabsf(y) : pk;
        }
    }
    return pk;
}

TEST(test_ladder_self_oscillates_above_1)
{
    CHECK(tail_after_ping(0.97f) < 1e-6f);
    float pk = tail_after_ping(ACID_LADDER_RES_MAX);
    CHECK(pk > 0.1f);
    CHECK(pk < 2.0f);
}

TEST(test_ladder_stable_max_res)
{
    acid_ladder_t f;
    acid_ladder_reset(&f);
    acid_osc_t o = {0};
    acid_osc_set_freq(&o, 55.0f, SR);
    int n = (int)(10.0f * SR);
    int finite = 1;
    float peak = 0.0f;
    for (int i = 0; i < n; i++) {
        float cutoff = 20.0f * powf(1000.0f, (float)i / (float)n);
        float y = acid_ladder_process(&f, acid_osc_saw(&o), cutoff, 1.0f, SR);
        if (!isfinite(y)) {
            finite = 0;
            break;
        }
        peak = fabsf(y) > peak ? fabsf(y) : peak;
    }
    CHECK(finite);
    CHECK(peak < 4.0f);
}

// Прежний acid_ladder_run с делениями на каждом сэмпле: эталон для быстрого пути.
static float ref_ladder_run(acid_ladder_t *f, float in, float g, float res)
{
    res = res < 0.0f ? 0.0f : (res > ACID_LADDER_RES_MAX ? ACID_LADDER_RES_MAX : res);
    float G = g / (1.0f + g);
    float k = 4.0f * res;
    float G2 = G * G;
    float S = (G2 * G * f->s[0] + G2 * f->s[1] + G * f->s[2] + f->s[3]) / (1.0f + g);
    float x = in * (1.0f + 0.5f * k);
    float u = acid_tanh((x - k * S) / (1.0f + k * G2 * G2));
    for (int i = 0; i < 4; i++) {
        float v = (u - f->s[i]) * G;
        float y = v + f->s[i];
        f->s[i] = y + v;
        u = y;
    }
    return u;
}

TEST(test_ladder_tick_matches_reference)
{
    static const float gs[] = {0.01f, 0.1f, 0.5f, 1.2f};
    static const float rs[] = {0.0f, 0.5f, 1.0f, 1.15f, 1.3f};
    float worst = 0.0f;
    for (int a = 0; a < 4; a++) {
        for (int b = 0; b < 5; b++) {
            acid_ladder_t f, r;
            acid_ladder_reset(&f);
            acid_ladder_reset(&r);
            acid_ladder_coefs_t c;
            acid_ladder_prep(&c, gs[a], rs[b]);
            uint32_t seed = 12345;
            for (int i = 0; i < 20000; i++) {
                seed = seed * 1664525u + 1013904223u;
                float x = ((float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f) * 1.5f;
                float d = fabsf(acid_ladder_tick(&f, x, &c) - ref_ladder_run(&r, x, gs[a], rs[b]));
                worst = d > worst ? d : worst;
            }
        }
    }
    CHECK(worst < 1e-5f);
}

// Байпас acid_vfilt: кусок возвращается бит в бит, состояния и работы нет.
TEST(test_vfilt_bypass_bit_exact)
{
    static float buf[256], ref[256];
    acid_vfilt_t vf;
    acid_vfilt_init(&vf, ACID_VFILT_BYPASS);
    uint32_t seed = 12345;
    for (int i = 0; i < 256; i++) {
        seed = seed * 1664525u + 1013904223u;
        buf[i] = (float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f;
        ref[i] = buf[i];
    }
    acid_vfilt_run(&vf, buf, 256);
    CHECK(memcmp(buf, ref, sizeof buf) == 0);
    CHECK(acid_vfilt_quiet(&vf, 1e-6f));
}

// Режим 303: инлайн-обёртка и кусковой прогон совпадают с acid_ladder_tick бит в бит.
TEST(test_vfilt_303_matches_ladder_tick)
{
    static const float gs[] = {0.01f, 0.1f, 0.5f, 1.2f};
    static const float rs[] = {0.0f, 0.5f, 1.0f, 1.15f, 1.3f};
    int same = 1;
    for (int a = 0; a < 4; a++) {
        for (int b = 0; b < 5; b++) {
            acid_vfilt_t vf;
            acid_vfilt_init(&vf, ACID_VFILT_303);
            acid_vfilt_prep_303(&vf, gs[a], rs[b]);
            acid_ladder_t ref;
            acid_ladder_reset(&ref);
            acid_ladder_coefs_t rc;
            acid_ladder_prep(&rc, gs[a], rs[b]);
            uint32_t seed = 12345;
            for (int i = 0; i < 4096; i++) {
                seed = seed * 1664525u + 1013904223u;
                float x = ((float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f) * 1.5f;
                float y = acid_vfilt_tick_303(&vf, x);
                float r = acid_ladder_tick(&ref, x, &rc);
                same &= memcmp(&y, &r, sizeof y) == 0;
            }
        }
    }
    CHECK(same);

    // Кусковой путь: тот же режим 303 через acid_vfilt_run.
    static float in[64], out[64];
    acid_vfilt_t vf;
    acid_vfilt_init(&vf, ACID_VFILT_303);
    acid_vfilt_prep_303(&vf, 0.25f, 0.7f);
    acid_ladder_t ref;
    acid_ladder_reset(&ref);
    acid_ladder_coefs_t rc;
    acid_ladder_prep(&rc, 0.25f, 0.7f);
    uint32_t seed = 777;
    same = 1;
    for (int c = 0; c < 16; c++) {
        for (int i = 0; i < 64; i++) {
            seed = seed * 1664525u + 1013904223u;
            in[i] = ((float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f) * 1.5f;
            out[i] = in[i];
        }
        acid_vfilt_run(&vf, out, 64);
        for (int i = 0; i < 64; i++) {
            float r = acid_ladder_tick(&ref, in[i], &rc);
            same &= memcmp(&out[i], &r, sizeof r) == 0;
        }
    }
    CHECK(same);
}

// Огибающая 303 через acid_vfilt: спад бит в бит с acid_decay_next / acid_decay_next2.
TEST(test_vfilt_decay_matches_env)
{
    acid_vfilt_t vf;
    acid_vfilt_init(&vf, ACID_VFILT_303);
    acid_vfilt_decay_init(&vf.decay, 0.25f, SR);
    acid_vfilt_decay_trigger(&vf.decay, 1.0f);
    acid_decay_t ref;
    acid_decay_init(&ref, 0.25f, SR);
    acid_decay_trigger(&ref, 1.0f);
    int same = 1;
    for (int i = 0; i < 1024; i++) {
        float a = acid_vfilt_decay_tick(&vf);
        float b = acid_decay_next(&ref);
        same &= memcmp(&a, &b, sizeof a) == 0;
    }
    acid_vfilt_decay_trigger(&vf.decay, 1.0f);
    acid_decay_trigger(&ref, 1.0f);
    for (int i = 0; i < 1024; i++) {
        float a = acid_vfilt_decay_tick2(&vf);
        float b = acid_decay_next2(&ref);
        same &= memcmp(&a, &b, sizeof a) == 0;
    }
    CHECK(same);
}

static float svf_sine_gain(int mode, float sine_hz, float amp, float cutoff, float k)
{
    acid_vfilt_t vf;
    acid_vfilt_init(&vf, mode);
    acid_vfilt_prep_svf(&vf, acid_vfilt_svf_g(cutoff, SR), k);
    int settle = (int)(0.1f * SR), measure = (int)(0.2f * SR);
    double in_sq = 0.0, out_sq = 0.0;
    float buf[64];
    for (int base = 0; base < settle + measure; base += 64) {
        int n = settle + measure - base;
        n = n > 64 ? 64 : n;
        for (int i = 0; i < n; i++) {
            buf[i] = amp * sinf(2.0f * PI_F * sine_hz * (float)(base + i) / SR);
        }
        for (int i = 0; i < n; i++) {
            if (base + i >= settle) {
                in_sq += (double)buf[i] * buf[i];
            }
        }
        acid_vfilt_run(&vf, buf, n);
        for (int i = 0; i < n; i++) {
            if (base + i >= settle) {
                out_sq += (double)buf[i] * buf[i];
            }
        }
    }
    return (float)sqrt(out_sq / in_sq);
}

// TPT SVF: LP режет верх, HP режет низ, BP имеет пик на срезе.
TEST(test_vfilt_svf_modes)
{
    const float k = 1.41421356f;
    float lp_low = svf_sine_gain(ACID_VFILT_SVF_LP, 100.0f, 0.5f, 1000.0f, k);
    float lp_high = svf_sine_gain(ACID_VFILT_SVF_LP, 8000.0f, 0.5f, 1000.0f, k);
    CHECK(lp_low > 0.8f && lp_low < 1.2f);
    CHECK(lp_high < 0.05f);

    float hp_low = svf_sine_gain(ACID_VFILT_SVF_HP, 100.0f, 0.5f, 1000.0f, k);
    float hp_high = svf_sine_gain(ACID_VFILT_SVF_HP, 8000.0f, 0.5f, 1000.0f, k);
    CHECK(hp_high > 0.8f && hp_high < 1.2f);
    CHECK(hp_low < 0.05f);

    float bp_low = svf_sine_gain(ACID_VFILT_SVF_BP, 100.0f, 0.5f, 1000.0f, k);
    float bp_mid = svf_sine_gain(ACID_VFILT_SVF_BP, 1000.0f, 0.5f, 1000.0f, k);
    float bp_high = svf_sine_gain(ACID_VFILT_SVF_BP, 8000.0f, 0.5f, 1000.0f, k);
    CHECK(bp_mid > 2.0f * bp_low);
    CHECK(bp_mid > 2.0f * bp_high);
}

// Все три режима SVF конечны и ограничены на резонансе и случайном входе.
TEST(test_vfilt_svf_bounded)
{
    static const int modes[] = {ACID_VFILT_SVF_LP, ACID_VFILT_SVF_BP, ACID_VFILT_SVF_HP};
    for (size_t m = 0; m < sizeof modes / sizeof modes[0]; m++) {
        acid_vfilt_t vf;
        acid_vfilt_init(&vf, modes[m]);
        acid_vfilt_prep_svf(&vf, acid_vfilt_svf_g(1200.0f, SR), 0.5f);
        static float buf[64];
        uint32_t seed = 999;
        int finite = 1;
        float peak = 0.0f;
        for (int c = 0; c < 600; c++) {
            for (int i = 0; i < 64; i++) {
                seed = seed * 1664525u + 1013904223u;
                buf[i] = ((float)(seed >> 8) / 16777216.0f * 2.0f - 1.0f) * 1.5f;
            }
            acid_vfilt_run(&vf, buf, 64);
            for (int i = 0; i < 64; i++) {
                if (!isfinite(buf[i])) {
                    finite = 0;
                }
                float a = fabsf(buf[i]);
                peak = a > peak ? a : peak;
            }
        }
        CHECK(finite);
        CHECK(peak < 10.0f);
        CHECK(!acid_vfilt_quiet(&vf, 1e-6f) || peak < 1e-6f);
    }
}

int main(void)
{
    RUN(test_ladder_passes_low);
    RUN(test_ladder_cuts_high);
    RUN(test_ladder_resonance_peak);
    RUN(test_ladder_self_oscillates_above_1);
    RUN(test_ladder_stable_max_res);
    RUN(test_ladder_tick_matches_reference);
    RUN(test_vfilt_bypass_bit_exact);
    RUN(test_vfilt_303_matches_ladder_tick);
    RUN(test_vfilt_decay_matches_env);
    RUN(test_vfilt_svf_modes);
    RUN(test_vfilt_svf_bounded);
    TEST_MAIN_END();
}
