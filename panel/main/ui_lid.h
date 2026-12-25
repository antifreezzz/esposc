#pragma once
#include "pl_lid.h"
#include "pl_model.h"
#include "esp_lvgl_port.h"

int ul_fresh(uint32_t ms);
int ul_hits(void);
void ul_toggle_hits(void);
void ul_build(lv_obj_t *screen);
void ul_receive(pl_model_t *m, const uint8_t *payload, uint32_t ms);
void ul_step(const pl_model_t *m, uint32_t ms, pl_lid_cmd_t context);
void ul_draw(const pl_model_t *m, uint32_t ms);
void ul_open(int edit);
void ul_learn(int page, int enc);
int ul_active(void);
int ul_nav(void);
void ul_tap(int x, int y, int x1, int y1);
const char *ul_page(void);
int ul_preview(uint32_t ms);
int ul_readout(const pl_model_t *m, uint32_t ms, char *name, size_t n, char *value, size_t v);
const pl_lid_state_t *ul_state(void);
void ul_cmd(int op, int arg);
void ul_map(void);
void ul_knob_text(const pl_model_t *m, int i, char *out, size_t size);
