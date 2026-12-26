#pragma once
#include <stddef.h>
#include <stdint.h>

#include "pl_load.h"
#include "pl_lid.h"
#include "pl_proto.h"

// Что показывает панель: копия того, что прислал синт (правда - у синта).

#define PL_TOAST_MS 1500 // всплывашка от BSP
#define PL_QUIET_MS 2000 // тишина дольше - просим снимок заново
#define PL_HELLO_MS 500  // не чаще: ответ может быть в пути
#define PL_PAGE_MS 300   // повтор страницы экрана, если синт её не взял
#define PL_MOD_STALE_MS 500 // PL_MOD_POS идёт ~20 Гц: тишина дольше - модуляторы стоят
#define PL_LOST_MS 6000  // тишина дольше при HELLO раз в 2 с - связи нет

typedef struct {
    int have; // снимок пришёл
    int mode, bsp_page;
    int demo; // песня демо PL_DEMO_* (в live - последняя)
    uint8_t raw[PL_PAGES][PL_KNOBS], bsp_pos[PL_KNOBS], held[PL_PAGES][PL_KNOBS];
    uint8_t reverb[PL_KNOBS], reverb_held[PL_KNOBS]; // подэкран FX: ручки с энкодера 0, номера BSP нет
    uint8_t shape[PL_VOICES][PL_KNOBS], shape_held[PL_VOICES][PL_KNOBS];
    uint8_t pitch[PL_KNOBS], pitch_held[PL_KNOBS];   // подэкран PITCH, так же
    uint32_t last_rx_ms, last_hello_ms;
    int hello_sent;
    int toast_page, toast_enc;
    uint32_t toast_until_ms;
    uint32_t page_sent_ms;
    int page_sent;
    int goto_page; // BSP сменил страницу: экрану открыть её (-1 нет), интерфейс сбрасывает сам
    // Свои страницы 10..15 (индекс up = страница - 10), слоты по индексу энкодера с 0.
    pl_target_t user_t[PL_USER_PAGES][PL_KNOBS][PL_TARGETS];
    uint8_t user_val[PL_USER_PAGES][PL_KNOBS], user_held[PL_USER_PAGES][PL_KNOBS];
    int user_have; // бит up: кадр определений пришёл
    pl_scene_state_t scene;
    uint8_t scene_knob[PL_SCENES][PL_PAGES][PL_KNOBS - 1];
    uint8_t scene_user0[PL_SCENES][PL_KNOBS - 1];
    uint8_t scene_data_have; // бит сцены 0..7: кадр PL_SCENE_DATA пришёл
    pl_load_t load; // загрузка ядер синта, последний кадр
    uint32_t load_ms;
    uint32_t load_drops; // сумма пропусков из полученных кадров с запуска панели
    int have_load;
    int grids_step; // шаг паттерна Grids 0..31, -1 - нет данных или стоит
    pl_seq_dump_t seq[PL_SEQ_SYNTHS]; // секвенсеры синтов: копия с синта и свои правки
    pl_seq_pos_t seq_pos[PL_SEQ_SYNTHS];
    struct { uint8_t step, enc, val; } seq_locks[PL_SEQ_SYNTHS][PL_SEQ_PATS][64];
    uint8_t seq_nlocks[PL_SEQ_SYNTHS][PL_SEQ_PATS];
    uint8_t seq_has_lock[PL_SEQ_SYNTHS][PL_SEQ_PATS][PL_SEQ_STEPS];
    uint16_t seq_lock_mask[PL_SEQ_SYNTHS][PL_SEQ_PATS][PL_SEQ_STEPS];
    int seq_have; // бит синта: дамп пришёл
    pl_dseq_dump_t dseq; // секвенсер ударки: копия с синта и свои правки
    pl_dseq_pos_t dseq_pos;
    int dseq_have; // метаданные пришли
    pl_grids_pat_t gpat[PL_GRIDS_USER]; // свои рисунки Grids: копия с синта и свои правки
    int gpat_have;                      // бит слота: рисунок пришёл
    // Модуляторы 0..3 (страницы 23..26): ручки с энкодера 0, цели, подхват BSP, последний выход out (int8, -127..127).
    uint8_t mod_knob[PL_MOD_PAGES][PL_KNOBS], mod_held[PL_MOD_PAGES][PL_KNOBS];
    pl_mod_target_t mod_t[PL_MOD_PAGES][PL_MOD_TARGETS];
    int8_t mod_out[PL_MOD_PAGES];
    uint8_t mod_phase[PL_MOD_PAGES]; // место в периоде из PL_MOD_POS: фаза 0..255, у огибающей стадия
    int mod_have;         // бит модулятора: кадр PL_MOD пришёл
    uint32_t mod_pos_ms;  // когда пришёл последний PL_MOD_POS
    uint8_t mod_draw[PL_MOD_PAGES][PL_WAVE_POINTS]; // свои формы DRAW1..DRAW4
    uint8_t mod_draw_have;                          // бит модулятора: форма пришла
    uint8_t mod_draw_used;                          // форму правил пользователь
    uint8_t wt[PL_WT_CELLS][PL_WT_POINTS];          // 2D-вейвтейбл 4x4 для типа синта DRAW
    uint16_t wt_have;                               // бит ячейки 0..15: пришла с синта
    uint32_t wt_rev;                                // счётчик правок вейвтейбла для перерисовки UI
    pl_voice_route_t route[PL_VOICES];              // маршруты нот V1..V4 (mode, target)
    pl_sys_info_t sys_info;
    int have_sys_info;
    pl_rec_state_t rec;
} pl_model_t;

void pl_model_init(pl_model_t *m);
// 0, если для восстановления пропущенных правок нужен полный снимок.
int pl_model_lid_edits(pl_model_t *m, const pl_lid_state_t *prev, const pl_lid_state_t *st);
// Кадр от синта; кадр не той длины пропускается целиком.
void pl_model_apply(pl_model_t *m, uint8_t type, const uint8_t *payload, size_t len, uint32_t ms);
int pl_model_need_hello(const pl_model_t *m, uint32_t ms);
void pl_model_hello_sent(pl_model_t *m, uint32_t ms);
// Связь жива: снимок был и синт отвечал недавно (значения при обрыве не стираются, только индикатор).
int pl_model_linked(const pl_model_t *m, uint32_t ms);
// Экран на странице screen_page, а синт (live) на другой и BSP не листал: пора повторить PL_PAGE.
int pl_model_page_resend(const pl_model_t *m, int screen_page, uint32_t ms);
// Экран сам выбрал страницу и отправил её синту; отменяет ждущее листание с BSP.
void pl_model_page_sent(pl_model_t *m, uint32_t ms);
// Выход модуляторов старше PL_MOD_STALE_MS (синт их остановил: демо) обнуляется: точки действующих значений
// встают на базу. Звать каждый опрос связи.
void pl_model_mod_expire(pl_model_t *m, uint32_t ms);
// Сырые значения страницы 0..14, модулятора 24..27 или реверберации 28 (ручки с энкодера 0), NULL - массива нет.
const uint8_t *pl_model_raw(const pl_model_t *m, int page);
// Своя правка: показать сразу, не дожидаясь эха; синт пометит её «ждёт BSP».
// 1 - правка принята и её надо слать синту; 0 - снимка ещё нет (значения не настоящие) или не ручка.
// page 15..20 - своя страница (нужен её кадр определений); 24..27 - модулятор (нужен PL_MOD); 28 - реверберация.
int pl_model_local_set(pl_model_t *m, int page, int enc, int v);

// Правки секвенсера с панели: сразу в модели. 1 - принято, слать синту; 0 - дампа синта ещё нет или вне диапазона.
int pl_model_seq_step(pl_model_t *m, int synth, int pat, int step, uint8_t v);
int pl_model_seq_oct(pl_model_t *m, int synth, int pat, int oct); // -2..+2
int pl_model_seq_scale(pl_model_t *m, int synth, int pat, int scale); // 0..PL_SEQ_SCALES-1
int pl_model_seq_len(pl_model_t *m, int synth, int pat, int len);   // 1..PL_SEQ_STEPS
int pl_model_seq_div(pl_model_t *m, int synth, int pat, int div);   // 0..PL_SEQ_DIVS-1
int pl_model_seq_row(pl_model_t *m, int synth, int row, const uint8_t cell[PL_SEQ_CELLS], int rep);
int pl_model_seq_ctrl(pl_model_t *m, int synth, int run, int edit); // run PL_SEQ_KEEP - как есть
int pl_model_seq_bpm(pl_model_t *m, int bpm); // общий у обоих синтов, 60..200
int pl_model_seq_dup(pl_model_t *m, int synth, int pat);
int pl_model_seq_lock(pl_model_t *m, int synth, int pat, int step, int enc, int val);
// Свои рисунки Grids: правка своей копии сразу, не дожидаясь синта. 0 - рисунок ещё не пришёл или вне границ.
int pl_model_grids_cell(pl_model_t *m, int slot, int part, int step, int lv);
int pl_model_grids_pat(pl_model_t *m, int slot, const pl_grids_pat_t *pat);
int pl_model_poly_plan(const pl_model_t *m, int voice, int count);
// Маршрут голоса voice (0..3): mode PL_ROUTE_*, target 0..3. LAYER/DUO/POLY требуют target != voice
// и target в OWN; уход голоса из OWN переводит зависимые в OWN. 1 - принято, 0 - отвергнуто.
int pl_model_voice_route(pl_model_t *m, int voice, int mode, int target);
// Своя форма модулятора: правка своей копии сразу, не дожидаясь синта. 0 - снимка ещё нет или вне границ.
int pl_model_wave_set(pl_model_t *m, int mod, const uint8_t pt[PL_WAVE_POINTS], int used);
// Одна точка формы: правка пользователя. 0 - снимка нет или вне границ.
int pl_model_wave_point(pl_model_t *m, int mod, int idx, int v);
// Ячейка 2D-вейвтейбла DRAW (0..15): правка своей копии сразу. 0 - снимка нет или вне границ.
int pl_model_wt_set(pl_model_t *m, int cell, const uint8_t pt[PL_WT_POINTS]);


int pl_model_seq_lock_value(const pl_model_t *m, int synth, int pat, int step, int enc);

int pl_model_seq_copy_steps(pl_model_t *m, int synth, int pat, int src, int dst, int count);

// Правки секвенсера ударки с панели: сразу в модели. 1 - принято, 0 - метаданных ещё нет или вне диапазона.
int pl_model_dseq_step(pl_model_t *m, int pat, int drum, int step, uint8_t v);
int pl_model_dseq_pat_drum(pl_model_t *m, int pat, int drum, const uint8_t steps[PL_DSEQ_STEPS]);
int pl_model_dseq_cfg(pl_model_t *m, int pat, int len, int div, int swing);
int pl_model_dseq_ctrl(pl_model_t *m, int run, int edit); // run PL_SEQ_KEEP - как есть
int pl_model_dseq_row(pl_model_t *m, int row, const uint8_t cell[PL_DSEQ_CELLS], int rep);
