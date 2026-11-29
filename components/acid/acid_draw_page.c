#include "acid_draw_page.h"

#include <math.h>
#include <string.h>

#define WAVE_LEN 132 // 128 точек и 4 стража для Hermite
#define MAP_LEN 64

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
    float acc = 0.0f, max = 0.0f, tmp[ACID_DRAW_POINTS];
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        acc += w[i] * 1024.0f;
        tmp[i] = acc;
        float a = fabsf(acc);
        max = a > max ? a : max;
    }
    float scale = max > 30000.0f ? 30000.0f / max : 1.0f;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        out[i] = (int16_t)lrintf(tmp[i] * scale);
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

static void copy(float dst[ACID_DRAW_POINTS], const float src[ACID_DRAW_POINTS])
{
    memcpy(dst, src, sizeof(float) * ACID_DRAW_POINTS);
}

void acid_draw_page_build(const acid_draw_t *d, uint8_t *page)
{
    float base[ACID_DRAW_SLOTS][ACID_DRAW_POINTS];
    float fold[ACID_DRAW_SLOTS][ACID_DRAW_POINTS];
    float clean[8][ACID_DRAW_POINTS];
    float folded[7][ACID_DRAW_POINTS];

    for (int s = 0; s < ACID_DRAW_SLOTS; s++) {
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            base[s][i] = ((float)d->pt[s][i] - 128.0f) * (1.0f / 127.0f);
        }
        normalize(base[s]);
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            fold[s][i] = tanhf(base[s][i] * 2.5f) * (1.0f / tanhf(2.5f));
        }
        normalize(fold[s]);
    }

    // 8 положений TIMBRE: U1, U1/U2, U2, U2/U3, U3, U3/U4, U4, U4.
    copy(clean[0], base[0]);
    mix2(clean[1], base[0], base[1], 0.5f);
    copy(clean[2], base[1]);
    mix2(clean[3], base[1], base[2], 0.5f);
    copy(clean[4], base[2]);
    mix2(clean[5], base[2], base[3], 0.5f);
    copy(clean[6], base[3]);
    copy(clean[7], base[3]);

    copy(folded[0], fold[0]);
    mix2(folded[1], fold[0], fold[1], 0.5f);
    copy(folded[2], fold[1]);
    mix2(folded[3], fold[1], fold[2], 0.5f);
    copy(folded[4], fold[2]);
    mix2(folded[5], fold[2], fold[3], 0.5f);
    copy(folded[6], fold[3]);

    memset(page, 0, ACID_DRAW_PAGE_SIZE);
    int16_t tab[ACID_DRAW_PAGE_WAVES * WAVE_LEN];
    for (int k = 0; k < 8; k++) {
        integrate(clean[k], &tab[k * WAVE_LEN]);
    }
    for (int k = 0; k < 7; k++) {
        integrate(folded[k], &tab[(8 + k) * WAVE_LEN]);
    }
    memcpy(page + MAP_LEN, tab, sizeof tab);

    // Банк 3 (HARMONICS 0.5): X - тембр, Y - чистый/сложенный. Свои волны - индексы 192..206.
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int k = (y < 4 ? 0 : 8) + (x < 7 ? x : 6);
            page[y * 8 + x] = (uint8_t)(192 + k);
        }
    }
}
