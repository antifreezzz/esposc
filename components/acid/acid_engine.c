#include "acid_engine.h"

#include "acid_sched.h"

// Заглушка POLY VA/EP до этапов 4b/4c: движок молчит.
static int poly_stub_render(void *state, const acid_voice_ctl_t *ctl, float *out, int n)
{
    (void)state;
    (void)ctl;
    for (int i = 0; i < n; i++) {
        out[i] = 0.0f;
    }
    return 0;
}

// Адаптеры движков подключаются к ops по мере перевода голоса на общий тракт.
// Пока таблица несет метаданные типа и цену для планировщика; вызовы ops только куском.
#define ENGINE_META(tag_name, poly, vfilt, cost) \
    {                                           \
        .name = tag_name,                       \
        .is_poly = (poly),                      \
        .uses_vfilt = (vfilt),                  \
        .cost_us_48k = (cost),                  \
        .init = NULL,                           \
        .reset = NULL,                          \
        .set_rate = NULL,                       \
        .note_on = NULL,                        \
        .note_off = NULL,                       \
        .set_param = NULL,                      \
        .ctrl = NULL,                           \
        .render = NULL,                         \
    }

// Цены моделей Plaits 0..23, те же значения, что PLAITS_COST_US в acid_sched.c (сверяет host/test_slot).
// Индексы совпадают с номерами типов acid_synth.h: 0 - 303, 1..24 - Plaits 0..23, 25 - PETRI,
// 26 - DRAW, 27 - POLY VA, 28 - POLY EP; OFF (29) в таблице нет.
static const acid_engine_ops_t ENGINE_OPS[ACID_TYPES] = {
    [0] = ENGINE_META("303", 0, 1, ACID_303_COST_US),
    [1] = ENGINE_META("PLAITS 0", 0, 0, 334),
    [2] = ENGINE_META("PLAITS 1", 0, 0, 245),
    [3] = ENGINE_META("PLAITS 2", 0, 0, 326),
    [4] = ENGINE_META("PLAITS 3", 0, 0, 316),
    [5] = ENGINE_META("PLAITS 4", 0, 0, 319),
    [6] = ENGINE_META("PLAITS 5", 0, 0, 392),
    [7] = ENGINE_META("PLAITS 6", 0, 0, 292),
    [8] = ENGINE_META("PLAITS 7", 0, 0, 149),
    [9] = ENGINE_META("PLAITS 8", 0, 0, 178),
    [10] = ENGINE_META("PLAITS 9", 0, 0, 179),
    [11] = ENGINE_META("PLAITS 10", 0, 0, 214),
    [12] = ENGINE_META("PLAITS 11", 0, 0, 266),
    [13] = ENGINE_META("PLAITS 12", 0, 0, 314),
    [14] = ENGINE_META("PLAITS 13", 0, 0, 311),
    [15] = ENGINE_META("PLAITS 14", 0, 0, 297),
    [16] = ENGINE_META("PLAITS 15", 0, 0, 111),
    [17] = ENGINE_META("PLAITS 16", 0, 0, 239),
    [18] = ENGINE_META("PLAITS 17", 0, 0, 174),
    [19] = ENGINE_META("PLAITS 18", 0, 0, 325),
    [20] = ENGINE_META("PLAITS 19", 0, 0, 344),
    [21] = ENGINE_META("PLAITS 20", 0, 0, 537),
    [22] = ENGINE_META("PLAITS 21", 0, 0, 213),
    [23] = ENGINE_META("PLAITS 22", 0, 0, 211),
    [24] = ENGINE_META("PLAITS 23", 0, 0, 132),
    [25] = ENGINE_META("PETRI", 1, 1, PETRI_COST_US),
    [26] = ENGINE_META("DRAW", 0, 1, DRAW_COST_US),
    [27] = {.name = "POLY VA", .is_poly = 1, .uses_vfilt = 0, .cost_us_48k = 0, .render = poly_stub_render},
    [28] = {.name = "POLY EP", .is_poly = 1, .uses_vfilt = 0, .cost_us_48k = 0, .render = poly_stub_render},
};

const acid_engine_ops_t *acid_engine_get(int type)
{
    if (type < 0 || type >= ACID_TYPES) {
        return NULL;
    }
    return &ENGINE_OPS[type];
}
