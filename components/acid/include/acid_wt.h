#pragma once
#include <stddef.h>
#include <stdint.h>

#include "pl_proto.h"

// Свой 2D-вейвтейбл 4x4 для типа синта DRAW (не связан с MOD1..4).
// Ячейки 0..15 (y * 4 + x), по 128 точек 0..255 (128 - ноль).
#define ACID_WT_X PL_WT_X
#define ACID_WT_Y PL_WT_Y
#define ACID_WT_CELLS PL_WT_CELLS
#define ACID_WT_POINTS PL_WT_POINTS
#define ACID_WT_BLOB (4 + ACID_WT_CELLS * ACID_WT_POINTS) // магия "WT1\x01" + 2048 байт

// Таблицы для нативного C-движка DRAW (acid_wt_engine): 16 интегрированных волн по 132 int16
// (128 + 4 стража Hermite). Буфер выровнять на 4: движок читает из него int16.
#define ACID_WT_OSC_WAVE ((ACID_WT_POINTS + 4) * (int)sizeof(int16_t)) // 264
#define ACID_WT_OSC_SIZE (ACID_WT_CELLS * ACID_WT_OSC_WAVE)            // 4224

typedef struct {
    uint8_t pt[ACID_WT_CELLS][ACID_WT_POINTS];
    int save;
} acid_wt_t;

void acid_wt_init(acid_wt_t *w);
int acid_wt_set(acid_wt_t *w, int cell, const uint8_t pts[ACID_WT_POINTS]);
int acid_wt_take_save(acid_wt_t *w);
size_t acid_wt_export(const acid_wt_t *w, void *buf, size_t cap);
int acid_wt_import(acid_wt_t *w, const void *buf, size_t len);

// Сборка 16 интегрированных волн (4224 Б) или одной ячейки 0..15. Скретч статический: безопасно на стеке 4 КБ, звать в фазе событий.
void acid_wt_osc_build(const acid_wt_t *w, uint8_t *tables);
void acid_wt_osc_build_cell(const acid_wt_t *w, int cell, uint8_t *tables);
