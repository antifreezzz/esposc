#pragma once
#include <stdint.h>

#include "pl_model.h"

// Интерфейс панели на LVGL. Ввод - свой (pl_gesture), LVGL только рисует.
void ui_start(void);
// Раз в цикл: до двух касаний (мультитач), модель от синта, время.
void ui_step2(pl_model_t *m, int n_touch, int x1, int y1, int x2, int y2, uint32_t ms);
void ui_step(pl_model_t *m, int down, int x, int y, uint32_t ms);
