#pragma once
#include "pl_lid.h"
#include "pl_model.h"
#include "esp_lvgl_port.h"

void ul_build(lv_obj_t *screen);
void ul_receive(pl_model_t *m, const uint8_t *payload, uint32_t ms);
void ul_step(const pl_model_t *m, uint32_t ms, const pl_lid_target_t screen[3]);
void ul_draw(const pl_model_t *m, uint32_t ms);
void ul_open(int edit);
void ul_learn(int page, int enc);
int ul_active(void);
int ul_nav(void);
void ul_tap(int x, int y, int x1, int y1);
const char *ul_page(void);
int ul_preview(uint32_t ms);
