#include "acid_engine.h"

#include "acid_sched.h"
#include "acid_osc.h"
#include "acid_poly_va.h"
#include "acid_poly_ep.h"

static void pva_init(void *st, float sr) { acid_poly_va_init(st, sr); }
static void pva_reset(void *st) { acid_poly_va_reset(st); }
static void pva_set_rate(void *st, float sr) { acid_poly_va_set_rate(st, sr); }
static void pva_note_on(void *st, int note, float vel, int accent, int legato)
{
    (void)legato;
    if (st) {
        acid_poly_va_note_on(st, note, acid_midi_to_hz(note), vel, accent);
    }
}
static void pva_note_off(void *st, int note)
{
    if (st) {
        acid_poly_va_note_off(st, note);
    }
}
static void pva_set_param(void *st, int id, uint8_t raw)
{
    if (st) {
        acid_poly_va_set_param(st, id, raw);
    }
}
static int pva_render(void *st, const acid_voice_ctl_t *ctl, float *out, int n)
{
    (void)ctl;
    return acid_poly_va_render(st, out, n);
}
static void pep_init(void *st, float sr) { acid_poly_ep_init(st, sr); }
static void pep_reset(void *st) { acid_poly_ep_reset(st); }
static void pep_set_rate(void *st, float sr) { acid_poly_ep_set_rate(st, sr); }
static void pep_note_on(void *st, int note, float vel, int accent, int legato)
{
    (void)legato;
    if (st) {
        acid_poly_ep_note_on(st, note, acid_midi_to_hz(note), vel, accent);
    }
}
static void pep_note_off(void *st, int note)
{
    if (st) {
        acid_poly_ep_note_off(st, note);
    }
}
static void pep_set_param(void *st, int id, uint8_t raw)
{
    if (st) {
        acid_poly_ep_set_param(st, id, raw);
    }
}
static int pep_render(void *st, const acid_voice_ctl_t *ctl, float *out, int n)
{
    (void)ctl;
    return acid_poly_ep_render(st, out, n);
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
    [27] = {.name = "POLY VA", .is_poly = 1, .uses_vfilt = 0, .cost_us_48k = POLY_VA_COST_US, .init = pva_init,
            .reset = pva_reset, .set_rate = pva_set_rate, .note_on = pva_note_on, .note_off = pva_note_off,
            .set_param = pva_set_param, .render = pva_render},
    [28] = {.name = "POLY EP", .is_poly = 1, .uses_vfilt = 0, .cost_us_48k = POLY_EP_COST_US, .init = pep_init,
            .reset = pep_reset, .set_rate = pep_set_rate, .note_on = pep_note_on, .note_off = pep_note_off,
            .set_param = pep_set_param, .render = pep_render},
};

const acid_engine_ops_t *acid_engine_get(int type)
{
    if (type < 0 || type >= ACID_TYPES) {
        return NULL;
    }
    return &ENGINE_OPS[type];
}
