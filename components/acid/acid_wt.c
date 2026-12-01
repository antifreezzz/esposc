#include "acid_wt.h"

#include <math.h>
#include <string.h>

#include "pl_wt.h"

#define WAVE_LEN (ACID_WT_POINTS + 4) // 128 точек и 4 стража для Hermite

static const uint8_t MAGIC[4] = {'W', 'T', '1', 1};

// Скретч сборки статикой, не на стеке: задача синта держит стек 4096 Б.
static float s_w[ACID_WT_POINTS];
static float s_acc[ACID_WT_POINTS];
static int16_t s_out[WAVE_LEN];

void acid_wt_init(acid_wt_t *w)
{
    memset(w, 0, sizeof *w);
    pl_wt_init(w->pt);
    w->save = 0;
}

int acid_wt_set(acid_wt_t *w, int cell, const uint8_t pts[ACID_WT_POINTS])
{
    if (!w || !pts || cell < 0 || cell >= ACID_WT_CELLS) {
        return 0;
    }
    if (memcmp(w->pt[cell], pts, ACID_WT_POINTS) != 0) {
        memcpy(w->pt[cell], pts, ACID_WT_POINTS);
        w->save = 1;
    }
    return 1;
}

int acid_wt_take_save(acid_wt_t *w)
{
    int s = w->save;
    w->save = 0;
    return s;
}

size_t acid_wt_export(const acid_wt_t *w, void *buf, size_t cap)
{
    if (!w || !buf || cap < ACID_WT_BLOB) {
        return 0;
    }
    uint8_t *b = buf;
    memcpy(b, MAGIC, sizeof MAGIC);
    memcpy(b + sizeof MAGIC, w->pt, sizeof w->pt);
    return ACID_WT_BLOB;
}

int acid_wt_import(acid_wt_t *w, const void *buf, size_t len)
{
    const uint8_t *b = buf;
    if (!w || !b || len != ACID_WT_BLOB || memcmp(b, MAGIC, sizeof MAGIC) != 0) {
        return 0;
    }
    memcpy(w->pt, b + sizeof MAGIC, sizeof w->pt);
    w->save = 0;
    return 1;
}

// Нормализация одной волны в ±1 без постоянной составляющей и интеграл с шагом 1024 (как у Plaits).
static void build_one(const uint8_t src[ACID_WT_POINTS], int16_t out[WAVE_LEN])
{
    float mean = 0.0f;
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        s_w[i] = ((float)src[i] - 128.0f) * (1.0f / 127.0f);
        mean += s_w[i];
    }
    mean *= 1.0f / (float)ACID_WT_POINTS;
    float peak = 0.0f;
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        s_w[i] -= mean;
        float a = fabsf(s_w[i]);
        if (a > peak) {
            peak = a;
        }
    }
    if (peak > 1e-6f) {
        float inv = 1.0f / peak;
        for (int i = 0; i < ACID_WT_POINTS; i++) {
            s_w[i] *= inv;
        }
    }

    float acc = 0.0f, acc_mean = 0.0f;
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        acc += s_w[i] * 1024.0f;
        s_acc[i] = acc;
        acc_mean += acc;
    }
    acc_mean *= 1.0f / (float)ACID_WT_POINTS;
    float max_a = 0.0f;
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        s_acc[i] -= acc_mean;
        float a = fabsf(s_acc[i]);
        if (a > max_a) {
            max_a = a;
        }
    }
    float scale = max_a > 30000.0f ? 30000.0f / max_a : 1.0f;
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        float v = s_acc[i] * scale;
        out[i] = (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
    }
    for (int i = 0; i < 4; i++) {
        out[ACID_WT_POINTS + i] = out[i];
    }
}

void acid_wt_osc_build_cell(const acid_wt_t *w, int cell, uint8_t *tables)
{
    if (!w || !tables || cell < 0 || cell >= ACID_WT_CELLS) {
        return;
    }
    build_one(w->pt[cell], s_out);
    memcpy(tables + (size_t)cell * ACID_WT_OSC_WAVE, s_out, sizeof s_out);
}

void acid_wt_osc_build(const acid_wt_t *w, uint8_t *tables)
{
    for (int c = 0; c < ACID_WT_CELLS; c++) {
        acid_wt_osc_build_cell(w, c, tables);
    }
}
