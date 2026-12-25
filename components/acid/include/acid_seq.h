#pragma once
#include <stddef.h>
#include <stdint.h>

#include "acid_tonal.h"

// Встроенный секвенсер четырёх голосов: 8 паттернов до 256 шагов и песня из строк с повтором.
// Живёт вне acid_synth_t (переживает смену режима), синт зовёт его на тике клока в фазе событий.

#define ACID_SEQ_SYNTHS 4
#define ACID_SEQ_PATS 8
#define ACID_SEQ_STEPS 256
#define ACID_SEQ_ROWS 8
#define ACID_SEQ_CELLS 8
#define ACID_SEQ_REST 0x0F  // ступень паузы
#define ACID_SEQ_DEG 0x0F   // маска ступени 0..14
#define ACID_SEQ_ACC 0x10
#define ACID_SEQ_SLIDE 0x20
#define ACID_SEQ_UP 0x40    // нота на октаву выше
#define ACID_SEQ_RTG 0x80   // ретриггер: шаг бьёт дважды; вместе со SLIDE - трижды (слайда у такого шага нет)
#define ACID_SEQ_EMPTY 0xFF // пустая ячейка песни
#define ACID_SEQ_BPM_MIN 60
#define ACID_SEQ_BPM_MAX 200
#define ACID_SEQ_REP_MAX 16
#define ACID_SEQ_OCT_MAX 2
#define ACID_SEQ_SCALES 9 // лад такта: 0 - со страницы 9 TONAL, 1 + k - лад k (0 хроматика ... 7 пентатоника)

#define ACID_SEQ_PAT_LOCKS 64
#define ACID_SEQ_LOCKS_PER_STEP 4
#define ACID_SEQ_LOCK_NONE 0xFF

typedef struct {
    uint8_t step; // 0..ACID_SEQ_STEPS-1
    uint8_t enc;  // 2..15
    uint8_t val;  // 0..127
} acid_seq_lock_t;

enum {
    ACID_SEQ_DIV_16 = 0,  // 1/16 (x1): 6 ticks
    ACID_SEQ_DIV_32,      // 1/32 (x2): 3 ticks
    ACID_SEQ_DIV_8,       // 1/8 (x0.5): 12 ticks
    ACID_SEQ_DIV_4,       // 1/4 (x0.25): 24 ticks
    ACID_SEQ_DIV_16T,     // 1/16T (x1.5, triplets): 4 ticks
    ACID_SEQ_DIV_8T,      // 1/8T (x0.75, eighth triplets): 8 ticks
    ACID_SEQ_DIVS
};

// Временное переопределение до ближайшей границы паттерна. Не входит в blob.
typedef struct {
    uint8_t next, edit, live;
} acid_launch_t;

typedef struct {
    uint8_t pat[ACID_SEQ_PATS][ACID_SEQ_STEPS];
    int8_t oct[ACID_SEQ_PATS];
    uint8_t scale[ACID_SEQ_PATS];
    uint16_t len[ACID_SEQ_PATS];
    uint8_t div[ACID_SEQ_PATS];
    acid_seq_lock_t locks[ACID_SEQ_PATS][ACID_SEQ_PAT_LOCKS];
    uint8_t nlocks[ACID_SEQ_PATS];
    uint32_t has_lock[ACID_SEQ_PATS][ACID_SEQ_STEPS / 32];
    uint16_t locked_mask;
    uint8_t lock_due, lock_pat, lock_step;
    uint8_t cell[ACID_SEQ_ROWS][ACID_SEQ_CELLS], rep[ACID_SEQ_ROWS];
    acid_launch_t queue;
    uint8_t live_pat; // выбор с крышки вместо песни, 1..8, в проект не пишется
    uint8_t run, edit; // edit - такт на экране, играет при пустой песне
    // Позиция: строка, проход строки (0..rep-1), ячейка, шаг, тик в шаге, играющий такт.
    uint8_t row, n, c, step, tick, cur_pat;
    int8_t sounding; // звучащая MIDI-нота, -1 нет
    uint8_t armed;   // ждём шаг 0 общего такта
    uint8_t slid;    // звучащая тянется слайдом в следующий шаг
    uint8_t rtg, rtg_note, rtg_vel; // ретриггер идущего шага: период в тиках (0 - нет), нота и сила повторов
} acid_seq_track_t;

typedef struct {
    acid_seq_track_t t[ACID_SEQ_SYNTHS];
    uint8_t bpm;
} acid_seq_t;

typedef struct {
    uint8_t synth, on, note, vel; // on: 0 = off, 1 = on, 2 = старт слайда без перезапуска ноты
    uint8_t rtg_ticks; // 0 = обычная нота, >0 = удар ретриггера с периодом в тиках клока (2 или 3)
    uint8_t slide_note, slide_steps; // при slide_steps > 0: цель слайда и число шагов до неё
    uint16_t slide_ticks;
} acid_seq_ev_t;

int acid_seq_hits(uint8_t v); // ударов на шаг по байту шага: 1, 2 или 3
void acid_seq_relatch(acid_seq_track_t *t);
void acid_seq_init(acid_seq_t *q); // всё пусто (пауза), rep = 1, ячейки EMPTY, bpm 120, run 0
void acid_seq_set_step(acid_seq_t *q, int synth, int pat, int step, uint8_t v);
void acid_seq_set_oct(acid_seq_t *q, int synth, int pat, int oct); // -2..+2, вне - игнор
void acid_seq_set_scale(acid_seq_t *q, int synth, int pat, int scale); // 0..ACID_SEQ_SCALES-1, вне - игнор
void acid_seq_set_len(acid_seq_t *q, int synth, int pat, int len);
int acid_seq_dup_pat(acid_seq_t *q, int synth, int pat);
void acid_seq_set_div(acid_seq_t *q, int synth, int pat, int div);
int acid_seq_div_ticks(int div);
void acid_seq_set_row(acid_seq_t *q, int synth, int row, const uint8_t cells[ACID_SEQ_CELLS], int rep); // rep 1..16
void acid_seq_set_edit(acid_seq_t *q, int synth, int pat);
void acid_seq_set_bpm(acid_seq_t *q, int bpm); // 60..200, вне - игнор
int acid_seq_set_lock(acid_seq_t *q, int synth, int pat, int step, int enc, int val);
void acid_seq_clear_step_locks(acid_seq_t *q, int synth, int pat, int step);
int acid_seq_step_locks(const acid_seq_t *q, int synth, int pat, int step, acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP]);
int acid_seq_take_locks(acid_seq_t *q, int synth, acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP], uint16_t *out_restore_mask);
uint16_t acid_seq_stop_locks(acid_seq_t *q, int synth);
// ▶/■. Пуск: песня в начало; beat_running - ждать шага 0 общего такта. Стоп - note off звучащей в out.
int acid_seq_run(acid_seq_t *q, int synth, int on, int beat_running, acid_seq_ev_t out[2]);
// Тик клока. beat_step - шаг общего такта, начавшийся на этом тике (0..15), иначе -1.
// Возвращает число событий в out (не больше 8: по on и off на 4 дорожки).
int acid_seq_clock(acid_seq_t *q, int beat_step, const acid_tonal_t *tonal, acid_seq_ev_t out[8]);
void acid_seq_rewind(acid_seq_t *q); // START BSP и смена режима: позиции в начало (run не трогает)

// Blob во flash: магия {'S','Q','1',8}, такты, окна, лады, len, div, locks, песня, run и edit всех синтов, темп.
// Старые версии SQ1 отвергаются.
#define ACID_SEQ_TRACK_BLOB \
    (ACID_SEQ_PATS * ACID_SEQ_STEPS + 4 * ACID_SEQ_PATS + ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS + 2 + ACID_SEQ_PATS * (1 + ACID_SEQ_PAT_LOCKS * 3))
#define ACID_SEQ_BLOB (4 + ACID_SEQ_SYNTHS * ACID_SEQ_TRACK_BLOB + 1)
size_t acid_seq_export(const acid_seq_t *q, void *buf, size_t cap); // 0 - не влезло
int acid_seq_import(acid_seq_t *q, const void *buf, size_t len);    // 0 - чужая магия или длина, q не тронут

// Внутренний клок 24 PPQN, когда клока BSP нет. Счёт в сэмплах, остаток копится (без дрейфа темпа).
typedef struct {
    uint32_t acc;      // в единицах bpm * 24 сэмплов: тик - каждые sr * 60
    uint32_t ext_left; // сэмплов, пока молчим после тика BSP
} acid_seq_clk_t;
void acid_seq_clk_init(acid_seq_clk_t *c);
void acid_seq_clk_ext(acid_seq_clk_t *c, int sr); // пришёл тик BSP: 0.5 с внутренний молчит
// Кусок из n сэмплов: сколько внутренних тиков выдать при bpm (0, если клок BSP жив).
int acid_seq_clk_run(acid_seq_clk_t *c, int bpm, int n, int sr);

int acid_seq_copy_steps(acid_seq_t *q, int synth, int pat, int src, int dst, int count);
