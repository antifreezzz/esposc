#pragma once
#include <stdint.h>

#include "pl_grids.h"
#include "pl_proto.h"

// Геометрия и жесты экрана 8-дорожечного секвенсера ударки. Общий код панели и тестов на ПК.

enum { PL_DSEQ_PATTERN, PL_DSEQ_SONG };
enum { PL_DSEQ_BRUSH_VEL, PL_DSEQ_BRUSH_ROLL, PL_DSEQ_BRUSHES };

// Элементы экрана: сетка шагов, песня, выбор паттерна/страницы/такта, кисть.
enum {
    PL_DST_NONE,
    PL_DST_RUN,
    PL_DST_VIEW,
    PL_DST_SETTINGS,
    PL_DST_VAR,
    PL_DST_BRUSH,
    PL_DST_PAT,
    PL_DST_PAGE,
    PL_DST_BAR,
    PL_DST_CELL,
    PL_DST_REP,
    PL_DST_IDS
};

#define PL_DSEQ_BAR_W 60 // ширина полосы шага (8 * 60 = 480)
#define PL_DSEQ_TIER0_Y 190
#define PL_DSEQ_TIER1_Y 312
#define PL_DSEQ_TIER_H 114
#define PL_DSEQ_REST_H 22

// Прямоугольник элемента; idx/row - его номер (для CELL row - барабан). 1 - есть, 0 - нет такого элемента.
int pl_dseq_rect(int view, int id, int idx, int row, int *x, int *y, int *w, int *h);
// Элемент под точкой; arg - его номер, row - строка (у CELL и REP), иначе -1. PL_DST_NONE - мимо.
int pl_dseq_at(int view, int px, int py, int *arg, int *row);
// Уровень 0..3 по смещению dy от верха яруса (0..PL_DSEQ_TIER_H-1): верх - самый громкий акцент,
// нижние PL_DSEQ_REST_H px - пауза.
int pl_dseq_bar_lv(int dy);

typedef struct {
    int brush, sub, started, last_step, painted;
    uint8_t before;
} pl_dseq_drag_t;

void pl_dseq_drag_begin(pl_dseq_drag_t *d, int brush, int sub);
// Жест по 16 шагам такта: тап в VEL переключает шаг, протяжка красит уровнем, ROLL листает дробь.
// 1 - шаг изменился, 0 - нет.
int pl_dseq_drag(pl_dseq_drag_t *d, uint8_t steps[16], int x, int y, int moved);

// D3-генератор: рисунок Grids (сырые ручки страницы) -> паттерн секвенсера. Бочка, малый, хэты и тарелки
// перезаписываются, клэп, томы, рим и колокол сохраняются.
void pl_dseq_stamp_grids(pl_dseq_dump_t *d, int pat, const uint8_t grids_raw[16], const pl_grids_pat_t *user);
