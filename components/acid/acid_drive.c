#include "acid_drive.h"

#include <math.h>
#include <string.h>

#include "acid_math.h"

#define PI_F 3.14159265f
#define XOVER_HZ 120.0f  // ниже - чистый саб
#define XOVER_K 1.41421356f
#define BIAS 0.3f        // асимметрия первой ступени: чётные обертоны, «тёплый» край
#define BP_K 0.35f       // 1/Q полосового тона
#define PEAK 0.5f        // подъём полосы тона в сигнале второй ступени
#define LOOP_MAX 1.6f    // усиление петли воя на правом краю: выше 1 заводится сам
#define ENV_K 20.0f      // вход тише 1/ENV_K - петля воя слабеет
#define ENV_S 0.1f       // спад огибающей входа
#define DRIVE_SMOOTH_S 0.005f // сглаживание ручек и вход/выход перегруза

static inline float drive_smooth_step(float cur, float target, float coef)
{
    float d = target - cur;
    return fabsf(d) < 1e-5f ? target : cur + d * coef;
}

// Полуполосный фильтр 2x (15 точек, Кайзер beta 4): нечётные отводы, центр 0.5.
#define HB0 0.30680044f
#define HB1 -0.07615580f
#define HB2 0.02337306f
#define HB3 -0.00401770f

static float expo(int v, float a, float b)
{
    return a * powf(b / a, (float)v / 127.0f);
}

// Коэффициенты TPT SVF: деление только тут, на управляющей частоте или при повороте ручки.
static void svf_set(acid_svf_t *f, float g, float k)
{
    f->g = g;
    f->k = k;
    f->a1 = 1.0f / (1.0f + g * (g + k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}

// Сэмпл SVF с готовыми коэффициентами, на месте: вызов функции из другого файла на каждый сэмпл стоил дорого.
// Возвращает полосу, в *lp - ФНЧ; ФВЧ = in - k * полоса - ФНЧ.
static inline float svf_run(acid_svf_t *f, float in, float *lp)
{
    float v3 = in - f->ic2;
    float v1 = f->a1 * f->ic1 + f->a2 * v3;
    float v2 = f->ic2 + f->a2 * f->ic1 + f->a3 * v3;
    f->ic1 = 2.0f * v1 - f->ic1;
    f->ic2 = 2.0f * v2 - f->ic2;
    *lp = v2;
    return v1;
}

static inline float svf_hp(acid_svf_t *f, float in)
{
    float lp, bp = svf_run(f, in, &lp);
    return in - f->k * bp - lp;
}

// Мягкий ограничитель: x - 4/27 x^3, ровно +-1 за |x| >= 1.5, наклон 1 в нуле.
static inline float clip(float x)
{
    x = x > 1.5f ? 1.5f : (x < -1.5f ? -1.5f : x);
    return x - 0.14814815f * x * x * x;
}

// Антипроизводная clip для ADAA1: чётная, непрерывная, за порогом +-1.5 линейная.
static inline float clip_f(float x)
{
    if (x > 1.5f) {
        return x - 0.5625f;
    }
    if (x < -1.5f) {
        return -x - 0.5625f;
    }
    float x2 = x * x;
    return 0.5f * x2 - x2 * x2 * (1.0f / 27.0f);
}

// ADAA1 без деления на каждом сэмпле: разность антипроизводных делится аналитически.
// Вне [x-prev] у обоих отсчётов в линейной зоне - просто (x+p)*(0.5 - (x^2+p^2)/27).
// Оба за одним порогом - +-1. При пересечении порога или малом шаге - безопасный запасной путь.
static inline float clip_adaa1(float *px, float *pf, float x)
{
    float p = *px;
    float fp = *pf;
    float fx = clip_f(x);
    *px = x;
    *pf = fx;
    if (x > 1.5f && p > 1.5f) {
        return 1.0f;
    }
    if (x < -1.5f && p < -1.5f) {
        return -1.0f;
    }
    float dx = x - p;
    if (fabsf(dx) < 1e-4f) {
        return clip(0.5f * (x + p)); // 0/0: середина вместо скачка
    }
    if (x >= -1.5f && x <= 1.5f && p >= -1.5f && p <= 1.5f) {
        return (x + p) * (0.5f - (x * x + p * p) * (1.0f / 27.0f));
    }
    float y = (fx - fp) * acid_rcp(dx); // редкое пересечение порога +-1.5
    return y > 1.0f ? 1.0f : (y < -1.0f ? -1.0f : y);
}

// Сэмпл SVF с готовыми коэффициентами и состоянием в локальных переменных куска.
static inline float svf_run_l(float in, float *ic1, float *ic2, float a1, float a2, float a3, float *lp)
{
    float v3 = in - *ic2;
    float v1 = a1 * *ic1 + a2 * v3;
    float v2 = *ic2 + a2 * *ic1 + a3 * v3;
    *ic1 = 2.0f * v1 - *ic1;
    *ic2 = 2.0f * v2 - *ic2;
    *lp = v2;
    return v1;
}

static inline float svf_hp_l(float in, float *ic1, float *ic2, float a1, float a2, float a3, float k)
{
    float lp, bp = svf_run_l(in, ic1, ic2, a1, a2, a3, &lp);
    return in - k * bp - lp;
}

// Две нелинейные ступени с ADAA1 и полосовым; петля воя - простой клип. Состояние в локальных переменных куска.
static inline float stages_l(float u, float howl, float pre_s, float c_bias, float post_s, float *ic1, float *ic2,
                             float a1, float a2, float a3, float *fb, float *x1, float *f1, float *x2, float *f2)
{
    float a = clip_adaa1(x1, f1, pre_s * u + BIAS) - c_bias;
    float lp, bp = svf_run_l(a + howl * *fb, ic1, ic2, a1, a2, a3, &lp);
    *fb = clip(bp);
    return clip_adaa1(x2, f2, (a + PEAK * bp) * post_s);
}

void acid_drive_init(acid_drive_t *d, float sr)
{
    memset(d, 0, sizeof *d);
    acid_drive_set_rate(d, sr);
    d->c_bias = clip(BIAS);
    d->adaa1_x = BIAS; // тишина на входе остаётся ровно нулём (clip(BIAS) - c_bias)
    d->adaa1_f = clip_f(BIAS);
    d->adaa2_x = 0.0f;
    d->adaa2_f = 0.0f;
    acid_drive_set(d, 0, 64, 0);
    acid_drive_pitch(d, 110.0f);
    d->quiet = ACID_DRIVE_SLEEP;
}

void acid_drive_set_rate(acid_drive_t *d, float sr)
{
    d->sr = sr;
    float g_x = tanf(PI_F * XOVER_HZ / sr);
    svf_set(&d->xover, g_x, XOVER_K);
    svf_set(&d->sub_lp, g_x, XOVER_K);
    svf_set(&d->post_hp, g_x, XOVER_K);
    d->env_rel = expf(-1.0f / (ENV_S * sr));
    d->smooth = 1.0f - expf(-1.0f / (DRIVE_SMOOTH_S * sr));
    d->wet_step = 1.0f / (DRIVE_SMOOTH_S * sr);
}

void acid_drive_set(acid_drive_t *d, int drive, int tone, int howl)
{
    d->drive = drive;
    d->tone = tone;
    d->howl = howl;
    d->pre = expo(drive, 0.5f, 10.0f); // обертоны растут по всему ходу, справа почти меандр
    d->post = expo(drive, 1.0f, 6.0f);
    d->makeup = 0.35f + 1.5f * expf(-(float)drive / 20.0f); // громкость ровная по ходу ручки (замер на синусе)
    d->harm = expo(tone, 1.0f, 16.0f);
    // Усиление петли на частоте тона: howl_g / BP_K (пик полосового 1/k); правый край - LOOP_MAX.
    d->howl_g = (float)howl / 127.0f * LOOP_MAX * BP_K;
    if (d->wet == 0.0f) {
        d->pre_s = d->pre;
        d->post_s = d->post;
        d->makeup_s = d->makeup;
        d->howl_s = d->howl_g;
    }
}

void acid_drive_pitch(acid_drive_t *d, float note_hz)
{
    float f = note_hz * d->harm, max_f = 0.45f * d->sr;
    f = f > max_f ? max_f : f;
    float g = acid_tan(PI_F * f / (2.0f * d->sr)); // полосовой работает на двойной частоте
    if (g != d->bp.g) {
        svf_set(&d->bp, g, BP_K);
    }
}

// Обе ступени на двойной частоте. Петля воя замкнута вокруг полосового через свой ограничитель, а не через
// вторую ступень: в насыщении у той наклон ~0 и свист бы не завёлся. Полосовой с петлёй - генератор на тоне,
// его раскачивает первая ступень, амплитуду держит ограничитель. Первая ступень - тот же кубический
// ограничитель со смещением (tanh через обратную величину стоил вдвое дороже).
static inline float stages(acid_drive_t *d, float u, float howl)
{
    float a = clip_adaa1(&d->adaa1_x, &d->adaa1_f, d->pre_s * u + BIAS) - d->c_bias;
    float lp, bp = svf_run(&d->bp, a + howl * d->fb, &lp);
    d->fb = clip(bp);
    return clip_adaa1(&d->adaa2_x, &d->adaa2_f, (a + PEAK * bp) * d->post_s);
}

// Сон: состояние фильтров и истории как после init, ручки и коэффициенты остаются.
static void drive_sleep(acid_drive_t *d)
{
    d->xover.ic1 = d->xover.ic2 = d->sub_lp.ic1 = d->sub_lp.ic2 = 0.0f;
    d->post_hp.ic1 = d->post_hp.ic2 = d->bp.ic1 = d->bp.ic2 = 0.0f;
    memset(d->sub_d, 0, sizeof d->sub_d);
    memset(d->up, 0, sizeof d->up);
    memset(d->dn, 0, sizeof d->dn);
    memset(d->dn_even, 0, sizeof d->dn_even);
    d->fb = d->env = 0.0f;
    d->adaa1_x = BIAS;
    d->adaa1_f = clip_f(BIAS);
    d->adaa2_x = 0.0f;
    d->adaa2_f = 0.0f;
    d->pos = 0;
    d->wet = 0.0f;
    d->quiet = ACID_DRIVE_SLEEP;
    d->pre_s = d->pre;
    d->post_s = d->post;
    d->makeup_s = d->makeup;
    d->howl_s = d->howl_g;
}

float acid_drive_run(acid_drive_t *d, float x)
{
    if (x == 0.0f) {
        if (d->quiet >= ACID_DRIVE_SLEEP) {
            if (d->drive == 0) {
                d->wet = 0.0f;
            }
            return 0.0f;
        }
        if (++d->quiet == ACID_DRIVE_SLEEP) {
            drive_sleep(d);
            return 0.0f;
        }
    } else {
        d->quiet = 0;
    }
    if (d->drive > 0) {
        if (d->wet < 1.0f) {
            d->wet += d->wet_step;
            if (d->wet > 1.0f) {
                d->wet = 1.0f;
            }
        }
    } else {
        d->wet -= d->wet_step;
        if (d->wet <= 0.0f) {
            drive_sleep(d);
            return x;
        }
    }
    if (d->pre_s != d->pre) {
        d->pre_s = drive_smooth_step(d->pre_s, d->pre, d->smooth);
    }
    if (d->post_s != d->post) {
        d->post_s = drive_smooth_step(d->post_s, d->post, d->smooth);
    }
    if (d->makeup_s != d->makeup) {
        d->makeup_s = drive_smooth_step(d->makeup_s, d->makeup, d->smooth);
    }
    if (d->howl_s != d->howl_g) {
        d->howl_s = drive_smooth_step(d->howl_s, d->howl_g, d->smooth);
    }
    // Раздел Линквица-Райли 4-го порядка: саб - два ФНЧ, верх - ФВЧ до перегруза и ФВЧ после. Без перегруза
    // сумма ровная по громкости, а искажённые остатки саба срезает второй ФВЧ.
    float lp1, bp1 = svf_run(&d->xover, x, &lp1);
    float hi = x - XOVER_K * bp1 - lp1;
    float sub;
    svf_run(&d->sub_lp, lp1, &sub);

    float ax = x < 0.0f ? -x : x;
    d->env = ax > d->env ? ax : d->env * d->env_rel;
    float gate = d->env * ENV_K;
    gate = gate > 1.0f ? 1.0f : gate;
    float howl = d->howl_s * gate;

    // История кольцом удвоенной длины: окно из 8 подряд без сдвига массива.
    int i = d->pos;
    d->sub_d[i] = sub; // саб ждёт верх: оверсемплинг задерживает его на 7 сэмплов
    sub = d->sub_d[(i + 1) & (ACID_DRIVE_OS_HIST - 1)];
    d->pos = (i + 1) & (ACID_DRIVE_OS_HIST - 1);
    float *u = d->up + i + 1, *o = d->dn + i + 1; // u[0..7] - от старого к новому
    d->up[i] = d->up[i + ACID_DRIVE_OS_HIST] = hi;

    // Вверх полуполосным (задержка 4 сэмпла): чётный - сам сэмпл, нечётный - середина.
    float even = stages(d, u[3], howl);
    float mid = 2.0f * (HB0 * (u[3] + u[4]) + HB1 * (u[2] + u[5]) + HB2 * (u[1] + u[6]) + HB3 * (u[0] + u[7]));
    d->dn[i] = d->dn[i + ACID_DRIVE_OS_HIST] = stages(d, mid, howl);
    // Вниз полуполосным (ещё 3 сэмпла): чётный из линии задержки, нечётные соседи.
    float ec = d->dn_even[i & 3];
    d->dn_even[(i + 3) & 3] = even;
    float y = 0.5f * ec + HB0 * (o[4] + o[3]) + HB1 * (o[5] + o[2]) + HB2 * (o[6] + o[1]) + HB3 * (o[7] + o[0]);

    // Второй ФВЧ раздела: срезает то, что перегруз сделал из остатков саба, и постоянку асимметрии.
    float out = sub + d->makeup_s * svf_hp(&d->post_hp, y);
    return d->wet < 1.0f ? x + d->wet * (out - x) : out;
}

// Куском: состояние в локальных переменных, буфер не алиасит перегруз. Арифметика и порядок операций те же,
// что в acid_drive_run и drive_sleep, поэтому на каждом сэмпле выход и состояние бит в бит совпадают.
void acid_drive_run_n(acid_drive_t *d, float * restrict buf, int n)
{
    int pos = d->pos, quiet = d->quiet;
    float wet = d->wet;
    float pre_s = d->pre_s, post_s = d->post_s, makeup_s = d->makeup_s, howl_s = d->howl_s;
    float env = d->env, fb = d->fb;
    float a1x = d->adaa1_x, a1f = d->adaa1_f, a2x = d->adaa2_x, a2f = d->adaa2_f;
    float xover_ic1 = d->xover.ic1, xover_ic2 = d->xover.ic2;
    float sub_ic1 = d->sub_lp.ic1, sub_ic2 = d->sub_lp.ic2;
    float post_ic1 = d->post_hp.ic1, post_ic2 = d->post_hp.ic2;
    float bp_ic1 = d->bp.ic1, bp_ic2 = d->bp.ic2;
    float xover_a1 = d->xover.a1, xover_a2 = d->xover.a2, xover_a3 = d->xover.a3;
    float sub_a1 = d->sub_lp.a1, sub_a2 = d->sub_lp.a2, sub_a3 = d->sub_lp.a3;
    float post_a1 = d->post_hp.a1, post_a2 = d->post_hp.a2, post_a3 = d->post_hp.a3, post_k = d->post_hp.k;
    float bp_a1 = d->bp.a1, bp_a2 = d->bp.a2, bp_a3 = d->bp.a3;
    const int drive = d->drive;
    const float pre = d->pre, post = d->post, makeup = d->makeup, howl_g = d->howl_g;
    const float smooth = d->smooth, wet_step = d->wet_step, env_rel = d->env_rel, c_bias = d->c_bias;

    for (int s = 0; s < n; s++) {
        float x = buf[s];
        if (x == 0.0f) {
            if (quiet >= ACID_DRIVE_SLEEP) {
                if (drive == 0) {
                    wet = 0.0f;
                }
                buf[s] = 0.0f;
                continue;
            }
            if (++quiet == ACID_DRIVE_SLEEP) {
                xover_ic1 = xover_ic2 = sub_ic1 = sub_ic2 = 0.0f;
                post_ic1 = post_ic2 = bp_ic1 = bp_ic2 = 0.0f;
                memset(d->sub_d, 0, sizeof d->sub_d);
                memset(d->up, 0, sizeof d->up);
                memset(d->dn, 0, sizeof d->dn);
                memset(d->dn_even, 0, sizeof d->dn_even);
                fb = env = 0.0f;
                a1x = BIAS;
                a1f = clip_f(BIAS);
                a2x = 0.0f;
                a2f = 0.0f;
                pos = 0;
                wet = 0.0f;
                quiet = ACID_DRIVE_SLEEP;
                pre_s = pre;
                post_s = post;
                makeup_s = makeup;
                howl_s = howl_g;
                buf[s] = 0.0f;
                continue;
            }
        } else {
            quiet = 0;
        }
        if (drive > 0) {
            if (wet < 1.0f) {
                wet += wet_step;
                if (wet > 1.0f) {
                    wet = 1.0f;
                }
            }
        } else {
            wet -= wet_step;
            if (wet <= 0.0f) {
                xover_ic1 = xover_ic2 = sub_ic1 = sub_ic2 = 0.0f;
                post_ic1 = post_ic2 = bp_ic1 = bp_ic2 = 0.0f;
                memset(d->sub_d, 0, sizeof d->sub_d);
                memset(d->up, 0, sizeof d->up);
                memset(d->dn, 0, sizeof d->dn);
                memset(d->dn_even, 0, sizeof d->dn_even);
                fb = env = 0.0f;
                a1x = BIAS;
                a1f = clip_f(BIAS);
                a2x = 0.0f;
                a2f = 0.0f;
                pos = 0;
                wet = 0.0f;
                quiet = ACID_DRIVE_SLEEP;
                pre_s = pre;
                post_s = post;
                makeup_s = makeup;
                howl_s = howl_g;
                buf[s] = x;
                continue;
            }
        }
        if (pre_s != pre) {
            pre_s = drive_smooth_step(pre_s, pre, smooth);
        }
        if (post_s != post) {
            post_s = drive_smooth_step(post_s, post, smooth);
        }
        if (makeup_s != makeup) {
            makeup_s = drive_smooth_step(makeup_s, makeup, smooth);
        }
        if (howl_s != howl_g) {
            howl_s = drive_smooth_step(howl_s, howl_g, smooth);
        }
        float lp1;
        float bp1 = svf_run_l(x, &xover_ic1, &xover_ic2, xover_a1, xover_a2, xover_a3, &lp1);
        float hi = x - XOVER_K * bp1 - lp1;
        float sub;
        svf_run_l(lp1, &sub_ic1, &sub_ic2, sub_a1, sub_a2, sub_a3, &sub);

        float ax = x < 0.0f ? -x : x;
        env = ax > env ? ax : env * env_rel;
        float gate = env * ENV_K;
        gate = gate > 1.0f ? 1.0f : gate;
        float howl = howl_s * gate;

        int i = pos;
        d->sub_d[i] = sub;
        sub = d->sub_d[(i + 1) & (ACID_DRIVE_OS_HIST - 1)];
        pos = (i + 1) & (ACID_DRIVE_OS_HIST - 1);
        float *u = d->up + i + 1, *o = d->dn + i + 1;
        d->up[i] = d->up[i + ACID_DRIVE_OS_HIST] = hi;

        float even =
            stages_l(u[3], howl, pre_s, c_bias, post_s, &bp_ic1, &bp_ic2, bp_a1, bp_a2, bp_a3, &fb, &a1x, &a1f, &a2x, &a2f);
        float mid = 2.0f * (HB0 * (u[3] + u[4]) + HB1 * (u[2] + u[5]) + HB2 * (u[1] + u[6]) + HB3 * (u[0] + u[7]));
        d->dn[i] = d->dn[i + ACID_DRIVE_OS_HIST] =
            stages_l(mid, howl, pre_s, c_bias, post_s, &bp_ic1, &bp_ic2, bp_a1, bp_a2, bp_a3, &fb, &a1x, &a1f, &a2x,
                     &a2f);
        float ec = d->dn_even[i & 3];
        d->dn_even[(i + 3) & 3] = even;
        float y = 0.5f * ec + HB0 * (o[4] + o[3]) + HB1 * (o[5] + o[2]) + HB2 * (o[6] + o[1]) + HB3 * (o[7] + o[0]);

        float out = sub + makeup_s * svf_hp_l(y, &post_ic1, &post_ic2, post_a1, post_a2, post_a3, post_k);
        buf[s] = wet < 1.0f ? x + wet * (out - x) : out;
    }

    d->pos = pos;
    d->quiet = quiet;
    d->wet = wet;
    d->pre_s = pre_s;
    d->post_s = post_s;
    d->makeup_s = makeup_s;
    d->howl_s = howl_s;
    d->env = env;
    d->fb = fb;
    d->adaa1_x = a1x;
    d->adaa1_f = a1f;
    d->adaa2_x = a2x;
    d->adaa2_f = a2f;
    d->xover.ic1 = xover_ic1;
    d->xover.ic2 = xover_ic2;
    d->sub_lp.ic1 = sub_ic1;
    d->sub_lp.ic2 = sub_ic2;
    d->post_hp.ic1 = post_ic1;
    d->post_hp.ic2 = post_ic2;
    d->bp.ic1 = bp_ic1;
    d->bp.ic2 = bp_ic2;
}
