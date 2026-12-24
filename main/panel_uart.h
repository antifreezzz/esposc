#pragma once
#include "acid_draw.h"
#include "acid_wt.h"
#include "acid_dseq.h"
#include "acid_link.h"
#include "acid_scene.h"
#include "acid_seq.h"
#include "esp_err.h"
#include "pl_load.h"
#include "pl_proto.h"

// Связь с панелью Guition по UART1 (IO17 TX, IO18 RX, 1 Мбод): кадры pl_proto, своя задача на ядре 0.
// Из рендера - только очереди без ожидания.

// Синт и связку задача читает без лока для снимка: устаревшая цифра на экране до следующего события, звук не трогает.
// demo_on - режим для снимка (1 демо), demo_song - номер песни демо (PL_DEMO_*).
// Свои страницы, сцены и модуляторы (c, sc, m) - для кадров PL_CUSTOM, PL_SCENE_STATE и PL_MOD, секвенсер q - для PL_SEQ_*.
esp_err_t panel_uart_start(const acid_synth_t *s, const acid_link_t *l, const acid_custom_t *c, const acid_scene_t *sc,
                           const acid_seq_t *q, const acid_mod_t *m, const volatile int *demo_on,
                           const volatile int *live, const volatile int *demo_song);
// Кадр секвенсера с панели (PL_SEQ_STEP..PL_SEQ_BPM, PL_SEQ_SCALE): 1 если есть (без ожидания), нагрузка в p.
#define PANEL_SEQ_MAX 11
int panel_uart_receive_seq(uint8_t *type, uint8_t p[PANEL_SEQ_MAX]);
// Свои рисунки Grids [PL_GRIDS_USER] для кадров PL_GRIDS_PAT после PL_HELLO; звать до panel_uart_start.
void panel_uart_use_grids(const pl_grids_pat_t *user);
// Свои формы модуляторов для кадров PL_WAVE после PL_HELLO; звать до panel_uart_start.
void panel_uart_use_draw(const acid_draw_t *d);
// Кадр формы с панели (PL_WAVE): 1 если есть (без ожидания).
int panel_uart_receive_wave(pl_wave_frame_t *out);
// 2D-вейвтейбл DRAW для кадров PL_WT после PL_HELLO; звать до panel_uart_start.
void panel_uart_use_wt(const acid_wt_t *w);
// Кадр ячейки 2D-вейвтейбла с панели (PL_WT): 1 если есть (без ожидания).
int panel_uart_receive_wt(pl_wt_frame_t *out);
// Кадр своих рисунков с панели (PL_GRIDS_PAT, PL_GRIDS_CELL): 1 если есть (без ожидания), нагрузка в p.
#define PANEL_GRIDS_MAX sizeof(pl_grids_pat_frame_t)
int panel_uart_receive_grids(uint8_t *type, uint8_t p[PANEL_GRIDS_MAX]);
// Темп клока BSP для панели (0 - клока BSP нет, панель показывает свой темп).
void panel_uart_set_bsp_bpm(int bpm);
// Прислать панели позицию секвенсеров заново (в ней run), даже если не менялась.
void panel_uart_seq_pos_due(void);
// Панель попросила следующую песню демо: 1 один раз на просьбу (без ожидания).
int panel_uart_take_demo(void);
// Панель выбрала режим (PL_MODE): его байт один раз, -1 - просьбы нет (без ожидания).
int panel_uart_take_mode(void);
// Правка с панели: 1 если есть (без ожидания).
int panel_uart_receive(pl_set_t *out);
// На панели открыли страницу: 1 если есть (без ожидания).
int panel_uart_receive_page(int *page);
// Событие для панели (без ожидания; очередь полна - теряется, следующий снимок поправит).
void panel_uart_send_knob(const acid_link_ev_t *ev);
// Отправить панели снимок при первой возможности.
void panel_uart_snapshot_due(void);
// Отправить панели сведения о слоте и версии (PL_SYS_INFO) при первой возможности.
void panel_uart_sys_info_due(void);
// Отправить панели состояние USB-записи (PL_REC_STATE) при первой возможности.
void panel_uart_rec_due(void);
// Правка цели своей страницы с панели: 1 если есть (без ожидания).
int panel_uart_receive_edit(pl_custom_edit_t *out);
// Правка цели модулятора с панели: 1 если есть (без ожидания).
int panel_uart_receive_mod_edit(pl_mod_edit_t *out);
// Вызов или запись сцены с панели: 1 если есть (без ожидания).
int panel_uart_receive_scene(pl_scene_t *out);
// Отправить кадры PL_CUSTOM своих страниц из маски (бит up) при первой возможности.
void panel_uart_custom_due(unsigned mask);
// Отправить кадры PL_MOD модуляторов из маски (бит mod) при первой возможности.
void panel_uart_mod_due(unsigned mask);
// Отправить состояние сцен при первой возможности.
void panel_uart_scene_due(void);
// Таблица чашки Петри с панели (последняя, без ожидания): 1 если пришла новая.
int panel_uart_receive_petri(acid_petri_frame_t *out);
// Собранных таблиц чашки с запуска (для лога).
uint32_t panel_uart_petri_count(void);
// Загрузка ядер для панели: последнее значение уходит при следующем обороте задачи связи (новое затирает).
void panel_uart_send_load(const pl_load_t *l);
int panel_uart_receive_seq_chunk(pl_seq_chunk_t *out);
int panel_uart_receive_scene_data(pl_scene_data_t *out);
int panel_uart_receive_proj_ctl(uint8_t *op);
void panel_uart_scene_data_due(unsigned mask);
// Секвенсер ударки для кадров PL_DSEQ_META и PL_DSEQ_POS; звать до panel_uart_start.
void panel_uart_use_dseq(const acid_dseq_t *dq);
// Прислать панели позицию секвенсера ударки заново (в ней run), даже если не менялась.
void panel_uart_dseq_pos_due(void);
// Кадр секвенсера ударки с панели (PL_DSEQ_STEP..PL_DSEQ_ROW): 1 если есть (без ожидания), нагрузка в p.
#define PANEL_DSEQ_MAX 10
int panel_uart_receive_dseq(uint8_t *type, uint8_t p[PANEL_DSEQ_MAX]);
int panel_uart_receive_dseq_pat(pl_dseq_pat_drum_t *out);

#include "pl_lid.h"
int panel_uart_lid_part(pl_lid_part_t *p);
int panel_uart_lid_cmd(pl_lid_cmd_t *c);
void panel_uart_lid_status(const pl_lid_state_t *s);
