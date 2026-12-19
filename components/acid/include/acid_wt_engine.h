#pragma once

#include <stdint.h>

#include "acid_math.h"
#include "acid_wt.h"

// Нативный C-движок DRAW (тип 26): 2D-вейвтейбл 4x4 поверх 16 интегрированных волн
// (132 int16 на волну: 128 точек и 4 стража Hermite, формат acid_wt_osc_build).
// Билинейный морфинг по X/Y (WAVE X / WAVE Y), гладкий wavefolder (FOLD), антиалиасный
// однополюсник на производной интеграла и плавная подстройка параметров.
// Ноль malloc, локов и логов; в сэмпле нет libm и делений (только acid_rcp).
// Состояние маленькое и живёт прямо в acid_voice_t.

#define ACID_WT_ENGINE_GRID 4
#define ACID_WT_ENGINE_WAVE (ACID_WT_POINTS + 4) // 132 int16: 128 точек + 4 стража Hermite
#define ACID_WT_ENGINE_TABLES_SIZE (ACID_WT_CELLS * ACID_WT_ENGINE_WAVE * (int)sizeof(int16_t))

typedef struct {
    float phase;      // фаза 0..1
    float f0;         // текущая нормированная частота (циклов на сэмпл)
    float x, y;       // сглаженные координаты 0..3 по сетке 4x4
    float fold;       // сглаженный wavefolder 0..1
    float lp;         // сглаженная производная интеграла
    float gain;       // нормировка производной при текущей f0
    float gain_f0;    // f0, для которой посчитан gain
    float prev_w00, prev_w10, prev_w01, prev_w11; // прошлые углы для производной
    int prev_x0, prev_y0;
    float last_out;
    float dc_err;     // выравнивание скачка при правке таблицы
    uint32_t tables_rev;
    uint8_t primed;
    uint8_t edit_snap;
} acid_wt_engine_t;

// Общие таблицы всех голосов (16 волн по 132 int16, буфер выровнять на 4).
// NULL - встроенные углы SIN/TRI/SAW/SQR. Звать в фазе событий: счётчик ревизии
// заставляет голоса плавно подхватить новую форму без щелчка.
extern const uint8_t *acid_wt_engine_tables_cur;
extern uint32_t acid_wt_engine_tables_rev;
extern const int16_t acid_wt_engine_default_tables[ACID_WT_CELLS * ACID_WT_ENGINE_WAVE];

void acid_wt_engine_init(acid_wt_engine_t *e);
// Сброс сглаживания и стражей без сброса фазы: смена типа не щёлкает.
void acid_wt_engine_reset(acid_wt_engine_t *e);
void acid_wt_engine_set_tables(const uint8_t *tables);
// Отметить, что содержимое таблиц изменилось (например, собрана одна ячейка на месте).
void acid_wt_engine_reload(void);

// Эрмит интерполяция интегрированной таблицы (та же формула, что у Plaits DrawEngine):
// читает 4 точки начиная с index_integral, 4 стража закрывают хвост таблицы.
static inline float acid_wt_hermite(const int16_t *table, int index_integral, float f)
{
    const float xm1 = (float)table[index_integral];
    const float x0 = (float)table[index_integral + 1];
    const float x1 = (float)table[index_integral + 2];
    const float x2 = (float)table[index_integral + 3];
    const float c = (x1 - xm1) * 0.5f;
    const float v = x0 - x1;
    const float w = c + v;
    const float a = w + v + (x2 - x0) * 0.5f;
    const float b_neg = w + a;
    return (((a * f) - b_neg) * f + c) * f + x0;
}

// Гладкий периодический wavefolder: треугольник плюс кубический полином, без libm и делений.
static inline float acid_wt_fold(float u)
{
    float t = u * 0.25f + 0.25f;
    int ti = (int)t;
    if (t < 0.0f && (float)ti != t) {
        ti -= 1;
    }
    t -= (float)ti;
    float d = t - 0.5f;
    float ad = d < 0.0f ? -d : d;
    float tri = 1.0f - 4.0f * ad;
    return tri * (1.5f - 0.5f * tri * tri);
}

// Один сэмпл. f0 - нормированная частота (циклов на сэмпл), timbre/morph/harmonics - 0..1.
static inline void acid_wt_engine_tick(acid_wt_engine_t *e, float target_f0, float timbre, float morph,
                                        float harmonics, float *out)
{
    const int16_t *w = acid_wt_engine_tables_cur ? (const int16_t *)acid_wt_engine_tables_cur
                                                 : acid_wt_engine_default_tables;
    if (e->tables_rev != acid_wt_engine_tables_rev) {
        e->tables_rev = acid_wt_engine_tables_rev;
        e->prev_x0 = -1;
        e->prev_y0 = -1;
        if (e->primed) {
            e->edit_snap = 1;
        }
    }

    if (target_f0 < 1e-6f) {
        target_f0 = 1e-6f;
    } else if (target_f0 > 0.45f) {
        target_f0 = 0.45f;
    }
    float target_x = timbre * 3.0f;
    if (target_x < 0.0f) {
        target_x = 0.0f;
    } else if (target_x > 3.0f) {
        target_x = 3.0f;
    }
    float target_y = morph * 3.0f;
    if (target_y < 0.0f) {
        target_y = 0.0f;
    } else if (target_y > 3.0f) {
        target_y = 3.0f;
    }
    float target_fold = harmonics;
    if (target_fold < 0.0f) {
        target_fold = 0.0f;
    } else if (target_fold > 1.0f) {
        target_fold = 1.0f;
    }

    if (!e->primed) {
        e->f0 = target_f0;
        e->x = target_x;
        e->y = target_y;
        e->fold = target_fold;
        e->gain = acid_rcp(e->f0 * 131072.0f) * (0.95f - e->f0);
        e->gain_f0 = e->f0;
        e->primed = 1;
    }

    // Плавная подстройка частоты: один и тот же шаг на сэмпл независимо от размера куска.
    if (e->f0 != target_f0) {
        float d = target_f0 - e->f0;
        float a = d < 0.0f ? -d : d;
        e->f0 = a < 1e-5f ? target_f0 : e->f0 + d * 0.125f;
    }
    if (e->f0 != e->gain_f0) {
        e->gain = acid_rcp(e->f0 * 131072.0f) * (0.95f - e->f0);
        e->gain_f0 = e->f0;
    }
    // Морфинг X/Y и сгиб: ~10 мс на 48 кГц, как у прежнего DrawEngine.
    if (e->x != target_x) {
        float d = target_x - e->x;
        float a = d < 0.0f ? -d : d;
        e->x = a < 1e-5f ? target_x : e->x + d * 0.002f;
    }
    if (e->y != target_y) {
        float d = target_y - e->y;
        float a = d < 0.0f ? -d : d;
        e->y = a < 1e-5f ? target_y : e->y + d * 0.002f;
    }
    if (e->fold != target_fold) {
        float d = target_fold - e->fold;
        float a = d < 0.0f ? -d : d;
        e->fold = a < 1e-5f ? target_fold : e->fold + d * 0.002f;
    }

    const float f0 = e->f0;
    const float prev_phase = e->phase;
    e->phase += f0;
    if (e->phase >= 1.0f) {
        e->phase -= 1.0f;
    }

    int x0 = (int)e->x;
    if (x0 < 0) {
        x0 = 0;
    } else if (x0 > ACID_WT_ENGINE_GRID - 1) {
        x0 = ACID_WT_ENGINE_GRID - 1;
    }
    int x1 = x0 + 1 < ACID_WT_ENGINE_GRID ? x0 + 1 : ACID_WT_ENGINE_GRID - 1;
    float xf = e->x - (float)x0;
    int y0 = (int)e->y;
    if (y0 < 0) {
        y0 = 0;
    } else if (y0 > ACID_WT_ENGINE_GRID - 1) {
        y0 = ACID_WT_ENGINE_GRID - 1;
    }
    int y1 = y0 + 1 < ACID_WT_ENGINE_GRID ? y0 + 1 : ACID_WT_ENGINE_GRID - 1;
    float yf = e->y - (float)y0;

    if (x0 != e->prev_x0 || y0 != e->prev_y0) {
        // При смене ячейки прошлые углы берём из новой ячейки на прошлой фазе.
        const float p = prev_phase * (float)ACID_WT_POINTS;
        int pi = (int)p;
        if (pi < 0) {
            pi = 0;
        } else if (pi > ACID_WT_POINTS - 1) {
            pi = ACID_WT_POINTS - 1;
        }
        const float pf = p - (float)pi;
        const int16_t *t00 = w + (size_t)(y0 * ACID_WT_ENGINE_GRID + x0) * ACID_WT_ENGINE_WAVE;
        const int16_t *t10 = w + (size_t)(y0 * ACID_WT_ENGINE_GRID + x1) * ACID_WT_ENGINE_WAVE;
        const int16_t *t01 = w + (size_t)(y1 * ACID_WT_ENGINE_GRID + x0) * ACID_WT_ENGINE_WAVE;
        const int16_t *t11 = w + (size_t)(y1 * ACID_WT_ENGINE_GRID + x1) * ACID_WT_ENGINE_WAVE;
        e->prev_w00 = acid_wt_hermite(t00, pi, pf);
        e->prev_w10 = acid_wt_hermite(t10, pi, pf);
        e->prev_w01 = acid_wt_hermite(t01, pi, pf);
        e->prev_w11 = acid_wt_hermite(t11, pi, pf);
        e->prev_x0 = x0;
        e->prev_y0 = y0;
    }

    const float p = e->phase * (float)ACID_WT_POINTS;
    int pi = (int)p;
    if (pi < 0) {
        pi = 0;
    } else if (pi > ACID_WT_POINTS - 1) {
        pi = ACID_WT_POINTS - 1;
    }
    const float pf = p - (float)pi;
    const int16_t *t00 = w + (size_t)(y0 * ACID_WT_ENGINE_GRID + x0) * ACID_WT_ENGINE_WAVE;
    const int16_t *t10 = w + (size_t)(y0 * ACID_WT_ENGINE_GRID + x1) * ACID_WT_ENGINE_WAVE;
    const int16_t *t01 = w + (size_t)(y1 * ACID_WT_ENGINE_GRID + x0) * ACID_WT_ENGINE_WAVE;
    const int16_t *t11 = w + (size_t)(y1 * ACID_WT_ENGINE_GRID + x1) * ACID_WT_ENGINE_WAVE;
    const float w00 = acid_wt_hermite(t00, pi, pf);
    const float w10 = acid_wt_hermite(t10, pi, pf);
    const float w01 = acid_wt_hermite(t01, pi, pf);
    const float w11 = acid_wt_hermite(t11, pi, pf);

    const float d00 = w00 - e->prev_w00;
    const float d10 = w10 - e->prev_w10;
    const float d01 = w01 - e->prev_w01;
    const float d11 = w11 - e->prev_w11;
    e->prev_w00 = w00;
    e->prev_w10 = w10;
    e->prev_w01 = w01;
    e->prev_w11 = w11;

    const float top = d00 + (d10 - d00) * xf;
    const float bot = d01 + (d11 - d01) * xf;
    const float d = top + (bot - top) * yf;

    float cutoff = (float)ACID_WT_POINTS * f0;
    if (cutoff > 1.0f) {
        cutoff = 1.0f;
    }
    const float in = d * e->gain;
    if (e->edit_snap) {
        e->lp = in;
    } else {
        e->lp += cutoff * (in - e->lp);
    }
    float s = e->lp;

    if (e->fold > 1e-5f) {
        const float fold_drive = 1.0f + e->fold * 5.0f;
        const float fold_wet = e->fold < 0.25f ? e->fold * 4.0f : 1.0f;
        const float folded = acid_wt_fold(s * fold_drive);
        s += (folded - s) * fold_wet;
    }

    if (e->edit_snap) {
        e->dc_err = e->last_out - s;
        e->edit_snap = 0;
    }
    if (e->dc_err != 0.0f) {
        s += e->dc_err;
        e->dc_err *= 0.985f;
        float a = e->dc_err < 0.0f ? -e->dc_err : e->dc_err;
        if (a < 1e-6f) {
            e->dc_err = 0.0f;
        }
    }
    e->last_out = s;
    *out = s;
}

// n сэмплов с постоянной нормированной частотой f0.
void acid_wt_engine_render(acid_wt_engine_t *e, float f0, float timbre, float morph, float harmonics, float *out,
                           int n);
// То же по частоте в Гц: частота делится на sr (на 24 кГц слой считает через slot_sr, не 48 кГц).
void acid_wt_engine_render_hz(acid_wt_engine_t *e, float hz, float sr, float timbre, float morph, float harmonics,
                              float *out, int n);
