#pragma once
#include <stdint.h>

#include "esp_err.h"
#include "pl_model.h"

// UART1 к синту: IO2 TX, IO40 RX, 1 Мбод. Опрос из цикла интерфейса, без своей задачи.
esp_err_t link_start(void);
// Куда отдавать текст PL_LOG (логи синта). Вызывается из link_poll.
typedef void (*link_log_cb_t)(const char *text, size_t len);
void link_set_log_cb(link_log_cb_t cb);
// Сбросить разбор после прошивки синта: в буфере могли остаться полудохлые кадры.
void link_reset(void);
// Разобрать пришедшее в модель, при нужде попросить снимок.
void link_poll(pl_model_t *m, uint32_t ms);
void link_set(int page, int enc, int v);
// Открыли страницу: энкодеры BSP крутят её.
void link_page(int page);
// Правка цели слота своей страницы.
void link_custom_edit(const pl_custom_edit_t *e);
// Правка цели модулятора (PL_MOD_EDIT, page PL_NONE - убрать).
void link_mod_edit(const pl_mod_edit_t *e);
// Сцена: op PL_SCENE_RECALL или PL_SCENE_STORE, слот n, переход bars тактов.
void link_scene(int op, int n, int bars);
// Поставить режим: PL_DEMO_* без BSP, с BSP - PL_MODE_LIVE или PL_DEMO_DRONE.
void link_mode(int mode);
// Таблица чашки Петри синту: 4 кадра (из задачи чашки, ядро 1).
void link_petri(const uint8_t out[4][PL_PETRI_PART_MAX], const size_t len[4]);
// Секвенсер: шаг такта, окно, строка песни, ▶/■ и такт экрана, темп (pl_proto.h, PL_SEQ_*).
void link_seq_step(int synth, int pat, int step, int v);
void link_seq_oct(int synth, int pat, int oct);
void link_seq_scale(int synth, int pat, int scale); // 0 - лад страницы 9, 1 + k - лад k
void link_seq_len(int synth, int pat, int len);
void link_seq_div(int synth, int pat, int div);
void link_seq_row(int synth, int row, const uint8_t cells[PL_SEQ_CELLS], int rep);
void link_seq_ctrl(int synth, int run, int edit);
void link_seq_bpm(int bpm);
void link_seq_dup(int synth, int pat);
void link_seq_hold(int synth, int pat, int step, int hold);
void link_seq_lock(int synth, int pat, int step, int enc, int val);
// Секвенсер ударки: шаг, дорожка барабана, ▶/■ с тактом и настройками, строка песни (pl_proto.h, PL_DSEQ_*).
void link_dseq_step(int pat, int drum, int step, uint8_t v);
void link_dseq_pat_drum(int pat, int drum, const uint8_t steps[PL_DSEQ_STEPS]);
void link_dseq_ctrl(int run, int edit, int cfg_pat, int len, int div, int swing);
void link_dseq_row(int row, const uint8_t cell[PL_DSEQ_CELLS], int rep);
// Свои рисунки Grids: клетка и рисунок целиком.
void link_grids_cell(int slot, int part, int step, int lv);
void link_grids_pat(int slot, const pl_grids_pat_t *pat);
// Своя форма модулятора: 128 точек, used - её правил пользователь.
void link_wave(int mod, const uint8_t pt[PL_WAVE_POINTS], int used);
// Ячейка 2D-вейвтейбла DRAW (0..15): 128 точек.
void link_wt(int cell, const uint8_t pt[PL_WT_POINTS]);
void link_poly_size(int leader, int count);
void link_voice_route(int voice, int mode, int target);
void link_raw(uint8_t type, const void *payload, size_t len);
void link_proj_ctl(int op);
// Команда USB-записи (PL_REC_CMD_*).
void link_rec_ctl(int cmd);


void link_seq_copy(int synth, int pat, int src_page, int dst_page);
