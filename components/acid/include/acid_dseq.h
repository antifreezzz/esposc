#pragma once
#include <stddef.h>
#include <stdint.h>

#include "acid_drummer.h"
#include "acid_seq.h"

// 8-дорожечный секвенсер ударки: 8 паттернов до 32 шагов, песня из 8 строк по 8 ячеек.
// Живёт вне acid_synth_t (переживает смену режима), синт зовёт его на тике клока в фазе событий.

#define ACID_DSEQ_DRUMS 8
#define ACID_DSEQ_PATS 8
#define ACID_DSEQ_STEPS 32
#define ACID_DSEQ_ROWS 8
#define ACID_DSEQ_CELLS 8
#define ACID_DSEQ_SWING_MAX 3
#define ACID_DSEQ_REP_MAX 16
#define ACID_DSEQ_DIVS ACID_SEQ_DIVS
#define ACID_DSEQ_DIV_16 ACID_SEQ_DIV_16
#define ACID_DSEQ_DIV_8T ACID_SEQ_DIV_8T

// Байт шага: 0-1 уровень (OFF, GHOST, HIT, ACCENT), 2-4 вариант барабана, 5-6 дробь.
#define ACID_DSEQ_OFF 0
#define ACID_DSEQ_GHOST 1
#define ACID_DSEQ_HIT 2
#define ACID_DSEQ_ACCENT 3
#define ACID_DSEQ_VEL_GHOST 48
#define ACID_DSEQ_VEL_HIT 92
#define ACID_DSEQ_VEL_ACCENT 122
#define ACID_DSEQ_ROLLS 3 // 1, 2 или 3 удара на шаг

#define acid_dseq_step_lv(v) ((int)((v) & 0x03))
#define acid_dseq_step_sub(v) ((int)(((v) >> 2) & 0x07))
#define acid_dseq_step_roll(v) ((int)(((v) >> 5) & 0x03))
static inline uint8_t acid_dseq_make_step(int lv, int sub, int roll)
{
    return (uint8_t)((lv & 0x03) | ((sub & 0x07) << 2) | ((roll & 0x03) << 5));
}

// Нота барабана по номеру дорожки (порядок pl_drum.h) и варианту; вне диапазона - бочка.
int acid_dseq_note(int drum, int sub);
// Сила удара по уровню шага: 0, 48, 92, 122.
int acid_dseq_vel(int lv);

typedef struct {
    uint8_t note, vel, left, every, wait; // осталось повторов, период и тиков до ближайшего
} acid_dseq_roll_t;

typedef struct {
    uint8_t pat[ACID_DSEQ_PATS][ACID_DSEQ_DRUMS][ACID_DSEQ_STEPS];
    uint8_t len[ACID_DSEQ_PATS];
    uint8_t div[ACID_DSEQ_PATS];
    uint8_t swing[ACID_DSEQ_PATS];
    uint8_t cell[ACID_DSEQ_ROWS][ACID_DSEQ_CELLS];
    uint8_t rep[ACID_DSEQ_ROWS];
    acid_launch_t queue;
    uint8_t live_pat; // выбор с крышки вместо песни, 1..8, в проект не пишется
    uint8_t run, edit;
    // Позиция: строка, проход строки, ячейка, шаг, тик в шаге, играющий такт.
    uint8_t row, n, c, step, tick, cur_pat, armed, step_ticks;
    acid_dseq_roll_t roll[ACID_DSEQ_DRUMS];
} acid_dseq_t;

void acid_dseq_relatch(acid_dseq_t *d);
void acid_dseq_init(acid_dseq_t *d); // всё пусто (OFF), len = 16, cell EMPTY, rep = 1, run 0
void acid_dseq_set_step(acid_dseq_t *d, int pat, int drum, int step, uint8_t v);
void acid_dseq_set_pat_drum(acid_dseq_t *d, int pat, int drum, const uint8_t steps[ACID_DSEQ_STEPS]);
void acid_dseq_set_cfg(acid_dseq_t *d, int pat, int len, int div, int swing); // len 1..32, div, swing 0..3
void acid_dseq_set_row(acid_dseq_t *d, int row, const uint8_t cell[ACID_DSEQ_CELLS], int rep);
void acid_dseq_set_edit(acid_dseq_t *d, int pat);
// ▶/■. Пуск: песня с начала (или такт экрана, если песня пуста); beat_running - ждать шага 0 общего такта.
void acid_dseq_run(acid_dseq_t *d, int on, int beat_running);
// START BSP и смена режима: позиции в начало, run и правки не трогает.
void acid_dseq_rewind(acid_dseq_t *d);
// Тик клока. beat_step - шаг общего такта, начавшийся на этом тике (0..15), иначе -1.
// Возвращает число ударов в out (не больше 16). 0 - секвенсер стоит.
int acid_dseq_clock(acid_dseq_t *d, int beat_step, acid_hit_t out[16]);

// Blob во flash: магия {'D','Q','1',1}, run, edit, len, div, swing, песня, маска паттернов, затем
// для каждого непустого паттерна маска барабанов и по 32 байта шагов. Разреженный: пустые паттерны не пишутся.
#define ACID_DSEQ_HEADER (4 + 2 + ACID_DSEQ_PATS + ACID_DSEQ_PATS + ACID_DSEQ_PATS + \
                          ACID_DSEQ_ROWS * ACID_DSEQ_CELLS + ACID_DSEQ_ROWS + 1)
#define ACID_DSEQ_BLOB (ACID_DSEQ_HEADER + ACID_DSEQ_PATS * (1 + ACID_DSEQ_DRUMS * ACID_DSEQ_STEPS))
size_t acid_dseq_export(const acid_dseq_t *d, void *buf, size_t cap); // 0 - не влезло
int acid_dseq_import(acid_dseq_t *d, const void *buf, size_t len);    // 0 - чужая магия, длина или мусор, d не тронут
