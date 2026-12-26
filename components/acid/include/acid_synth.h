#pragma once
#include <stddef.h>
#include <stdint.h>

#include "acid_drive.h"
#include "acid_dseq.h"
#include "acid_drummer.h"
#include "acid_drums.h"
#include "acid_env.h"
#include "acid_beat.h"
#include "acid_clock.h"
#include "acid_cym.h"
#include "acid_filter.h"
#include "acid_shape.h"
#include "acid_fx.h"
#include "acid_kick.h"
#include "acid_midi.h"
#include "acid_osc.h"
#include "acid_perc.h"
#include "acid_petri.h"
#include "acid_plaits.h"
#include "acid_reverb.h"
#include "acid_seq.h"
#include "acid_tonal.h"
#include "acid_vfilt.h"
#include "acid_wt_engine.h"
#include "acid_poly_va.h"
#include "acid_poly_ep.h"

#define ACID_SPLIT_MAX 64
#define ACID_TYPE_PETRI (1 + ACID_PLAITS_MODELS)      // 25 - чашка Петри (на любом голосе)
#define ACID_TYPE_DRAW (2 + ACID_PLAITS_MODELS)       // 26 - нативный 2D-вейвтейбл DRAW
#define ACID_TYPE_POLY_VA (3 + ACID_PLAITS_MODELS)    // 27 - полифонический VA (заглушка до 4b)
#define ACID_TYPE_POLY_EP (4 + ACID_PLAITS_MODELS)    // 28 - полифонический EP (заглушка до 4c)
#define ACID_TYPES (5 + ACID_PLAITS_MODELS)           // 29 активных типов 0..28
#define ACID_TYPE_OFF ACID_TYPES                      // 29 - тип «выкл», доступен на всех V1..V4
#define ACID_TYPE_COUNT (ACID_TYPES + 1)              // 30 номеров типов 0..29
#define ACID_KNOBS 16
#define KNOB_NONE 0xFF
#define DRIVE_ENC 13 // энкодеры 14-16 страницы синта: перегруз, тон, вой (у 303 и Plaits одни)
// Страницы ручек внутри: 0-9 штатные, 10-11 слои синтов (V3/V4), 12 Grids, 13 чашка Петри, 14 шины голосов;
// свои страницы - следом (acid_custom.h). На BSP номера другие: свои 10-15, слои 16-17, чашка 18, у Grids и BUS
// номера нет - перевод только на границе (энкодер 1).
#define ACID_PAGES 15
#define ACID_PAGE_LAYER1 10
#define ACID_PAGE_GRIDS 12
#define ACID_PAGE_PETRI 13
#define ACID_PAGE_BUS 14
#define ACID_PAGE_REVERB 28 // только панель: номера BSP нет
#define ACID_PAGE_PITCH 29  // только панель (подэкран GLIDE): шаг слайда синтов 1-2 и строй, номера BSP нет
#define ACID_PITCH_KNOBS 5
// Ручки 1-2: слайд гладко, лесенкой, полулесенкой или лесенкой с артикуляцией фильтра на ступенях.
enum { ACID_GLIDE_SMOOTH, ACID_GLIDE_SEMI, ACID_GLIDE_QUARTER, ACID_GLIDE_SEMI_RAMP, ACID_GLIDE_QUARTER_RAMP,
       ACID_GLIDE_SEMI_ART, ACID_GLIDE_QUARTER_ART, ACID_GLIDES };

// Режимы маршрутизации нот для любого голоса voice[0..3]:
// OWN - своя дорожка секвенсера k и MIDI канал 5 + k; LAYER - унисон с target; DUO - чередование с target;
// POLY - участие в полифонической группе с лидером target (заглушка до 4a).
enum {
    ACID_ROUTE_OWN = 0,
    ACID_ROUTE_LAYER,
    ACID_ROUTE_DUO,
    ACID_ROUTE_POLY,
    ACID_ROUTES
};

typedef struct {
    uint8_t mode, target; // mode ACID_ROUTE_*, target голос 0..3 (для OWN не используется)
} acid_voice_route_t;

// Ручка 3: строй от тоники страницы 9 (ROOT). Равномерный - прежняя высота бит в бит.
enum { ACID_TUNING_EQUAL, ACID_TUNING_JUST, ACID_TUNING_PYTHAG, ACID_TUNING_MEANTONE, ACID_TUNING_RAST,
       ACID_TUNING_BAYATI, ACID_TUNINGS };
#define ACID_REVERB_KNOBS 8
#define ACID_PAGE_MOD1 24
#define ACID_BSP_PETRI 18
#define ACID_BSP_MOD_FIRST 19
#define ACID_BSP_USER_FIRST 10
#define ACID_BSP_LAYER1 16

// Голоса: 0-3 = V1/V2 (бывшие slot[0..1]) и V3/V4 (бывшие layer[0..1]).
#define ACID_SLOTS 2
#define ACID_VOICES 4
// Пул активных чашек Петри: не больше двух голосов одновременно могут быть PETRI.
#define ACID_PETRI_ACTIVE 2

// Шина голоса: громкость, панорама и посылы (страница BUS и подэкран REVERB).
typedef struct {
    float gain, gain_s;
    float pan_l, pan_r, pan_l_s, pan_r_s;
    float delay_send, delay_s;
    float reverb_send, reverb_s;
} acid_voice_bus_t;

// Голос (до 1b-1 назывался слотом): тип синтеза, ручки по типам, стек нот, движок и шина.
typedef struct {
    int idx;           // родительский синт 0 или 1: тональность, каналы
    int type;          // звучащий тип
    int sel_type;      // выбранный тип (звучит после ухода текущего)
    int next_type;     // куда переходим после ухода звука
    int fade;          // смена типа: > 0 уход звука, < 0 приход, сэмплов осталось
    uint8_t switch_pending; // уход дошёл до нуля: type_switch ждёт фазы событий
    int half;          // слой на половинной частоте: считается каждый второй сэмпл
    int hph;           // фаза половинной частоты: 1 - этот сэмпл посчитан
    float hlast;       // последний посчитанный сэмпл слоя
    uint8_t knob[ACID_TYPE_OFF][ACID_KNOBS]; // сырые CC энкодеров по активным типам 0..28, OFF места не занимает

    acid_osc_t osc;
    acid_ladder_t flt;
    acid_drive_t drv;  // перегруз голоса: энкодеры 14-16 у 303 и Plaits
    acid_decay_t fenv;
    acid_amp_t amp;
    float tail_gain;   // усиление хвоста фильтра после остановки движка
    acid_voice_bus_t bus; // шина голоса: громкость, панорама, посылы
    float pitch_log2;  // текущая высота, log2(Гц)
    float target_log2;
    float glide_coef;
    float glide_s;      // время ступени / глайда в секундах
    float gstep, ginv;  // слайд лесенкой: ступень в октавах (1/12, 1/24) и обратная; 0 - гладко
    float gstep_inc;    // приращение фазы ступени на сэмпл (1 / (glide_s * sr))
    float gphase;       // прогресс текущей ступени [0, 1)
    int gramp;          // полулесенка: полшага на ступени, полшага съезд к следующей
    int gart;           // артикуляция ступеней: на каждой ступени заново бьёт огибающая
    float ggate;        // доля ступени / удара ретриггера с открытым гейтом (1.0 - легато)
    int rtg_gate_left;  // сэмплов до закрытия гейта удара ретриггера (-1 - не активен)
    float seq_inc;      // при != 0: линейный съезд pitch_log2 за сэмпл (слайд секвенсера, SMOOTH)
    float seq_step_inc; // при > 0: частота ступеней лесенки для слайда секвенсера
    int gliding;
    float accent_gain;
    float fenv_amount; // Гц на пике огибающей фильтра
    float res;
    int wave;          // 0 пила, 1 меандр
    float g;           // коэффициент фильтра с управляющей частоты
    acid_ladder_coefs_t lc; // величины ladder от g и res: в сэмпле без делений
    acid_shape_t shape;
    int ctrl_left;     // сэмплов до следующего пересчёта
    float ctl_log2, ctl_hz; // высота прошлого пересчёта и её частота: exp2f только когда высота сдвинулась
    // Ручки: их крутят энкодеры (BSP или демо), до этого стартовые значения.
    float cut_base;    // базовый срез, Гц (в режиме трека его задаёт автоматизация)
    float env_hz;      // глубина огибающей фильтра обычной ноты, Гц
    float decay_s;     // спад огибающей фильтра обычной ноты
    float accent_amt;  // усиление громкости акцента
    float gain;        // громкость в миксе
    float gain_s;      // сглаженная громкость в миксе
    float gain_coef;   // коэффициент сглаживания громкости на сэмпл
    int transpose;     // полутоны
    // Live: ноты от MIDI.
    int8_t held[8];    // удерживаемые ноты, последняя сверху
    uint8_t held_src[8]; // исходная нота аккорда/поли-группы (0xFF - прямая нота)
    uint32_t held_at[8]; // когда нажата (now)
    uint32_t press_at, release_at; // для voice stealing в POLY: последнее нажатие и отпускание
    int nheld;
    uint32_t now;      // сэмплов с init
    int pend_note;     // короткая нота с отложенным отпусканием (дребезг пэда), -1 если нет
    uint32_t pend_at;  // когда отпустить
    // Plaits.
    acid_plaits_t *plaits;
    acid_plaits_params_t pp;
    float pbuf[ACID_PLAITS_BLOCK];
    int ppos;          // позиция в pbuf
    int retrig;        // новая нота: опустить триггер на один блок
    int accented;      // текущая нота с акцентом
    float p_accent;    // насколько обычная нота тише акцентной, 0..0.75
    int idle;          // блоков тишины подряд: молчащий Plaits не считаем
    // Нативный DRAW (тип 26): осциллятор 2D-вейвтейбла, общий SVF/огибающая и частота на подкусок.
    acid_wt_engine_t wt;
    acid_vfilt_t wvf;
    float wt_f0;
    // Полифонический нативный движок (тип 27 POLY VA; тип 28 POLY EP - в том же union).
    union {
        acid_poly_va_t va;
        acid_poly_ep_t ep;
    } poly;
    // Чашка Петри: указатель на свой слот пула (NULL - голос не PETRI).
    acid_petri_t *pet;
    float pet_env;                  // глубина огибающей фильтра 0..1 (до 6 октав)
    float pet_cut_oct;              // log2 среза: считается при смене ручки, не в рендере
    float pet_mod[ACID_PETRI_MODS]; // модуляции звучащей таблицы, сглаженные
} acid_voice_t;

// Историческое имя типа: оставлено для совместимости сигнатур.
typedef acid_voice_t acid_slot_t;

// Источники с ручкой панорамы. Бочка всегда в центре.
enum { ACID_PAN_SYNTH1, ACID_PAN_SYNTH2, ACID_PAN_HAT, ACID_PAN_CLAP, ACID_PAN_SNARE, ACID_PANS };

// Два синта и ударка, играют от MIDI (BSP или демо-трек). Поля публичные ради тестов, снаружи не трогать.
typedef struct acid_synth {
    float sr;
    acid_voice_t voice[ACID_VOICES]; // 0-1 - V1/V2 (бывшие slot), 2-3 - V3/V4 (бывшие layer)
    // Пул голосов чашки Петри: статический, без malloc; назначен не более чем двум активным PETRI-голосам.
    acid_petri_t petri_pool[ACID_PETRI_ACTIVE];
    float petri_depth[3];           // маршруты: пожиратели -> срез, мутаген -> резонанс, вихрь и прыжок -> огибающая
    uint8_t auto_half[ACID_VOICES]; // единый Auto-Eco по голосам (индекс voice[k]): половинная частота
    // Измерения для планировщика и Auto-Eco (мкс за кусок): пишет фаза событий/рендера ядра 1.
    int sched_us[ACID_VOICES];
    int sched_drums_us, sched_side_us, sched_rev_us, sched_ev_us, sched_fx_us;
    uint16_t eco_calm; // гистерезис Auto-Eco: вызовы подряд ниже порога возврата
    acid_kick_t kick;
    acid_hat_t hat;
    acid_clap_t clap;
    acid_snare_t snare;

    // Микс: его крутят ручки, до этого стартовые значения.
    float kick_gain, hat_gain, clap_gain, snare_gain;
    float drive, master;
    float mix_coef, drive_s, master_s;
    float kick_vel, hat_vel, clap_vel, snare_vel; // velocity последнего удара, 0..1
    // Звук ударки (ручки страницы 1): сеттеры голосов берут все параметры сразу.
    float kick_tune, kick_sweep, kick_pitch_s, kick_amp_s;
    float hat_tone, hat_closed_s, hat_open_s;
    float clap_tone, clap_tail_s;
    float snare_tune, snare_snappy, snare_decay_s;
    acid_pump_t pump;  // пампинг от ноты бочки (страница 0, энкодеры 10-11)
    acid_djf_t djf;    // DJ-фильтр мастера (страница 0, энкодеры 12-13)
    // Страница 8: хруст, дилэй, статтер по темпу MIDI clock.
    acid_clock_t clock;
    uint32_t clock_now; // сэмплов с init: время для тиков клока
    acid_crush_t crush;
    acid_delay_t delay;
    acid_stutter_t stutter;
    int16_t *fx_mem;   // буфер дилэя, выделяется один раз (s обнулён до первого init)
    float *st_mem;     // буфер статтера, так же
    float send1, send2, send_drums; // посылы в дилэй 0..1
    float send1_s, send2_s, send_drums_s;
    acid_reverb_t reverb;
    float *rv_mem;                  // линии ревёрба, внутренняя память
    float rv_wet, rv_send1, rv_send2, rv_send_drums;
    float rv_wet_s, rv_send1_s, rv_send2_s, rv_send_drums_s;
    float rv_narrow;                // 0 - полная ширина wet, 0.5 - моно
    float rv_duck;                  // ступень 3: уход за 10 мс, затем DSP стоит
    uint8_t rv_raw[ACID_REVERB_KNOBS];
    float midi_hz[128], midi_log2[128]; // без строя и fine, вычисляются один раз при инициализации
    uint8_t pitch_raw[ACID_PITCH_KNOBS]; // подэкран PITCH: шаг слайда синтов 1-2, строй
    float rv_prev[ACID_SPLIT_MAX];  // посыл прошлого куска для цельного рендера
    float pan_l[ACID_PANS], pan_r[ACID_PANS]; // усиления каналов по источникам
    float pan_l_s[ACID_PANS], pan_r_s[ACID_PANS];
    int dl_time, dl_fb, dl_tone;    // сырые ручки дилэя
    acid_tonal_t tonal; // страница 9: круг транспозиций синтов по тактам
    // Тарелки (страница 2): набор сэмплов снаружи, NULL - молчат. Сырые ручки: крэш, райд.
    acid_cym_t cym;
    const acid_bank_t *bank;
    uint8_t cym_tail[2], cym_tune[2], cym_pan[2];
    acid_perc_t perc; // страницы 3-5: томы, рим, ковбелл
    // Ступень защиты: 0 нет, 1 перкуссия и тарелки на одном голосе, 2 слои на половинной частоте,
    // 3 приглушён младший по приоритету слой (или единственный слой и реверб), 4 оба слоя и реверб.
    int tight, calm;  // ступень; спокойных блоков
    int hot;          // блоков подряд выше порога на ступени 1 или 2
    int calm_need, was2; // спокойных блоков для ухода со ступеней слоёв 2-3 (растёт при повторах); заходили на них с последнего 0
    float layer_duck[ACID_SLOTS]; // громкость слоёв от защиты: 0 - слой не считается
    float load_avg;   // сглаженная нагрузка блоков
    // Зеркало для панели: сырые значения страниц 0-2 и 8 (у синтов, перкуссии и тональности - свои knob[]).
    uint8_t raw[ACID_PAGES][ACID_KNOBS];
    // Автобарабаны (страница Grids): шаги от клока, барабанщик шлёт ноты в ударку на тике, не в рендере.
    acid_beat_t beat;
    acid_drummer_t drummer;
    int grids_step;      // шаг паттерна Grids 0..31 последнего сыгранного шага, -1 - выключен или стоп
    uint32_t grids_hits; // нот от Grids с init
    int grids_swing;     // свинг текущего шага: ручку SWING берём на границе шага, иначе шаг сыграл бы дважды или пропал
    acid_seq_t *seq;     // встроенный секвенсер (живёт вне синта), NULL - нет (демо, дрон)
    acid_dseq_t *dseq;   // 8-дорожечный секвенсер ударки (живёт вне синта), NULL - нет
    uint16_t lid_mute; // биты 0..3 голосов и 4..11 барабанов в порядке PL_DRUM_*
    uint32_t lid_held[ACID_SEQ_SYNTHS][4];
    uint32_t bsp_held[ACID_SEQ_SYNTHS][4]; // ноты, зажатые BSP на синтах 0..3 (бит ноты): общую ноту отпускает последний
    acid_voice_route_t route[ACID_VOICES]; // маршрутизация нот каждого голоса (mode, target)
    uint8_t duo_rr[ACID_VOICES];           // счётчик round-robin для DUO группы лидера
    int8_t duo_last_voice[ACID_VOICES];    // последний сработавший голос DUO группы (-1 - нет)
    int page; // 0 микс, 1 ударка, 2 ударка 2, 3 томы, 4 рим, 5 ковбелл, 6 синт 1, 7 синт 2, 8 эффекты, 9 тональность
    int drone; // режим дрона: оба синта непрерывно тянут ноту, её высоту ведёт страница 9 TONAL
    uint8_t mod_base[ACID_PAGES][ACID_KNOBS]; // 0xFF - ручка не под модуляцией; иначе её база
    uint16_t mod_mask[ACID_PAGES];            // биты ручек под оверлеем базы
    uint16_t mod_unset[2 * ACID_SLOTS];       // биты ручек синтов и слоёв, бывших KNOB_NONE до оверлея
    uint16_t trig;                            // события запусков модуляторов за кусок (ACID_TRIG_*)
    uint8_t lock_base[ACID_SEQ_SYNTHS][ACID_KNOBS];
    uint16_t lock_mask[ACID_SEQ_SYNTHS];

    uint8_t rv_both_layers; // снимок на фазе событий: оба слоя V3/V4 активны (для rv_duck в миксе)
    uint8_t chord;     // BUS 13: 0 выкл, 1..42 квинта, 43..85 трезвучие, 86..127 септаккорд
    uint8_t last_note_mask; // маска голосов последней ноты (для POLY/аккордов в секвенсере)
    int save;          // ручка или тип поменялись: память ручек пора записать
} acid_synth_t;

#define ACID_DRONE_NOTE 36 // базовая нота дрона по умолчанию (C2, 65.41 Гц)


// Память ручек для flash: метка v14, типы и сырые ручки 4 голосов (29 активных типов; OFF места не занимает),
// тональность, затем ручки страниц без своих knob[] (микс, ударка, тарелки, перкуссия, эффекты, Grids, чашка, BUS),
// 8 ручек реверба, 5 ручек подэкрана PITCH и маршруты голосов (mode, target).
#define ACID_SAVED_PAGES 10
#define ACID_SYNTH_BLOB (ACID_SYNTH_BLOB_V13 + ACID_VOICES * ACID_KNOBS)
#define ACID_SYNTH_BLOB_V13 (4 + ACID_VOICES * (1 + ACID_TYPE_OFF * ACID_KNOBS) + ACID_TONAL_KNOBS + \
                         ACID_SAVED_PAGES * ACID_KNOBS + ACID_REVERB_KNOBS + ACID_PITCH_KNOBS + 2 * ACID_VOICES)


// Умолчания всех ручек, тишина до первой ноты.
void acid_synth_init(acid_synth_t *s, float sr);
// Синхронизация POLY-группы: параметры/тип/ручки лидера копируются ведомым (без повторного пересчёта).
void acid_synth_poly_sync(acid_synth_t *s, int leader);
void acid_synth_poly_sync_all(acid_synth_t *s);
// Режим дрона: 1 - запустить бесконечное звучание обоих синтов (и слоёв) под управлением 9 TONAL, 0 - отпустить.
void acid_synth_set_drone(acid_synth_t *s, int on);
// Номер страницы на экране BSP -> страница внутри и обратно; не страница - -1.
int acid_page_from_bsp(int v);
int acid_page_to_bsp(int page);
// Набор сэмплов тарелок; init сбрасывает в NULL, после init ставить заново.
void acid_synth_set_bank(acid_synth_t *s, const acid_bank_t *b);
// Нагрузка прошлого блока (время рендера / бюджет блока), звать между блоками. Среднее (~ACID_LOAD_AVG блоков) выше ACID_LOAD_HIGH
// перкуссия и тарелки уходят на один голос (лишние за 5 мс), назад - после ACID_LOAD_CALM блоков ниже
// ACID_LOAD_LOW: перегруз блока лавинный, лучше беднее звук, чем обрыв в тишину.
#define ACID_LOAD_HIGH 0.9f
#define ACID_LOAD_LOW 0.75f
#define ACID_LOAD_CALM 250 // 0.5 с блоками по 2 мс
#define ACID_LOAD_AVG 8.0f
#define ACID_LOAD_OVER 1.0f // среднее выше бюджета: перкуссия не спасёт, слои сразу на половинную частоту
#define ACID_LOAD_STEP 50 // блоков подряд выше порога - ступень выше (1 -> 2 половинная частота, 2 -> 3 слои молчат)
#define ACID_LOAD_SETTLE 25 // блоков на ступени 2, пока среднее не увидит половинную частоту: раньше не глушить
#define ACID_DUCK_DOWN (1.0f / 480.0f)  // за сэмпл: 10 мс до тишины
#define ACID_DUCK_UP (1.0f / 2400.0f)   // 50 мс назад
void acid_synth_set_load(acid_synth_t *s, float load);
void acid_synth_render(acid_synth_t *s, float *out, size_t n);
// Смены типа, чей уход закончился в рендере: звать в фазе событий ядра 1 между кусками.
void acid_synth_flush_switches(acid_synth_t *s);
// Рендер по частям (слот 1 на другом ядре): сырой выход слота k (сейчас только k = 1),
// затем всё остальное с готовым слотом 1 из буфера. Вместе звучат как acid_synth_render.
void acid_synth_render_slot(acid_synth_t *s, int k, float *out, size_t n); // k 0..3 - voice[k]
void acid_synth_render_with(acid_synth_t *s, float *out, size_t n, const float *slot1);
// Стерео: два плоских буфера. Моно-версии выше - среднее каналов.
void acid_synth_render_lr(acid_synth_t *s, float *l, float *r, size_t n);
void acid_synth_render_with_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *slot1);
// Тот же with_lr по ядрам, кусок n <= ACID_SPLIT_MAX. side - тарелки и перкуссия (их состояние трогает
// только он), src - синт 1 и ударка; side и src независимы и могут считаться одновременно на разных ядрах,
// mix сводит их со слотом 1 и прогоняет через эффекты. Вместе бит в бит как with_lr.
typedef struct {
    float cyl[ACID_SPLIT_MAX], cyr[ACID_SPLIT_MAX], pcl[ACID_SPLIT_MAX], pcr[ACID_SPLIT_MAX];
} acid_synth_side_t;
typedef struct {
    float y[ACID_SPLIT_MAX], kick[ACID_SPLIT_MAX], hat[ACID_SPLIT_MAX], clap[ACID_SPLIT_MAX], snare[ACID_SPLIT_MAX];
} acid_synth_src_t;
void acid_synth_render_side(acid_synth_t *s, acid_synth_side_t *side, size_t n);
void acid_synth_render_src(acid_synth_t *s, acid_synth_src_t *src, size_t n);
// Ударка отдельно от синта 1: тот же кусок, пишет kick/hat/clap/snare в src. Живёт на том ядре, где выгоднее.
void acid_synth_render_drums(acid_synth_t *s, acid_synth_src_t *src, size_t n);
// layer0, layer1 - слои синтов (acid_synth_render_layer), NULL - нет. rv_send принимает посыл текущего куска,
// rv_wl/rv_wr - wet прошлого куска от acid_synth_render_reverb.
void acid_synth_render_mix_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *slot1, const float *layer0,
                              const float *layer1, const acid_synth_src_t *src, const acid_synth_side_t *side, float *rv_send,
                              const float *rv_wl, const float *rv_wr);
// Обобщенный микс 4 голосов: vbuf[k] - готовый буфер voice[k] (на кусок вперёд), src - только ударка.
void acid_synth_render_mix_voices_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *const vbuf[ACID_VOICES],
                                     const acid_synth_src_t *src, const acid_synth_side_t *side, float *rv_send,
                                     const float *rv_wl, const float *rv_wr);
void acid_synth_render_reverb(acid_synth_t *s, const float *send, float *wl, float *wr, size_t n);
// Голос k отдельно (k = 0..3), уже с громкостью и половинной частотой: один и тот же путь для всех голосов.
void acid_synth_render_voice(acid_synth_t *s, int k, float *out, size_t n);
// Слой синта k (голос 2+k) отдельно, уже с громкостью.
void acid_synth_render_layer(acid_synth_t *s, int k, float *out, size_t n);

#include "acid_sched.h"
float acid_synth_pitch_hz(const acid_synth_t *s);
float acid_slot_pitch(const acid_voice_t *v); // звучащая высота голоса, log2 Гц (со ступенями слайда)
void acid_synth_set_route(acid_synth_t *s, int voice, int mode, int target);
int acid_synth_route(const acid_synth_t *s, int voice);
int acid_synth_route_target(const acid_synth_t *s, int voice);

// 1 и сброс флага, если с прошлого вызова ручка или тип синтеза поменялись (пора записать память во flash).
int acid_synth_take_save(acid_synth_t *s);
// Память ручек в blob размера ACID_SYNTH_BLOB и обратно. import: 1 - применено, 0 - чужой blob.
size_t acid_synth_export(const acid_synth_t *s, void *buf, size_t cap);
int acid_synth_import(acid_synth_t *s, const void *buf, size_t len);
// s перед первым init должен быть обнулён (static): init создаёт голоса Plaits один раз.
// Отпустить все ноты обоих синтов (BSP переподключился, демо сменилось на BSP). Хвосты доигрывают.
void acid_synth_notes_off(acid_synth_t *s);
// Свои рисунки Grids [PL_GRIDS_USER]: живут вне синта (переживают смену режима). NULL - свои источники молчат.
void acid_synth_use_grids(acid_synth_t *s, const pl_grids_pat_t *user);
// Встроенный секвенсер: играет с тика клока в фазе событий. NULL - отключить. Позиция с начала песни.
void acid_synth_use_seq(acid_synth_t *s, acid_seq_t *q);
// ▶/■ секвенсера синта (0 или 1) с панели; стоп сразу отпускает его ноту.
void acid_synth_seq_run(acid_synth_t *s, int synth, int on);
// Секвенсер ударки: играет с тика клока в фазе событий. NULL - отключить. Позиция с начала песни.
void acid_synth_use_dseq(acid_synth_t *s, acid_dseq_t *dq);
// ▶/■ секвенсера ударки (0 или 1) с панели.
void acid_synth_dseq_run(acid_synth_t *s, int on);
// Событие MIDI (от BSP или демо): синт 1 канал 5, синт 2 канал 6, барабаны канал 2, CC с любого.
void acid_synth_midi(acid_synth_t *s, const acid_midi_event_t *ev);
// Ручка любой страницы как CC энкодера на ней, страницу BSP не меняет. enc с 0 (0 - энкодер 1, страница; игнор).
void acid_synth_set_knob(acid_synth_t *s, int page, int enc, int v);
// Таблица чашки Петри (с панели) всем активным голосам: в фазе событий, как MIDI. Синт типа PETRI возьмёт
// её после текущего кроссфейда.
void acid_synth_petri(acid_synth_t *s, const acid_petri_frame_t *f);
// Действующее значение ручки 0..127 (как на экране BSP); нетронутая - умолчание. Вне диапазона - 0.
int acid_synth_knob(const acid_synth_t *s, int page, int enc);
// Парная ручка страницы-зеркала шин (MIX/FX <-> BUS): энкодер на парной странице и её номер, -1 - пары нет.
int acid_synth_bus_pair(int page, int enc, int *mirror_page);
// Пользовательская база ручки без временного наложения лока шага секвенсера.
int acid_synth_user_knob(const acid_synth_t *s, int page, int enc);
// События запусков с прошлого вызова (ACID_TRIG_*) и сброс маски; позиция клока в тиках (24 на четверть).
unsigned acid_synth_take_trig(acid_synth_t *s);
uint32_t acid_synth_clock_pos(const acid_synth_t *s);
// Оверлей модуляторов: плавная ли ручка сейчас, применить действующее значение (1 - звук пересчитан) и снять.
int acid_synth_knob_smooth(const acid_synth_t *s, int page, int enc);
int acid_synth_mod_apply(acid_synth_t *s, int page, int enc, int eff);
void acid_synth_mod_release(acid_synth_t *s, int page, int enc);
void acid_synth_mod_clear(acid_synth_t *s);
void acid_synth_seq_locks(acid_synth_t *s, int synth, const acid_seq_lock_t *locks, int n, uint16_t restore_mask);
