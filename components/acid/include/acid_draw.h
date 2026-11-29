#pragma once
#include <stddef.h>
#include <stdint.h>

// Свои формы модуляторов MOD1..4: по 128 точек на модулятор, 128 - ноль.
// Те же формы идут в user-банк WAVETABLE (чистые и сложенные копии строит acid_draw_page).
// Живут вне acid_synth_t и acid_mod_t, как секвенсер и рисунки Grids.

#define ACID_DRAW_POINTS 128
#define ACID_DRAW_SLOTS 4
#define ACID_DRAW_PRESETS 4
#define ACID_DRAW_BLOB (4 + 1 + ACID_DRAW_SLOTS * ACID_DRAW_POINTS) // магия, used, точки

enum { ACID_DRAW_SIN, ACID_DRAW_TRI, ACID_DRAW_SAW, ACID_DRAW_SQR };

typedef struct {
    uint8_t pt[ACID_DRAW_SLOTS][ACID_DRAW_POINTS];
    int save; // форму правили: пора записать во flash
    int used; // 1 - форму правил пользователь: user-банк WAVETABLE включён
} acid_draw_t;

void acid_draw_init(acid_draw_t *d);
int acid_draw_slot_ok(int slot);
// Пресет slot: SIN, TRI, SAW или SQR. 1 - принято.
int acid_draw_preset(acid_draw_t *d, int slot, int preset);
// Точка idx формы slot. Значение зажимается в 0..255, та же точка - не правка. 1 - принято.
int acid_draw_put(acid_draw_t *d, int slot, int idx, int v);
// Целиком с панели: user_edit 1 - это правка пользователя (включает user-банк), 0 - синхронизация.
int acid_draw_set(acid_draw_t *d, int slot, const uint8_t pts[ACID_DRAW_POINTS], int user_edit);
void acid_draw_clear(acid_draw_t *d, int slot);
void acid_draw_smooth(acid_draw_t *d, int slot);
void acid_draw_normalize(acid_draw_t *d, int slot);
// Выход формы slot в фазе 0..1, -1..1; вне диапазона 0.
float acid_draw_value(const acid_draw_t *d, int slot, float phase);
int acid_draw_take_save(acid_draw_t *d);
size_t acid_draw_export(const acid_draw_t *d, void *buf, size_t cap);
int acid_draw_import(acid_draw_t *d, const void *buf, size_t len); // 0 - чужой blob, d не тронут
