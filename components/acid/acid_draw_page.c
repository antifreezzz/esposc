#include "acid_draw_page.h"

#include <math.h>
#include <string.h>

#define WAVE_LEN 132 // 128 точек и 4 стража для Hermite
#define MAP_LEN 64

// Скретч сборки - статикой, не на стеке: синт зовёт сборку из задачи с 4096 Б стека, а локальные массивы
// (было ~15.8 КБ) роняли прошивку по стеку. Зовётся только в фазе событий, когда рендер обоих ядер стоит.
static float s_base[ACID_DRAW_SLOTS][ACID_DRAW_POINTS];
static float s_fold[ACID_DRAW_SLOTS][ACID_DRAW_POINTS];
static float s_wave[ACID_DRAW_POINTS];
static float s_tmp[ACID_DRAW_POINTS];
static int16_t s_out[WAVE_LEN];

static void normalize(float w[ACID_DRAW_POINTS])
{
    float mean = 0.0f;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        mean += w[i];
    }
    mean *= 1.0f / (float)ACID_DRAW_POINTS;
    float peak = 0.0f;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        w[i] -= mean;
        float a = fabsf(w[i]);
        peak = a > peak ? a : peak;
    }
    if (peak > 1e-6f) {
        float k = 1.0f / peak;
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            w[i] *= k;
        }
    }
}

// Интеграл формы с шагом 1024: так у синуса выходит тот же размах, что у встроенных таблиц Plaits.
// Слишком большой размах (меандр) ужимается целиком, чтобы не резать int16.
static void integrate(const float w[ACID_DRAW_POINTS], int16_t *out)
{
    float acc = 0.0f, max = 0.0f;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        acc += w[i] * 1024.0f;
        s_tmp[i] = acc;
        float a = fabsf(acc);
        max = a > max ? a : max;
    }
    float scale = max > 30000.0f ? 30000.0f / max : 1.0f;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        out[i] = (int16_t)lrintf(s_tmp[i] * scale);
    }
    for (int i = 0; i < 4; i++) {
        out[ACID_DRAW_POINTS + i] = out[i];
    }
}

static void mix2(float dst[ACID_DRAW_POINTS], const float a[ACID_DRAW_POINTS], const float b[ACID_DRAW_POINTS],
                 float k)
{
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        dst[i] = a[i] + (b[i] - a[i]) * k;
    }
}

// Таблица волны k из массива форм: без смеси или пополам с соседней. Пишет сразу в страницу.
static void emit_wave(uint8_t *page, int k, const float (*src)[ACID_DRAW_POINTS], int from, int to)
{
    const float *w = src[from];
    if (from != to) {
        mix2(s_wave, src[from], src[to], 0.5f);
        w = s_wave;
    }
    integrate(w, s_out);
    memcpy(page + MAP_LEN + (size_t)k * WAVE_LEN * sizeof(int16_t), s_out, sizeof s_out);
}

void acid_draw_page_build(const acid_draw_t *d, uint8_t *page)
{
    for (int s = 0; s < ACID_DRAW_SLOTS; s++) {
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            s_base[s][i] = ((float)d->pt[s][i] - 128.0f) * (1.0f / 127.0f);
        }
        normalize(s_base[s]);
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            s_fold[s][i] = tanhf(s_base[s][i] * 2.5f) * (1.0f / tanhf(2.5f));
        }
        normalize(s_fold[s]);
    }

    memset(page, 0, ACID_DRAW_PAGE_SIZE);

    // 8 положений TIMBRE: U1, U1/U2, U2, U2/U3, U3, U3/U4, U4, U4.
    static const uint8_t CLEAN_FROM[8] = {0, 0, 1, 1, 2, 2, 3, 3};
    static const uint8_t CLEAN_TO[8] = {0, 1, 1, 2, 2, 3, 3, 3};
    for (int k = 0; k < 8; k++) {
        emit_wave(page, k, s_base, CLEAN_FROM[k], CLEAN_TO[k]);
    }
    // 7 сложенных: U1, U1/U2, U2, U2/U3, U3, U3/U4, U4.
    static const uint8_t FOLD_FROM[7] = {0, 0, 1, 1, 2, 2, 3};
    static const uint8_t FOLD_TO[7] = {0, 1, 1, 2, 2, 3, 3};
    for (int k = 0; k < 7; k++) {
        emit_wave(page, 8 + k, s_fold, FOLD_FROM[k], FOLD_TO[k]);
    }

    // Банк 3 (HARMONICS 0.5): X - тембр, Y - чистый/сложенный. Свои волны - индексы 192..206.
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int k = (y < 4 ? 0 : 8) + (x < 7 ? x : 6);
            page[y * 8 + x] = (uint8_t)(192 + k);
        }
    }
}
