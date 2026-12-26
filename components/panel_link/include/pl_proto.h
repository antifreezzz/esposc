#pragma once
#include <stddef.h>
#include <stdint.h>
#include "pl_shape.h"

#include "pl_grids.h"

// Кадры UART синт <-> панель: 0xA5, тип, длина, полезная нагрузка, CRC-8 (полином 0x07 по типу, длине и нагрузке).
// Битый кадр выбрасывается, приём ищет следующий синхробайт (в том числе внутри выброшенного).
// Длина у каждого типа своя: заголовок с чужой длиной - не кадр, отбрасывается сразу.

#define PL_SYNC 0xA5
#define PL_PAGES 15 // 0-9 штатные, 10-11 слои (V3/V4), 12 Grids, 13 чашка Петри, 14 шины голосов BUS
#define PL_PAGE_SYNTH1 6 // синт 2 - следом
#define PL_PAGE_LAYER1 10
#define PL_PAGE_GRIDS 12
#define PL_PAGE_PETRI 13 // на BSP 18
#define PL_PAGE_BUS 14 // шины V1..V4 (gain, pan, delay), CHORD и резерв; номера BSP нет
#define PL_PAGE_REVERB 28 // подэкран FX, на BSP номера нет
#define PL_PAGE_PITCH 29  // подэкран GLIDE синтов: шаг слайда S1/S2, строй, GATE S1/S2, номера BSP нет
#define PL_REVERB_KNOBS 8
#define PL_PITCH_KNOBS 5
#define PL_KNOBS 16
#define PL_PAYLOAD_MAX 255
#define PL_FRAME_MAX (PL_PAYLOAD_MAX + 4)
#define PL_USER_PAGES 6 // свои страницы 15..20 (на BSP 10..15)
#define PL_USER_FIRST 15
// Встроенные страницы псевдонимов (вкладки MIX инструментов): следом за своими, номера BSP нет.
#define PL_MIX_PAGES 3
#define PL_PAGE_MIX_DRUMS (PL_USER_FIRST + PL_USER_PAGES) // 21
#define PL_PAGE_MIX_V1 (PL_PAGE_MIX_DRUMS + 1)            // 22
#define PL_PAGE_MIX_V2 (PL_PAGE_MIX_V1 + 1)               // 23
#define PL_PAGE_MIX_SYN1 PL_PAGE_MIX_V1
// Модуляторы: страницы 24..27 внутри, на BSP 19..22.
#define PL_MOD_PAGES 4
#define PL_PAGE_MOD1 (PL_PAGE_MIX_DRUMS + PL_MIX_PAGES) // 24
// Вкладки MIX для V3 и V4: за подэкранами REVERB/PITCH, номера BSP нет.
#define PL_PAGE_MIX_V3 (PL_PAGE_PITCH + 1)                // 30
#define PL_PAGE_MIX_V4 (PL_PAGE_MIX_V3 + 1)               // 31
#define PL_VIEW_PAGES (PL_SHAPE1 + PL_VOICES)                     // 36
#define PL_BSP_MOD_FIRST 19
#define PL_MOD_TARGETS 4
// Кадр PL_MOD_POS: выходы модуляторов и следом место каждого в периоде - у LFO фаза 0..255, у огибающей
// (форма PL_MOD_SHAPE_ENV) стадия: 0 молчит, 1 атака, 2 спад.
#define PL_MOD_POS_LEN (2 * PL_MOD_PAGES)
#define PL_MOD_SHAPE_ENV 7
#define PL_MOD_SHAPE_DRAW 8
#define PL_TARGETS 4
#define PL_NONE 0xFF
#define PL_TYPE_DRAW 26    // свой 2D-вейвтейбл 4x4 (осциллятор DRAW)
#define PL_TYPE_POLY_VA 27 // полифонический VA (заглушка до 4b)
#define PL_TYPE_POLY_EP 28 // полифонический EP (заглушка до 4c)
#define PL_TYPE_OFF 29     // тип «выкл», доступен на всех V1..V4
#define PL_TYPES 30        // типов 0..29

enum {
    PL_SNAPSHOT = 1, // синт -> панель: всё состояние
    PL_KNOB = 2,     // синт -> панель: одна ручка или смена страницы BSP (enc 0)
    PL_SET = 3,      // панель -> синт: поставить ручку
    PL_HELLO = 4,    // панель -> синт: пришли снимок
    PL_PAGE = 5,     // панель -> синт: открыта страница, энкодеры BSP крутят её (1 байт)
    PL_CUSTOM = 6,      // синт -> панель: определения и значения одной своей страницы
    PL_CUSTOM_EDIT = 7, // панель -> синт: поставить или убрать цель слота
    PL_SCENE = 8,       // панель -> синт: вызвать или записать сцену
    PL_SCENE_STATE = 9, // синт -> панель: занятые слоты, текущая сцена, переход
    PL_LOAD = 10,       // синт -> панель: загрузка ядер (pl_load.h)
    PL_DEMO = 11,       // панель -> синт: следующая песня демо (без нагрузки; в live синт игнорирует)
    PL_GRIDS_STEP = 12, // синт -> панель: шаг паттерна Grids 0..31, 0xFF - стоит (1 байт)
    PL_SNAPSHOT2 = 13,  // синт -> панель: вторая часть снимка (позиции энкодеров BSP, подхват), сразу за PL_SNAPSHOT
    PL_PETRI_0 = 14,    // панель -> синт: таблица чашки Петри, части 0..3 (pl_petri_split)
    PL_PETRI_1 = 15,
    PL_PETRI_2 = 16,
    PL_PETRI_3 = 17,
    PL_SEQ_STEP = 18, // панель -> синт: шаг такта {synth, pat, step, v}
    PL_SEQ_OCT = 19,  // панель -> синт: окно такта {synth, pat, oct + 2}
    PL_SEQ_ROW = 20,  // панель -> синт: строка песни {synth, row, cell[8], rep}
    PL_SEQ_CTRL = 21, // панель -> синт: ▶/■ и такт экрана {synth, run, edit}; run PL_SEQ_KEEP - не трогать
    PL_SEQ_BPM = 22,  // панель -> синт: темп внутреннего клока {bpm}
    PL_SEQ_META = 23, // синт -> панель: метаданные дорожки (pl_seq_meta_t), после PL_HELLO
    PL_SEQ_POS = 24,  // синт -> панель: позиция игры и темп (pl_seq_pos_t), при изменении
    PL_SEQ_SCALE = 25, // панель -> синт: лад такта {synth, pat, scale} (0 - со страницы 9, 1 + k - лад k)
    PL_MODE = 26,      // панель -> синт: поставить режим (1 байт: PL_DEMO_* без BSP, с BSP - PL_MODE_LIVE или PL_DEMO_DRONE)
    PL_GRIDS_PAT = 27,  // обе стороны: свой рисунок Grids целиком (pl_grids_pat_frame_t); синт шлёт все после PL_HELLO
    PL_GRIDS_CELL = 28, // панель -> синт: клетка своего рисунка {slot, part, step, уровень}
    PL_MOD = 29,        // синт -> панель: ручки, цели и подхват одного модулятора (pl_mod_t)
    PL_MOD_EDIT = 30,   // панель -> синт: поставить или убрать цель модулятора (pl_mod_edit_t)
    PL_MOD_POS = 31,    // синт -> панель: 4 байта out (int8, -127..127) и 4 байта места в периоде (PL_MOD_POS_LEN)
    PL_SEQ_LEN = 32,    // 3 байта: synth (0..1), pat (0..7), len (1..PL_SEQ_STEPS)
    PL_SEQ_DIV = 33,    // 3 байта: synth (0..1), pat (0..7), div (0..PL_SEQ_DIVS-1)
    PL_SEQ_PAT_CHUNK = 34, // синт <-> панель: кусок шагов takta (pl_seq_chunk_t)
    PL_SEQ_DUP = 35,    // панель -> синт: удвоение такта {synth, pat}
    PL_VOICE_ROUTE = 36, // 3 байта: voice (0..3), mode (0..PL_ROUTES-1), target (0..3)
    PL_SEQ_LOCK = 37,    // 5 байт: synth, pat, step, enc, val (val == 0xFF - удалить лок)
    PL_SEQ_COPY = 39, // synth, pat, source page, destination page
    PL_SEQ_HOLD = 38,    // 3 байта: synth, pat, step (panel -> synth, synth == 0xFF - отпустить)
    PL_SCENE_DATA = 40,  // обе стороны: полные данные одной сцены (pl_scene_data_t)
    PL_PROJ_CTL = 41,    // панель -> синт: инициализация или границы пакета проекта (PL_PROJ_*)
    PL_DSEQ_META = 42,     // синт -> панель: метаданные 8-дорожечного секвенсера ударки (pl_dseq_meta_t)
    PL_DSEQ_PAT_DRUM = 43, // обе стороны: шаги одного барабана в паттерне (pl_dseq_pat_drum_t)
    PL_DSEQ_STEP = 44,     // панель -> синт: {pat, drum, step, val}
    PL_DSEQ_CTRL = 45,     // панель -> синт: {run, edit, pat, len, div_swing}
    PL_DSEQ_ROW = 46,      // панель -> синт: {row, cell[8], rep}
    PL_DSEQ_POS = 47,      // синт -> панель: позиция игры (pl_dseq_pos_t)
    PL_SYS_INFO = 48,      // синт -> панель: слот OTA, статус проверки и версия прошивки (pl_sys_info_t)
    PL_OTA_ENTER = 49,     // панель -> синт: перезагрузиться в чистый режим приёма прошивки по UART (PL_OTA_MAGIC_BYTES)
    PL_LOG = 50,           // синт -> панель: кусок текста лога (pl_log.h, PL_LOG_CHUNK)
    PL_WAVE = 51,          // обе стороны: своя форма модулятора (pl_wave_frame_t), после PL_HELLO все 4
    PL_WT = 52,            // обе стороны: ячейка 2D-вейвтейбла DRAW (pl_wt_frame_t), после PL_HELLO все 16
    PL_REC_STATE = 53,     // синт -> панель: состояние USB-записи WAV (pl_rec_state_t)
    PL_REC_CTL = 54,       // панель -> синт: команда записи (1 байт, PL_REC_CMD_*)
    PL_LID_PART = 55, PL_LID_CMD = 56, PL_LID_STATE = 57,
    PL_SHAPE_STATE = 59, // V1..V4 по PL_KNOBS байт
    PL_POLY_SIZE = 60,   // лидер, число голосов
};

enum {
    PL_REC_NO_USB = 0, // флешка не подключена
    PL_REC_READY = 1,  // флешка смонтирована и готова
    PL_REC_ACTIVE = 2, // идёт запись WAV
    PL_REC_SAVING = 3, // закрытие файла и дописка заголовка
    PL_REC_ERR = 4,    // ошибка записи или нет места
};
enum {
    PL_REC_ERR_NONE = 0,
    PL_REC_ERR_FULL = 1, // нет свободного места
    PL_REC_ERR_IO = 2,   // ошибка чтения/записи USB
    PL_REC_ERR_DROP = 3, // переполнение буфера (пропуск кадров)
};
enum {
    PL_REC_CMD_STOP = 0,
    PL_REC_CMD_START = 1,
    PL_REC_CMD_TOGGLE = 2,
};

typedef struct {
    uint8_t state;     // PL_REC_*
    uint8_t err;       // PL_REC_ERR_*
    uint16_t sec;      // длительность текущей записи в секундах
    uint16_t free_mb;  // свободное место на флешке в МБ (65535 = >=64 ГБ)
    uint16_t file_num; // номер файла REC_NNN.WAV (0 если нет)
} pl_rec_state_t;

#define PL_WAVE_POINTS 128
#define PL_WAVE_SLOTS 4

// Своя форма модулятора: номер 0..3, флаг «правил пользователь» и 128 точек (128 - ноль).
typedef struct {
    uint8_t slot;
    uint8_t used;
    uint8_t pt[PL_WAVE_POINTS];
} pl_wave_frame_t;

#define PL_WT_X 4
#define PL_WT_Y 4
#define PL_WT_CELLS (PL_WT_X * PL_WT_Y)
#define PL_WT_POINTS 128

// Ячейка 2D-вейвтейбла DRAW: индекс 0..15 (y * 4 + x) и 128 точек (128 - ноль).
typedef struct {
    uint8_t cell;
    uint8_t pt[PL_WT_POINTS];
} pl_wt_frame_t;

#define PL_VER_LEN 24
#define PL_OTA_MAGIC_LEN 4
#define PL_OTA_MAGIC_BYTES "OTA!"

typedef struct {
    uint8_t slot;         // 0 = ota_0, 1 = ota_1, 0xFF = factory/неизвестно
    uint8_t pending;      // 1 = ждёт подтверждения rollback, 0 = подтверждена
    char ver[PL_VER_LEN]; // строка версии из esp_app_desc_t
} pl_sys_info_t;

#define PL_SCENES 8
enum { PL_PROJ_INIT = 0, PL_PROJ_BEGIN = 1, PL_PROJ_END = 2 };

// Маршруты нот: совпадают с ACID_ROUTE_* синта.
enum { PL_ROUTE_OWN = 0, PL_ROUTE_LAYER, PL_ROUTE_DUO, PL_ROUTE_POLY, PL_ROUTES };
typedef struct {
    uint8_t mode, target; // mode PL_ROUTE_*, target голос 0..3
} pl_voice_route_t;

// Маска ведомых, -1 если группа недоступна. count=0 возвращает текущую маску.
int pl_poly_plan(const pl_voice_route_t routes[PL_VOICES], const uint8_t types[PL_VOICES], int voice, int count);


// Свой рисунок Grids в кадре: слот U1..U4 и рисунок (сетка и 96 уровней).
typedef struct {
    uint8_t slot;
    pl_grids_pat_t pat;
} pl_grids_pat_frame_t;

// Секвенсер: байт шага - ступень 0..14 (PL_SEQ_REST - пауза) и флаги; совпадает с ACID_SEQ_* синта.
#define PL_SEQ_SYNTHS 4
#define PL_SEQ_PATS 8
#define PL_SEQ_STEPS 256
#define PL_SEQ_CHUNK_STEPS 64
#define PL_SEQ_ROWS 8
#define PL_SEQ_CELLS 8
#define PL_SEQ_REST 0x0F
#define PL_SEQ_DEG 0x0F
#define PL_SEQ_ACC 0x10
#define PL_SEQ_SLIDE 0x20
#define PL_SEQ_UP 0x40 // нота на октаву выше
#define PL_SEQ_RTG 0x80 // ретриггер: два удара на шаг, вместе со SLIDE - три (слайда у такого шага нет)
#define PL_SEQ_SCALES 9
#define PL_SEQ_DIVS 6
#define PL_SEQ_EMPTY 0xFF
#define PL_SEQ_KEEP 0xFF // run в PL_SEQ_CTRL: только такт экрана, ▶/■ как есть
typedef struct {
    uint8_t synth;
    uint8_t oct[PL_SEQ_PATS]; // окно + 2 (0..4)
    uint8_t scale[PL_SEQ_PATS];
    uint8_t len[PL_SEQ_PATS];   // 1..255; 0 означает 256
    uint8_t div[PL_SEQ_PATS];   // делитель шага 0..PL_SEQ_DIVS-1
    uint8_t cell[PL_SEQ_ROWS][PL_SEQ_CELLS], rep[PL_SEQ_ROWS];
    uint8_t run, edit, bpm;
} pl_seq_meta_t;
typedef struct {
    uint8_t synth, pat, offset;
    uint8_t steps[PL_SEQ_CHUNK_STEPS];
} pl_seq_chunk_t;
typedef struct {
    uint8_t synth;
    uint8_t pat[PL_SEQ_PATS][PL_SEQ_STEPS];
    uint8_t oct[PL_SEQ_PATS]; // окно + 2 (0..4)
    uint8_t scale[PL_SEQ_PATS];
    uint16_t len[PL_SEQ_PATS];   // длина такта 1..PL_SEQ_STEPS
    uint8_t div[PL_SEQ_PATS];   // делитель шага 0..PL_SEQ_DIVS-1
    uint8_t cell[PL_SEQ_ROWS][PL_SEQ_CELLS], rep[PL_SEQ_ROWS];
    uint8_t run, edit, bpm;
} pl_seq_dump_t;
typedef struct {
    uint8_t synth, pat, step, row, cell, n, run, bpm; // n - проход строки; bpm - темп, по которому идём
} pl_seq_pos_t;

// 8-дорожечный секвенсер ударки: порядок как у pl_drum.h (KICK, SNARE, CLAP, HATS, CYM, TOMS, RIM, BELL).
#define PL_DSEQ_DRUMS 8
#define PL_DSEQ_PATS 8
#define PL_DSEQ_STEPS 32
#define PL_DSEQ_ROWS 8
#define PL_DSEQ_CELLS 8
#define PL_DSEQ_SWING_MAX 3
#define PL_DSEQ_DIVS 6
#define PL_DSEQ_DIV_16 0
#define PL_DSEQ_DIV_8T 5
// Байт шага: 0-1 уровень (OFF, GHOST, HIT, ACCENT), 2-4 вариант барабана, 5-6 дробь (1, 2 или 3 удара).
#define PL_DSEQ_OFF 0
#define PL_DSEQ_GHOST 1
#define PL_DSEQ_HIT 2
#define PL_DSEQ_ACCENT 3
enum { PL_DSEQ_HAT_CLOSED = 0, PL_DSEQ_HAT_OPEN = 1, PL_DSEQ_HAT_MIX = 2 };
enum { PL_DSEQ_TIME_HAT = 0, PL_DSEQ_TIME_RIDE = 1 };
#define PL_DSEQ_HAT_SUB_CLOSED 0
#define PL_DSEQ_HAT_SUB_OPEN 1
#define PL_DSEQ_HAT_SUB_PEDAL 2
#define PL_DSEQ_CYM_SUB_RIDE 0
#define PL_DSEQ_CYM_SUB_BELL 1
#define PL_DSEQ_CYM_SUB_CRASH 2
#define pl_dseq_step_lv(v) ((int)((v) & 0x03))
#define pl_dseq_step_sub(v) ((int)(((v) >> 2) & 0x07))
#define pl_dseq_step_roll(v) ((int)(((v) >> 5) & 0x03))
static inline uint8_t pl_dseq_make_step(int lv, int sub, int roll)
{
    return (uint8_t)((lv & 0x03) | ((sub & 0x07) << 2) | ((roll & 0x03) << 5));
}

typedef struct {
    uint8_t len[PL_DSEQ_PATS];
    uint8_t div[PL_DSEQ_PATS];
    uint8_t swing[PL_DSEQ_PATS];
    uint8_t cell[PL_DSEQ_ROWS][PL_DSEQ_CELLS];
    uint8_t rep[PL_DSEQ_ROWS];
    uint8_t run, edit;
} pl_dseq_meta_t; // 98 байт

typedef struct {
    uint8_t pat, drum;
    uint8_t steps[PL_DSEQ_STEPS];
} pl_dseq_pat_drum_t; // 34 байта

typedef struct {
    uint8_t pat, step, row, cell, n, run;
} pl_dseq_pos_t; // 6 байт

typedef struct {
    uint8_t pat[PL_DSEQ_PATS][PL_DSEQ_DRUMS][PL_DSEQ_STEPS];
    uint8_t len[PL_DSEQ_PATS];
    uint8_t div[PL_DSEQ_PATS];
    uint8_t swing[PL_DSEQ_PATS];
    uint8_t cell[PL_DSEQ_ROWS][PL_DSEQ_CELLS];
    uint8_t rep[PL_DSEQ_ROWS];
    uint8_t run, edit;
} pl_dseq_dump_t; // 2146 байт

// Таблица чашки (256 x int16, little-endian) в 4 кадрах по 64 точки: номер таблицы + точки; в последнем ещё
// 6 модуляций, счётчик прыжков и флаги. Нагрузка кадра не больше 255 байт, вся таблица - 512.
#define PL_PETRI_POINTS 256
#define PL_PETRI_PART 129      // номер + 64 точки
#define PL_PETRI_PART_MAX 137  // последняя: + 6 модуляций, прыжки, флаги
typedef struct {
    uint8_t seq, have; // номер собираемой таблицы, биты пришедших частей
    int16_t tab[PL_PETRI_POINTS];
    int8_t mods[6];
    uint8_t jumps, flags;
} pl_petri_rx_t;
// Голос с типом PETRI по сырым значениям: 0..3 (первый по порядку V1..V4), -1 - ни один.
// Чашка одна на синт: таблица идёт всем активным PETRI-голосам.
int pl_petri_synth(const uint8_t raw[PL_PAGES][PL_KNOBS]);
// Нагрузки 4 кадров (типы PL_PETRI_0 + k) и их длины.
void pl_petri_split(const int16_t tab[PL_PETRI_POINTS], const int8_t mods[6], uint8_t jumps, uint8_t seq,
                    uint8_t out[4][PL_PETRI_PART_MAX], size_t len[4]);
// Часть таблицы; 1 - собраны все 4 части одного номера (таблица в r). Часть другого номера начинает сборку заново.
int pl_petri_collect(pl_petri_rx_t *r, uint8_t type, const uint8_t *payload, size_t len);

// Песня демо, режим дрона или режим секвенсера в снимке.
enum { PL_DEMO_METAL, PL_DEMO_ACID, PL_DEMO_DRONE, PL_DEMO_SEQ, PL_DEMO_SONGS = PL_DEMO_DRONE };
#define PL_MODE_LIVE 4 // PL_MODE с BSP: играть с BSP (не дрон); вне PL_DEMO_*, чтобы не спутать с песней
// Годится ли режим mode для PL_MODE: без BSP (live 0) - любой PL_DEMO_*, с BSP - PL_MODE_LIVE или PL_DEMO_DRONE.
int pl_mode_ok(int live, int mode);

// Нагрузки - только байты, без выравнивания.
typedef struct {
    uint8_t mode;     // 0 демо, 1 live
    uint8_t bsp_page; // страница BSP
    uint8_t raw[PL_PAGES][PL_KNOBS];
    uint8_t demo; // песня демо PL_DEMO_*
} pl_snapshot_t;

// Вторая часть снимка: с 15-й страницей весь снимок не влезает в 255 байт кадра.
typedef struct {
    uint8_t bsp_pos[PL_KNOBS];                // 0xFF - энкодер не крутили
    uint8_t held[(PL_PAGES * PL_KNOBS) / 8]; // бит page * 16 + enc: ручка ждёт подхвата BSP
    uint8_t reverb[PL_REVERB_KNOBS];         // посылы V1..V4, ударки, DECAY, DAMP, WIDTH
    uint8_t pitch[PL_PITCH_KNOBS];           // шаг слайда S1, S2, строй, GATE S1, S2
} pl_snapshot2_t;

typedef struct {
    uint8_t page, enc, value, src, bsp_pos, held; // src: 0 BSP, 1 демо, 2 панель
} pl_knob_t;

typedef struct {
    uint8_t page, enc, value;
} pl_set_t;

// Цель слота своей страницы: pe = страница << 4 | энкодер (с 0), PL_NONE - пусто.
typedef struct {
    uint8_t pe, lo, hi;
} pl_target_t;

typedef struct {
    uint8_t up;                              // своя страница 0..5
    pl_target_t t[PL_KNOBS - 1][PL_TARGETS]; // слоты энкодеров 1..15 (индексы)
    uint8_t val[PL_KNOBS - 1];               // значение слота (у псевдонима - цели)
    uint8_t held[2];                         // бит enc - 1: слот ждёт подхвата BSP
} pl_custom_t;

typedef struct {
    uint8_t up, enc, idx, pe, lo, hi; // pe PL_NONE - убрать цель idx
} pl_custom_edit_t;

typedef struct {
    uint8_t page, enc; // page PL_NONE - пусто
} pl_mod_target_t;

typedef struct {
    uint8_t mod;                       // модулятор 0..3
    uint8_t knob[PL_KNOBS];            // значения ручек модулятора
    pl_mod_target_t t[PL_MOD_TARGETS]; // цели 0..3
    uint8_t held[2];                   // бит enc - 1: ручка ждёт подхвата BSP
} pl_mod_t;

typedef struct {
    uint8_t mod, idx, page, enc; // page PL_NONE - убрать цель idx
} pl_mod_edit_t;

enum { PL_SCENE_RECALL, PL_SCENE_STORE };
typedef struct {
    uint8_t op, n, bars;
} pl_scene_t;

typedef struct {
    uint8_t used, cur, state; // cur PL_NONE - не вызывали; state 0 нет, 1 ждём такт, 2 идёт
} pl_scene_state_t;

typedef struct {
    uint8_t idx;                          // слот сцены 0..PL_SCENES-1
    uint8_t used;                         // 1 - занята, 0 - пуста
    uint8_t knob[PL_PAGES][PL_KNOBS - 1]; // страницы 0..14, энкодеры 1..15 (0xFF - UNSET)
    uint8_t user0[PL_KNOBS - 1];          // USER 1 (MACRO), энкодеры 1..15
} pl_scene_data_t;

// Кадр в out (не меньше 4 + len), возвращает его длину; len больше PL_PAYLOAD_MAX - 0.
// Номер страницы, как на экране BSP: свои 10-15, слои 16-17, чашка 18, у Grids и BUS нет (-1); номера страниц в
// кадрах - внутренние.
int pl_page_bsp(int page);

int pl_pack_seq_len(uint8_t *out, int synth, int pat, int len);
int pl_pack_seq_div(uint8_t *out, int synth, int pat, int div);
int pl_pack_seq_dup(uint8_t *out, int synth, int pat);
int pl_pack_voice_route(uint8_t *out, int voice, int mode, int target);
int pl_pack_seq_lock(uint8_t *out, int synth, int pat, int step, int enc, int val);
int pl_pack_seq_hold(uint8_t *out, int synth, int pat, int step);


size_t pl_encode(uint8_t type, const void *payload, size_t len, uint8_t *out);

typedef struct {
    uint8_t buf[PL_FRAME_MAX + 1];
    size_t n;    // байт в buf
    size_t used; // длина выданного кадра: убрать перед следующим разбором
} pl_rx_t;

void pl_rx_init(pl_rx_t *r);
// Байт с линии; 1 - собран кадр (payload живёт до следующего вызова pl_rx_*).
int pl_rx_feed(pl_rx_t *r, uint8_t byte, uint8_t *type, const uint8_t **payload, size_t *len);
// Следующий уже собранный кадр без нового байта (после ложного синхробайта их может быть несколько).
int pl_rx_next(pl_rx_t *r, uint8_t *type, const uint8_t **payload, size_t *len);
