#pragma once
#include <stdint.h>

#include "pl_gesture.h"

// Оверлеи пресетов панели: проекты P01..P16, патчи U01..U16, наборы ударки K01..K16.
// Тап - загрузка (у проекта через подтверждение), удержание - запись. Мазок - всегда тап.

#define PL_PRESET_HOLD_MS 600 // удержание плитки до записи, как у сцен

// Запись на отпускании после удержания. Мазок (PL_PRESS_END) не запись: палец поплыл до захвата.
int pl_preset_hold(int ev, uint32_t held_ms);

// Что делает касание плитки проекта. dirty - живое состояние отличается от сохранённого в текущем слоте.
enum {
    PL_PROJ_ACT_NONE,
    PL_PROJ_ACT_SAVE,          // писать сразу: текущий слот или пустой
    PL_PROJ_ACT_ASK_OVERWRITE, // занят и не текущий: спросить перед записью
    PL_PROJ_ACT_ASK_LOAD,      // спросить перед загрузкой
    PL_PROJ_ACT_ASK_SAVE_FIRST // есть несохранённые правки: сохранить текущий слот перед загрузкой
};

int pl_proj_tile_action(int hold, int used, int is_current, int dirty);

// Диалог подтверждения в сетке проектов.
enum { PL_PROJ_DLG_NONE, PL_PROJ_DLG_LOAD, PL_PROJ_DLG_OVERWRITE, PL_PROJ_DLG_SAVE_FIRST };
enum {
    PL_PROJ_ANS_NONE = -1,
    PL_PROJ_ANS_LOAD,
    PL_PROJ_ANS_OVERWRITE,
    PL_PROJ_ANS_SAVE,
    PL_PROJ_ANS_DISCARD,
    PL_PROJ_ANS_CANCEL
};

int pl_proj_dlg_count(int dlg);
const char *pl_proj_dlg_btn(int dlg, int i);
int pl_proj_dlg_ans(int dlg, int i);
void pl_proj_dlg_rect(int *x, int *y, int *w, int *h);
void pl_proj_dlg_btn_rect(int dlg, int i, int *x, int *y, int *w, int *h);
// Индекс кнопки под точкой, -1 мимо карточки, -2 в карточке но не на кнопке.
int pl_proj_dlg_at(int dlg, int x, int y);
