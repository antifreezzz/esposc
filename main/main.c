#include <math.h>
#include <stdio.h>
#include <string.h>

#include "acid.h"
#include "acid_demo.h"
#include "acid_draw.h"
#include "acid_wt.h"
#include "acid_link.h"
#include "acid_mem.h"
#include "acid_prof.h"
#include "acid_scene.h"
#include "audio_out.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_cpu.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lid_uart.h"
#include "acid_lid.h"
#include "acid_console.h"
#include "midi_in.h"
#include "nvs.h"
#include "panel_log.h"
#include "panel_uart.h"
#include "pl_load.h"
#include "samples_part.h"
#include "store.h"
#include "synth_ota.h"
#include "usb_host_task.h"
#include "usb_rec.h"

#define SR 48000
#define BLOCK 96 // 2 мс: короткий блок - меньше задержка от ноты до звука
#define BLOCK_US (BLOCK * 1000000 / SR)
#define CHUNK 32  // MIDI применяется между кусками; рендер идёт рывками, так что реальный джиттер ~5 мс
#define STATS_PERIOD_US (10 * 1000 * 1000)
#define QUIET_BLOCKS 500   // 1 с тишины на выходе: можно писать во flash
#define QUIET_PEAK 1e-4f
#define FADE_BLOCKS 25 // 50 мс ухода громкости при смене демо <-> BSP
#define DEMO_EVENTS 96

static const char *TAG = "main";

// Счётчик загрузок и причины последних сбросов в NVS (своё пространство "diag", не store.h): переживает и
// пропадание питания. Видно, сколько раз плата перезапускалась, пока COM был выдернут и лога не было.
#define BOOT_HIST 8
static char s_boot_str[80];

static void boot_count(void)
{
    uint32_t boots = 0;
    uint8_t hist[BOOT_HIST] = {0};
    size_t len = sizeof hist;
    nvs_handle_t h;
    if (nvs_open("diag", NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_u32(h, "boots", &boots);
        nvs_get_blob(h, "resets", hist, &len);
        memmove(hist + 1, hist, BOOT_HIST - 1);
        hist[0] = (uint8_t)esp_reset_reason();
        boots++;
        nvs_set_u32(h, "boots", boots);
        nvs_set_blob(h, "resets", hist, sizeof hist);
        nvs_commit(h);
        nvs_close(h);
    }
    int n = snprintf(s_boot_str, sizeof s_boot_str, "boot %lu, last resets", (unsigned long)boots);
    for (int i = 0; i < BOOT_HIST && i < (int)boots && n < (int)sizeof s_boot_str - 4; i++) {
        n += snprintf(s_boot_str + n, sizeof s_boot_str - n, " %d", hist[i]);
    }
}

static acid_synth_t s_synth;
static acid_demo_t s_demo;
static volatile int s_demo_on;   // играет демо: события от него, MIDI от BSP не слушаем
static volatile int s_demo_song; // номер песни в DEMO_SONGS или PL_DEMO_DRONE
static volatile int s_live;      // подключён MIDI-контроллер (BSP)
static int s_drone;              // режим дрона: тянутся оба синта, их ведёт страница 9 TONAL
static int s_drone_clk;          // кусков до следующего тика автономного клока дрона
static int s_seq_mode;           // режим СЕКВ без BSP: ручки пользователя, внутренний клок, секвенсер
// Паттерны (~16 КиБ) читаются по клоку. Внутреннюю память отдаём горячему коду рендера.
static acid_seq_t *s_seq;
static acid_seq_clk_t s_seq_clk; // внутренний клок секвенсера, когда клока BSP нет
static int s_seq_save;           // правили секвенсер: записать в тишине
static acid_dseq_t s_dseq;       // 8-дорожечный секвенсер ударки: переживает смену режима (STORE_DSEQ)
static int s_dseq_save;          // правили секвенсер ударки: записать в тишине
static pl_grids_pat_t s_gpat[PL_GRIDS_USER]; // свои рисунки Grids: переживают смену режима, во flash (STORE_GRIDS)
static int s_gpat_save;          // правили свой рисунок: записать в тишине
static acid_link_t s_link;       // панель: подхват BSP, глушение ручек демо
static acid_custom_t s_custom;   // свои страницы: переживают смену демо <-> live
static acid_mod_t s_mod;         // модуляторы: так же, во flash (STORE_MOD)
static acid_draw_t s_draw;       // свои формы MOD1..4: во flash (STORE_DRAW)
static int s_draw_save;          // правили форму MOD: записать в тишине
static acid_wt_t s_wt;           // 2D-вейвтейбл 4x4 типа DRAW: во flash (STORE_WT)
static int s_wt_save;            // правили вейвтейбл DRAW: записать в тишине
static uint8_t s_wt_osc[ACID_WT_OSC_SIZE] __attribute__((aligned(4))); // 16 интегрированных волн DRAW
static acid_lid_t s_lid;
static acid_console_t s_console;
static acid_scene_t s_scene;     // сцены: так же
static const acid_bank_t *s_bank; // тарелки из флэша, NULL - молчат

// Таблицы 2D-вейвтейбла DRAW (нативный C-движок). Звать в фазе событий: рендер обоих ядер стоит.
static void wt_apply_mask(uint16_t mask)
{
    for (int c = 0; c < ACID_WT_CELLS; c++) {
        if (mask & (uint16_t)(1u << c)) {
            acid_wt_osc_build_cell(&s_wt, c, s_wt_osc);
        }
    }
    acid_wt_engine_set_tables(s_wt_osc);
}

static void wt_apply(void)
{
    wt_apply_mask(0xFFFFu);
}

// Вариант B планировщика: все 4 голоса, ударка и тарелки/перкуссия считаются на кусок вперёд в пинг-понг
// буферы s_vbuf[4][2][CHUNK]. Пока ядро 1 сводит кусок c, оба ядра готовят c + 1; барьер w1 по ударке исчез,
// раскладка - чистый bin-packing max(c0, c1). События MIDI применяются до рендера c + 1, микс c берёт готовое.
static float s_vbuf[ACID_VOICES][2][CHUNK];
static acid_synth_src_t s_dsrc[2]; // ударка куска (kick/hat/clap/snare); y не используется
static acid_synth_side_t s_side_buf[2];
static float s_rv_send[2][CHUNK];
static float s_rv_wet_l[2][CHUNK], s_rv_wet_r[2][CHUNK];
static int s_pp_cur;           // индекс буферов куска, который сейчас сводится
static acid_split_t s_plan;    // раскладка следующего куска: пишет ядро 1 до notify, читает ядро 0 после
static TaskHandle_t s_synth_task;
static TaskHandle_t s_c0_task;
static int64_t s_slot1_worst_us;
static int64_t s_slot1_sum_us;
// Цена участков куска в тактах (прошлый кусок); пишет владелец участка, читает ядро 1 после барьера.
enum { SPL_V0, SPL_V1, SPL_V2, SPL_V3, SPL_DRM, SPL_SIDE, SPL_EV, SPL_FX, SPL_REV, SPL_INPUT, SPL_PANEL, SPL_MOD, SPL_SWITCH, SPL_N };
static volatile uint32_t s_spl_cyc[SPL_N];
// Цены частей худшего блока за период. Суммы параллельных участков не равны времени блока.
static uint32_t s_block_cyc[SPL_N];
static uint32_t s_peak_cyc[SPL_N];
static uint8_t s_eco_mask; // голоса, у которых Auto-Eco включался хотя бы на один кусок за период
#define SPL_CPU_MHZ 240

static inline uint32_t spl_mark(void)
{
    return esp_cpu_get_cycle_count();
}

static inline void spl_note(int k, uint32_t t0)
{
    s_spl_cyc[k] = esp_cpu_get_cycle_count() - t0;
}

// Для Auto-Eco берём медиану трёх кусков. Одиночная задержка ISR не
// повод менять частоту. Планировщик ядер и защита видят исходное время.
static inline int eco_sample(int k)
{
    static int prev[SPL_N], older[SPL_N];
    int a = older[k], b = prev[k], c = (int)(s_spl_cyc[k] / SPL_CPU_MHZ);
    older[k] = b;
    prev[k] = c;
    int lo = a < b ? a : b, hi = a > b ? a : b;
    return c < lo ? lo : c > hi ? hi : c;
}

// Публикация измерений в синт для Auto-Eco (фаза событий следующего куска).
static void sched_publish(void)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        s_synth.sched_us[k] = eco_sample(SPL_V0 + k);
    }
    s_synth.sched_drums_us = eco_sample(SPL_DRM);
    s_synth.sched_side_us = eco_sample(SPL_SIDE);
    s_synth.sched_ev_us = eco_sample(SPL_EV);
    s_synth.sched_fx_us = eco_sample(SPL_FX);
    s_synth.sched_rev_us = eco_sample(SPL_REV);
}

// Решение раз в кусок: цены участков в мкс, лучшая раскладка по acid_sched_choose.
static void split_plan(void)
{
    acid_sched_cost_t c = {
        .drums = (int)(s_spl_cyc[SPL_DRM] / SPL_CPU_MHZ),
        .side = (int)(s_spl_cyc[SPL_SIDE] / SPL_CPU_MHZ),
        .rev = (int)(s_spl_cyc[SPL_REV] / SPL_CPU_MHZ),
        .ev = (int)(s_spl_cyc[SPL_EV] / SPL_CPU_MHZ),
        .fx = (int)(s_spl_cyc[SPL_FX] / SPL_CPU_MHZ),
    };
    for (int k = 0; k < ACID_VOICES; k++) {
        c.voice_us[k] = (int)(s_spl_cyc[SPL_V0 + k] / SPL_CPU_MHZ);
    }
    s_plan = acid_sched_choose(&s_synth, &c);
}

// Статистика раз в 10 с печатается не из synth_task: строка в COM на 115200 блокирует ~15 мс,
// а в DMA ЦАПа запас 6-8 мс (недогруз каждые 10 с, слышно). Печать - задача стата на ядре 0.
typedef struct {
    uint32_t underruns, new_underruns, xfer_errors, petri;
    int guard, guard_peak, guard_changes;
    uint32_t over_budget, blocks, peak_cyc[SPL_N];
    uint8_t eco_mask;
    int64_t max_lag_us;
    uint8_t run_mask, drone, types[ACID_VOICES];
    int64_t worst_us, mean_us, slot1_worst_us, slot1_mean_us;
#ifdef ACID_PROFILE
    uint32_t prof_us[ACID_PROF_N];
#endif
} stats_msg_t;
static QueueHandle_t s_stats_q;
static volatile uint8_t s_ota_pending;     // образ ждёт подтверждения: synth_task взводит s_ota_confirm_due
static volatile uint8_t s_ota_confirm_due; // пора подтвердить образ (ставит synth_task)
static uint32_t s_ota_blocks;              // блоков с запуска: порог стабильного звука для подтверждения
static pl_load_acc_t s_load; // период индикатора загрузки панели: ядро 0 копит в slot1_task, ядро 1 - в цикле

// Стенд замеров (сборка с -DESPOSC_STRESS=1): вместо демо стресс-песня, BSP не слушаем, защита от перегруза
// выключена, чтобы видеть полную цену худшего случая.
#ifdef ESPOSC_SEQ_BENCH
#define DEMO_SONGS {&acid_metal_song, &acid_demo_song}
#define GUARD 1
#define MOD_BENCH 1
#define BENCH 1
#elif defined(ESPOSC_STRESS)
#ifdef ESPOSC_STRESS_LAYERS
#define DEMO_SONGS {&acid_stress_layers_song} // слои не влезают целиком: здесь проверяется защита, она включена
#define GUARD 1
#define MOD_BENCH 0
#elif defined(ESPOSC_STRESS_PETRI)
#define DEMO_SONGS {&acid_stress_petri_song}
#define GUARD 0
#define MOD_BENCH 0
#else
#define DEMO_SONGS {&acid_stress_song}
#define GUARD 0
#define MOD_BENCH 1
#endif
#define BENCH 1
#else
#define DEMO_SONGS {&acid_metal_song, &acid_demo_song} // порядок PL_DEMO_*: тап по статусу панели листает
#define BENCH 0
#define GUARD 1
#define MOD_BENCH 0
#endif
static const acid_demo_song_t *const s_songs[] = DEMO_SONGS;
#define NSONGS (int)(sizeof s_songs / sizeof s_songs[0])
#define MODE_SEQ (NSONGS + 1) // круг режимов без BSP: песни, дрон (NSONGS), секвенсер
_Static_assert(BENCH || (NSONGS == PL_DEMO_DRONE && MODE_SEQ == PL_DEMO_SEQ), "mode numbers shared with the panel");

static void core0_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int64_t t0 = esp_timer_get_time();
        int nxt = s_pp_cur ^ 1;
        uint32_t t_v = esp_cpu_get_cycle_count();
        uint32_t tk = spl_mark();
        acid_synth_render_side(&s_synth, &s_side_buf[nxt], CHUNK);
        spl_note(SPL_SIDE, tk);
        if (s_plan.drums_core == 0) {
            tk = spl_mark();
            acid_synth_render_drums(&s_synth, &s_dsrc[nxt], CHUNK);
            spl_note(SPL_DRM, tk);
        }
        for (int k = 0; k < ACID_VOICES; k++) {
            if (s_plan.voice_core[k] != 0) {
                continue;
            }
            tk = spl_mark();
            acid_synth_render_voice(&s_synth, k, s_vbuf[k][nxt], CHUNK);
            spl_note(SPL_V0 + k, tk);
        }
        (void)t_v;
        int64_t dt = esp_timer_get_time() - t0;
        s_slot1_worst_us = dt > s_slot1_worst_us ? dt : s_slot1_worst_us;
        s_slot1_sum_us += dt;
        s_load.c0_sum_us += (uint32_t)dt;
        s_load.c0_worst_us = (uint32_t)dt > s_load.c0_worst_us ? (uint32_t)dt : s_load.c0_worst_us;
        s_load.chunks++;
        xTaskNotifyGive(s_synth_task); // ядро 0 закончило свой кусок следующего буфера
    }
}

// Блок кусками по CHUNK, события MIDI (BSP или демо) перед каждым куском. Пока ядро 0 занято, ядро 1 трогает
// только своё состояние (синт 1, ударка, потом смесь и эффекты); к концу куска ядро 0 свободно.
// Событие связки панели и следом цели слота своей страницы.
static void to_panel(int n, acid_link_ev_t *lev)
{
    if (n) {
        panel_uart_send_knob(lev);
        while (acid_link_take(&s_link, lev)) {
            panel_uart_send_knob(lev);
        }
    }
}

static int s_proj_loading;
static int s_proj_finalize;

static void reset_project_state(void)
{
    acid_lid_release(&s_lid);
    s_lid.state.snap = 0;
    acid_synth_notes_off(&s_synth);
    acid_synth_init(&s_synth, (float)SR);
    acid_synth_set_bank(&s_synth, s_bank);
    acid_custom_init(&s_custom);
    acid_scene_init(&s_scene);
    acid_seq_init(s_seq);
    acid_dseq_init(&s_dseq);
    acid_draw_init(&s_draw);
    s_draw_save = 1;
    acid_wt_init(&s_wt);
    s_wt_save = 1;
    wt_apply();
    acid_mod_init(&s_mod, (float)CHUNK / (float)SR);
    acid_mod_use_draw(&s_mod, &s_draw);
    pl_grids_user_init(s_gpat);
    if (!s_live && (s_demo_on || s_drone)) {
        s_demo_on = 0;
        s_drone = 0;
        s_seq_mode = 1;
        s_demo_song = MODE_SEQ;
    } else if (s_live && s_drone) {
        s_drone = 0;
    }
    acid_synth_use_seq(&s_synth, (s_live || s_seq_mode) ? s_seq : NULL);
    acid_synth_use_dseq(&s_synth, (s_live && !s_drone) || s_seq_mode ? &s_dseq : NULL);
    acid_synth_use_grids(&s_synth, s_gpat);
    acid_synth_set_drone(&s_synth, 0);
    acid_seq_clk_init(&s_seq_clk);
    if (s_seq_mode) {
        acid_midi_event_t st = {.type = ACID_MIDI_START};
        acid_synth_midi(&s_synth, &st);
    }
    acid_link_init(&s_link);
    acid_link_use_custom(&s_link, &s_custom);
    acid_link_use_mod(&s_link, &s_mod);
    acid_link_use_seq(&s_link, s_seq);
}

// Правки своих страниц, целей модуляторов и сцены с панели, шаг перехода сцены. Перед каждым куском, как события MIDI.
static void custom_and_scenes(void)
{
    static uint8_t last_used, last_state;
    static int last_cur = -1;
    pl_custom_edit_t ed;
    while (panel_uart_receive_edit(&ed)) {
        int page = ed.pe == PL_NONE ? ACID_CUSTOM_NONE : ed.pe >> 4;
        acid_link_custom_edit(&s_link, ed.up, ed.enc, ed.idx, page, ed.pe & 15, ed.lo, ed.hi);
    }
    pl_mod_edit_t med;
    while (panel_uart_receive_mod_edit(&med)) {
        acid_link_mod_edit(&s_link, &s_synth, med.mod, med.idx, med.page, med.enc);
    }
    pl_scene_t sq;
    while (panel_uart_receive_scene(&sq)) {
        if (sq.op == PL_SCENE_STORE) {
            acid_scene_store(&s_scene, sq.n, &s_synth, &s_custom);
            panel_uart_scene_data_due(1u << sq.n);
        } else {
            acid_scene_recall(&s_scene, sq.n, sq.bars);
        }
    }
    pl_scene_data_t sd;
    while (panel_uart_receive_scene_data(&sd)) {
        if (sd.idx < ACID_SCENES) {
            if (sd.used) {
                s_scene.used |= (uint8_t)(1u << sd.idx);
                for (int pg = 0; pg < ACID_PAGES; pg++) {
                    s_scene.knob[sd.idx][pg][0] = 0;
                    for (int enc = 1; enc < ACID_KNOBS; enc++) {
                        s_scene.knob[sd.idx][pg][enc] = sd.knob[pg][enc - 1];
                    }
                }
                memset(s_scene.user[sd.idx], 0, sizeof s_scene.user[sd.idx]);
                for (int enc = 1; enc < ACID_KNOBS; enc++) {
                    s_scene.user[sd.idx][0][enc] = sd.user0[enc - 1];
                }
            } else {
                s_scene.used &= (uint8_t)~(1u << sd.idx);
            }
            s_scene.save = 1;
        }
    }
    if (acid_scene_step(&s_scene, &s_link, &s_synth)) {
        panel_uart_snapshot_due(); // переход: снимок не чаще 100 мс и в конце
    }
    if (s_link.custom_due) {
        panel_uart_custom_due(s_link.custom_due);
        s_link.custom_due = 0;
    }
    if (s_link.mod_due) {
        panel_uart_mod_due(s_link.mod_due);
        s_link.mod_due = 0;
    }
    if (s_scene.used != last_used || s_scene.cur != last_cur || s_scene.state != last_state) {
        last_used = s_scene.used;
        last_cur = s_scene.cur;
        last_state = (uint8_t)s_scene.state;
        panel_uart_scene_due();
    }
}

static inline int seq_run_mask(const acid_seq_t *seq)
{
    int mask = 0;
    for (int i = 0; i < ACID_SEQ_SYNTHS; i++) {
        mask |= (seq->t[i].run ? 1 : 0) << i;
    }
    return mask;
}

// Правки секвенсера с панели: в фазе событий, как ручки. Такты и песня пишутся во всех режимах (и в демо),
// ▶/■ - только где секвенсер играет (СЕКВ и live).
static void seq_frames(void)
{
    uint8_t type, p[PANEL_SEQ_MAX];
    while (panel_uart_receive_seq(&type, p)) {
        switch (type) {
        case PL_SEQ_STEP: acid_seq_set_step(s_seq, p[0], p[1], p[2], p[3]); break;
        case PL_SEQ_OCT: acid_seq_set_oct(s_seq, p[0], p[1], p[2] - 2); break;
        case PL_SEQ_SCALE: acid_seq_set_scale(s_seq, p[0], p[1], p[2]); break;
        case PL_SEQ_LEN: acid_seq_set_len(s_seq, p[0], p[1], p[2] ? p[2] : 256); break;
        case PL_SEQ_DIV: acid_seq_set_div(s_seq, p[0], p[1], p[2]); break;
        case PL_SEQ_ROW: acid_seq_set_row(s_seq, p[0], p[1], p + 2, p[2 + ACID_SEQ_CELLS]); break;
        case PL_SEQ_CTRL:
            if (p[0] < ACID_SEQ_SYNTHS && (p[1] == PL_SEQ_KEEP || p[2] != s_seq->t[p[0]].edit))
                acid_seq_set_edit(s_seq, p[0], p[2]);
            if (p[0] < ACID_SEQ_SYNTHS && p[1] != PL_SEQ_KEEP && (p[1] ? 1 : 0) != s_seq->t[p[0]].run) {
                acid_synth_seq_run(&s_synth, p[0], p[1]); // без секвенсера в синте (демо, дрон) - ничего
            }
            panel_uart_seq_pos_due(); // ▶ в демо синт не взял: панель должна увидеть настоящий run
            break;
        case PL_SEQ_BPM: if (s_proj_loading || !s_seq_clk.ext_left) acid_seq_set_bpm(s_seq, p[0]); break;
        case PL_SEQ_COPY: acid_seq_copy_steps(s_seq, p[0], p[1], p[2] * 16, p[3] * 16, 16); break;
        case PL_SEQ_DUP: acid_seq_dup_pat(s_seq, p[0], p[1]); break;
        case PL_SEQ_LOCK: acid_seq_set_lock(s_seq, p[0], p[1], p[2], p[3], p[4]); break;
        case PL_SEQ_HOLD: acid_link_seq_hold(&s_link, p[0], p[1], p[2]); continue;
        case PL_POLY_SIZE:
            acid_link_poly_size(&s_synth, p[0], p[1]);
            s_link.snapshot_due = 1;
            continue;
        case PL_VOICE_ROUTE:
            if (p[0] < ACID_VOICES && p[1] < ACID_ROUTES && p[2] < ACID_VOICES) {
                acid_synth_set_route(&s_synth, p[0], p[1], p[2]);
                s_link.snapshot_due = 1;
            }
            continue;
        default: break;
        }
        s_seq_save = 1;
    }
    pl_seq_chunk_t sc;
    while (panel_uart_receive_seq_chunk(&sc)) {
        if (sc.synth < ACID_SEQ_SYNTHS && sc.pat < ACID_SEQ_PATS &&
            sc.offset + PL_SEQ_CHUNK_STEPS <= ACID_SEQ_STEPS) {
            for (int i = 0; i < PL_SEQ_CHUNK_STEPS; i++) {
                acid_seq_set_step(s_seq, sc.synth, sc.pat, sc.offset + i, sc.steps[i]);
            }
            s_seq_save = 1;
        }
    }
}

// Свои рисунки Grids с панели: в фазе событий, барабанщик читает их на тике клока в этой же задаче.
static void grids_frames(void)
{
    uint8_t type, p[PANEL_GRIDS_MAX];
    while (panel_uart_receive_grids(&type, p)) {
        if (type == PL_GRIDS_CELL) {
            s_gpat_save |= pl_grids_user_cell(s_gpat, p[0], p[1], p[2], p[3]);
        } else {
            pl_grids_pat_frame_t fr;
            memcpy(&fr, p, sizeof fr);
            s_gpat_save |= pl_grids_user_set(s_gpat, fr.slot, &fr.pat);
        }
    }
}

// Свои формы модуляторов и 2D-вейвтейбл DRAW с панели: в фазе событий, до шага модуляторов и рендера.
static void draw_frames(void)
{
    pl_wave_frame_t f;
    while (panel_uart_receive_wave(&f)) {
        if (f.slot < ACID_DRAW_SLOTS && f.used <= 1) {
            s_draw_save |= acid_draw_set(&s_draw, f.slot, f.pt, f.used);
        }
    }
    pl_wt_frame_t wf;
    uint16_t wt_mask = 0;
    while (panel_uart_receive_wt(&wf)) {
        if (wf.cell < ACID_WT_CELLS) {
            s_wt_save |= acid_wt_set(&s_wt, wf.cell, wf.pt);
            wt_mask |= (uint16_t)(1u << wf.cell);
        }
    }
    if (wt_mask) {
        wt_apply_mask(wt_mask);
    }
}

// Секвенсер ударки с панели: в фазе событий, как ручки и обычный секвенсер.
static void dseq_frames(void)
{
    uint8_t type, p[PANEL_DSEQ_MAX];
    while (panel_uart_receive_dseq(&type, p)) {
        switch (type) {
        case PL_DSEQ_STEP:
            acid_dseq_set_step(&s_dseq, p[0], p[1], p[2], p[3]);
            break;
        case PL_DSEQ_CTRL: {
            int run = p[0];
            if (p[3] > 0) {
                acid_dseq_set_cfg(&s_dseq, p[2], p[3], p[4] & 0x0F, (p[4] >> 4) & 0x03);
            }
            if ((run == PL_SEQ_KEEP && !p[3]) || p[1] != s_dseq.edit)
                acid_dseq_set_edit(&s_dseq, p[1]);
            if (run != PL_SEQ_KEEP && (run ? 1 : 0) != s_dseq.run) {
                acid_synth_dseq_run(&s_synth, run ? 1 : 0); // без секвенсера в синте (демо, дрон) - ничего
            }
            panel_uart_dseq_pos_due(); // ▶ в демо синт не взял: панель должна увидеть настоящий run
            break;
        }
        case PL_DSEQ_ROW:
            acid_dseq_set_row(&s_dseq, p[0], p + 1, p[1 + ACID_DSEQ_CELLS]);
            break;
        default:
            continue;
        }
        s_dseq_save = 1;
    }
    pl_dseq_pat_drum_t pd;
    while (panel_uart_receive_dseq_pat(&pd)) {
        acid_dseq_set_pat_drum(&s_dseq, pd.pat, pd.drum, pd.steps);
        s_dseq_save = 1;
    }
}

// Все изменения крышки применяются на ядре синта между кусками рендера.
static void lid_events(void)
{
    static pl_lid_sync_t rx;
    static uint32_t last;
    static pl_lid_part_t part;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    acid_lid_t *l = &s_lid;
    if (panel_uart_lid_part(&part)) acid_lid_part(l, &rx, &part, now);
    l->ext = s_seq_clk.ext_left > 0;
    pl_lid_cmd_t cmd;
    while (panel_uart_lid_cmd(&cmd)) {
        if (!s_proj_loading || cmd.op == LC_CONTEXT || cmd.op == LC_CAPTURE) acid_lid_cmd(l, &cmd, now);
    }
    acid_lid_tick(l, now);
    lid_ev_t ev;
    for (int n = 0; n < 4 && lid_uart_receive(&ev); n++) {
        int before = l->temporary;
        if (ev.type == LID_EV_STATE) acid_lid_sync(l, ev.keys, ev.id);
        else if (!s_proj_loading) acid_lid_input(l, ev.type, ev.id, ev.val, now);
        if (l->temporary != before) break; // разнести сложные макросы по кускам рендера
    }
    if (l->seq_save) {
        s_seq_save = 1;
        l->seq_save = 0;
        panel_uart_seq_pos_due();
    }
    if (l->dseq_save) {
        s_dseq_save = 1;
        l->dseq_save = 0;
        panel_uart_dseq_pos_due();
    }
    uint8_t overrides = 0;
    for (int i = 0; i < 5; i++) {
        const acid_seq_track_t *t = i < 4 ? &s_seq->t[i] : NULL;
        int next = t ? t->queue.next : s_dseq.queue.next;
        if (t ? t->live_pat : s_dseq.live_pat) overrides |= 1u << i;
        if (l->state.queued[i] != next) l->dirty = 1;
        l->state.queued[i] = next;
    }
    if (overrides != l->state.overrides || l->ext != l->state.ext) l->dirty = 1;
    l->state.ext = l->ext;
    l->state.overrides = overrides;
    if (l->dirty || now-last >= 250) {
        l->state.online = lid_uart_online();
        l->state.bpm = s_seq->bpm;
        for (int i=0; i<4; i++) l->state.pat[i] = s_seq->t[i].edit;
        l->state.pat[4] = s_dseq.edit;
        panel_uart_lid_status(&l->state);
        last = now;
        l->dirty = 0;
    }
}

static void render_block(float *l, float *r)
{
    static acid_midi_event_t demo_ev[DEMO_EVENTS];
    static int s_pending_proj_end;
    for (int off = 0; off < BLOCK; off += CHUNK) {
        uint32_t t_evc = spl_mark();
        ACID_PROF_T(t_ev);
        acid_midi_event_t ev;
        acid_link_ev_t lev;
        while (midi_in_receive(&ev)) {
            if (!s_demo_on) {
                if (ev.type == ACID_MIDI_CLOCK) {
                    acid_lid_before_clock(&s_lid);
                    acid_seq_clk_ext(&s_seq_clk, SR); // клок BSP жив: внутренний молчит
                }
                to_panel(acid_link_midi(&s_link, &s_synth, &ev, ACID_SRC_BSP, &lev), &lev);
            }
        }
        if (s_demo_on) {
            int n = acid_demo_events(&s_demo, demo_ev, DEMO_EVENTS);
            for (int i = 0; i < n; i++) {
                to_panel(acid_link_midi(&s_link, &s_synth, &demo_ev[i], ACID_SRC_DEMO, &lev), &lev);
            }
        } else if (s_drone && !s_live && ++s_drone_clk >= ACID_DEMO_TICK) {
            s_drone_clk = 0;
            acid_midi_event_t clk = {.type = ACID_MIDI_CLOCK};
            acid_synth_midi(&s_synth, &clk);
        } else {
            // Свой клок: в режиме СЕКВ или ДРОН с BSP всегда, в LIVE - пока молчит клок BSP.
            // Считает каждый кусок: молчание BSP отсчитывается и при стоящем секвенсере.
            int bpm = s_drone ? 125 : s_seq->bpm;
            int n = acid_seq_clk_run(&s_seq_clk, bpm, CHUNK, SR);
            if (s_seq_mode || (s_live && (s_drone || seq_run_mask(s_seq) || s_dseq.run))) {
                for (; n > 0; n--) {
                    acid_lid_before_clock(&s_lid);
                    acid_midi_event_t clk = {.type = ACID_MIDI_CLOCK};
                    acid_synth_midi(&s_synth, &clk);
                }
            }
        }
        uint32_t t_panel = spl_mark();
        s_spl_cyc[SPL_INPUT] = t_panel - t_evc;
        uint8_t proj_op;
        while (panel_uart_receive_proj_ctl(&proj_op)) {
            if (proj_op == PL_PROJ_INIT) {
                reset_project_state();
                s_pending_proj_end = 0;
                s_proj_loading = 0;
                s_proj_finalize = 1;
            } else if (proj_op == PL_PROJ_BEGIN) {
                reset_project_state();
                s_pending_proj_end = 0;
                s_proj_loading = 1;
            } else if (proj_op == PL_PROJ_END) {
                s_pending_proj_end = 1;
            }
        }
        pl_set_t set;
        while (panel_uart_receive(&set)) {
            to_panel(acid_link_panel_set(&s_link, &s_synth, set.page, set.enc, set.value, &lev), &lev);
        }
        int page;
        while (panel_uart_receive_page(&page)) {
            // В демо страницы листает само демо: экран их не трогает, иначе ручки демо ушли бы не туда.
            if (!s_demo_on) {
                to_panel(acid_link_panel_page(&s_link, &s_synth, page, &lev), &lev);
            }
        }
        custom_and_scenes();
        seq_frames();
        grids_frames();
        dseq_frames();
        draw_frames();
        lid_events();
        acid_petri_frame_t pf;
        if (panel_uart_receive_petri(&pf)) {
            acid_synth_petri(&s_synth, &pf); // оба ядра свободны: ящики голосов чашки
        }
        uint32_t t_mod = spl_mark();
        s_spl_cyc[SPL_PANEL] = t_mod - t_panel;
        to_panel(acid_link_step(&s_link, &s_synth, &lev), &lev); // макро и модуляторы: не больше 2 ручек за кусок
        if (!s_demo_on || MOD_BENCH) {
            acid_mod_chunk(&s_mod, &s_synth, off == 0, ACID_LINK_PER_CHUNK - s_link.step_n); // цели раз в блок
        }
        if (s_link.snapshot_due) {
            s_link.snapshot_due = 0; // сменился тип синта: у типа своя память, страница новая целиком
            panel_uart_snapshot_due();
        }
        if (s_pending_proj_end && s_link.dq_n == 0) {
            s_pending_proj_end = 0;
            s_proj_loading = 0;
            s_proj_finalize = 1;
        }
        uint32_t t_switch = spl_mark();
        s_spl_cyc[SPL_MOD] = t_switch - t_mod;
        acid_synth_flush_switches(&s_synth); // смены типа и Auto-Eco: ядро 0 спит, до будильника
        ACID_PROF_ADD(ACID_PROF_EVENTS, t_ev);
        uint32_t t_end = spl_mark();
        s_spl_cyc[SPL_SWITCH] = t_end - t_switch;
        s_spl_cyc[SPL_EV] = t_end - t_evc;
        for (int k = 0; k < ACID_VOICES; k++) {
            if (s_synth.auto_half[k]) s_eco_mask |= 1u << k;
        }
        split_plan(); // раскладка следующего куска по ценам прошлого; ядро 0 прочтет после notify
        int cur = s_pp_cur;
        int nxt = cur ^ 1;
        xTaskNotifyGive(s_c0_task);
        // Ядро 1: реверб текущего куска из посыла прошлого, микс текущего из готовых буферов,
        // затем свои голоса и ударка следующего куска. Всё это параллельно работе ядра 0.
        uint32_t tk = spl_mark();
        ACID_PROF_T(t_rev);
        acid_synth_render_reverb(&s_synth, s_rv_send[cur ^ 1], s_rv_wet_l[cur], s_rv_wet_r[cur], CHUNK);
        ACID_PROF_ADD(ACID_PROF_REVERB, t_rev);
        spl_note(SPL_REV, tk);
        tk = spl_mark();
        const float *vb[ACID_VOICES];
        for (int k = 0; k < ACID_VOICES; k++) {
            vb[k] = s_vbuf[k][cur];
        }
        acid_synth_render_mix_voices_lr(&s_synth, l + off, r + off, CHUNK, vb, &s_dsrc[cur], &s_side_buf[cur],
                                        s_rv_send[cur], s_rv_wet_l[cur], s_rv_wet_r[cur]);
        spl_note(SPL_FX, tk);
        if (s_plan.drums_core == 1) {
            tk = spl_mark();
            acid_synth_render_drums(&s_synth, &s_dsrc[nxt], CHUNK);
            spl_note(SPL_DRM, tk);
        }
        for (int k = 0; k < ACID_VOICES; k++) {
            if (s_plan.voice_core[k] != 1) {
                continue;
            }
            tk = spl_mark();
            acid_synth_render_voice(&s_synth, k, s_vbuf[k][nxt], CHUNK);
            spl_note(SPL_V0 + k, tk);
        }
        ACID_PROF_T(t_w2);
        ulTaskNotifyTake(pdFALSE, portMAX_DELAY); // ядро 0 закончило кусок следующего буфера
        ACID_PROF_ADD(ACID_PROF_WAIT2, t_w2);
        s_pp_cur = nxt;
        sched_publish();
        for (int k = 0; k < SPL_N; k++) {
            s_block_cyc[k] = (off ? s_block_cyc[k] : 0) + s_spl_cyc[k];
        }
    }
}

static float block_peak(const float *l, const float *r)
{
    float p = 0.0f;
    for (int i = 0; i < BLOCK; i++) {
        p = fabsf(l[i]) > p ? fabsf(l[i]) : p;
        p = fabsf(r[i]) > p ? fabsf(r[i]) : p;
    }
    return p;
}

// Громкость блока плавно от g0 к g1.
static void block_fade(float *l, float *r, float g0, float g1)
{
    for (int i = 0; i < BLOCK; i++) {
        float g = g0 + (g1 - g0) * (float)i * (1.0f / BLOCK);
        l[i] *= g;
        r[i] *= g;
    }
}

// Синт с нуля: с BSP или в автономном дроне - сохранённые ручки пользователя, иначе демо с начала.
static void enter_mode(int live, const uint8_t *blob, int blob_ok)
{
    s_live = live;
    s_drone = !live && s_demo_song == NSONGS;
    s_seq_mode = !live && s_demo_song == MODE_SEQ;
    acid_synth_init(&s_synth, (float)SR);
    acid_synth_set_bank(&s_synth, s_bank);
    if (live || s_drone || s_seq_mode) {
        if (blob_ok) {
            acid_synth_import(&s_synth, blob, ACID_SYNTH_BLOB);
        }
        s_demo_on = 0;
    } else {
        acid_demo_init(&s_demo, s_songs[s_demo_song]);
        s_demo_on = 1;
    }
    acid_synth_use_seq(&s_synth, (live && !s_drone) || s_seq_mode ? s_seq : NULL); // позиция с начала песни
    acid_synth_use_dseq(&s_synth, (live && !s_drone) || s_seq_mode ? &s_dseq : NULL);
    acid_synth_use_grids(&s_synth, s_gpat);
    acid_seq_clk_init(&s_seq_clk);
    if (s_seq_mode) {
        acid_midi_event_t st = {.type = ACID_MIDI_START}; // свой клок: общий такт и Grids с начала
        acid_synth_midi(&s_synth, &st);
    }
    acid_link_init(&s_link);
    acid_link_use_custom(&s_link, &s_custom);
    acid_link_use_mod(&s_link, &s_mod);
    acid_mod_use_draw(&s_mod, &s_draw);
    acid_link_use_seq(&s_link, s_seq);
    if (s_drone) {
        acid_synth_set_drone(&s_synth, 1);
        if (!live) {
            acid_midi_event_t st = {.type = ACID_MIDI_START};
            acid_synth_midi(&s_synth, &st);
            s_drone_clk = ACID_DEMO_TICK - 1;
        }
    }
    s_scene.returning = 0;
    if (s_lid.state.snap == 2) s_lid.state.snap = 1;
    s_scene.state = 0; // переход прежнего режима не доигрываем: синт с нуля
    panel_uart_snapshot_due(); // синт с нуля: панели всё заново
}

// Перед сменой режима (синт начнётся с нуля): ручки пользователя - в blob, несохранённые - во flash.
// В демо ручки не наши: blob остаётся прежним.
static void keep_user_knobs(uint8_t *blob, int *blob_ok, int *save_pending)
{
    if (s_demo_on) {
        return;
    }
    acid_synth_export(&s_synth, blob, ACID_SYNTH_BLOB);
    *blob_ok = 1;
    if (*save_pending || acid_synth_take_save(&s_synth)) {
        store_save(STORE_KNOBS, blob, ACID_SYNTH_BLOB); // звук ушёл: можно писать
        *save_pending = 0;
    }
}

#define MAX2(a, b) ((a) > (b) ? (a) : (b))
#define BLOB_TMP_MAX MAX2(MAX2(MAX2(ACID_CUSTOM_BLOB, ACID_SCENE_BLOB), MAX2(ACID_SEQ_BLOB, ACID_MOD_BLOB)), \
                          MAX2(MAX2(ACID_DRAW_BLOB, ACID_WT_BLOB), MAX2(PL_GRIDS_BLOB, ACID_DSEQ_BLOB)))

static uint8_t *s_blob_tmp;

static uint8_t *alloc_psram_blob(size_t sz)
{
    uint8_t *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = heap_caps_malloc(sz, MALLOC_CAP_8BIT);
    }
    return p;
}

#if MOD_BENCH
static void stress_mods(void)
{
    // Шесть дорогих ручек обоих синтов, 16 целей по кругу: постоянная нагрузка на оверлей и пересчёт коэффициентов.
    static const acid_mod_target_t targets[] = {
        {6, 2}, {6, 3}, {6, 13}, {7, 2}, {7, 3}, {7, 13},
    };
    static const uint8_t rates[ACID_MODS] = {28, 52, 76, 100};
    static const uint8_t depths[ACID_MOD_TARGETS] = {96, 32, 112, 16};
    for (int k = 0; k < ACID_MODS; k++) {
        acid_mod_set(&s_mod, k, ACID_MOD_SHAPE, k);
        acid_mod_set(&s_mod, k, ACID_MOD_RATE, rates[k]);
        acid_mod_set(&s_mod, k, ACID_MOD_AMOUNT, 127);
        for (int i = 0; i < ACID_MOD_TARGETS; i++) {
            const acid_mod_target_t *t = &targets[(k * ACID_MOD_TARGETS + i) % 6];
            acid_mod_target(&s_mod, k, i, t->page, t->enc);
            acid_mod_set(&s_mod, k, ACID_MOD_DEPTH1 + i, depths[i]);
        }
    }
    acid_mod_take_save(&s_mod); // конфигурация стенда не пишется во flash
    ESP_LOGW(TAG, "STRESS MODS: 4 modulators, 16 targets on both synths");
}
#endif

// До старта связи с панелью: она шлёт кадры своих страниц из s_custom.
static void load_user_data(void)
{
    acid_custom_init(&s_custom);
    acid_scene_init(&s_scene);
    acid_seq_init(s_seq);
    acid_dseq_init(&s_dseq);
    acid_draw_init(&s_draw);
    acid_wt_init(&s_wt);
    acid_mod_init(&s_mod, (float)CHUNK / (float)SR);
    acid_mod_use_draw(&s_mod, &s_draw);
    pl_grids_user_init(s_gpat);
    s_blob_tmp = alloc_psram_blob(BLOB_TMP_MAX);
    if (s_blob_tmp) {
        if (store_load(STORE_CUSTOM, s_blob_tmp, ACID_CUSTOM_BLOB) == ACID_CUSTOM_BLOB &&
            acid_custom_import(&s_custom, s_blob_tmp, ACID_CUSTOM_BLOB)) {
            ESP_LOGI(TAG, "custom pages restored");
        }
        size_t sn = store_load(STORE_SCENES, s_blob_tmp, ACID_SCENE_BLOB); // старый blob короче: import его переносит
        if (sn > 0 && acid_scene_import(&s_scene, s_blob_tmp, sn)) {
            ESP_LOGI(TAG, "scenes restored (%02x)", s_scene.used);
        }
        size_t qn = store_load(STORE_SEQ, s_blob_tmp, ACID_SEQ_BLOB); // версия 1 короче: длину проверяет import
        if (qn > 0 && acid_seq_import(s_seq, s_blob_tmp, qn)) {
            ESP_LOGI(TAG, "sequencer restored");
        }
        size_t dn = store_load(STORE_DSEQ, s_blob_tmp, ACID_DSEQ_BLOB);
        if (dn > 0 && acid_dseq_import(&s_dseq, s_blob_tmp, dn)) {
            ESP_LOGI(TAG, "drum sequencer restored");
        }
        if (store_load(STORE_DRAW, s_blob_tmp, ACID_DRAW_BLOB) == ACID_DRAW_BLOB &&
            acid_draw_import(&s_draw, s_blob_tmp, ACID_DRAW_BLOB)) {
            ESP_LOGI(TAG, "draw shapes restored");
        }
        if (store_load(STORE_WT, s_blob_tmp, ACID_WT_BLOB) == ACID_WT_BLOB &&
            acid_wt_import(&s_wt, s_blob_tmp, ACID_WT_BLOB)) {
            ESP_LOGI(TAG, "draw wavetable restored");
        }
        if (store_load(STORE_MOD, s_blob_tmp, ACID_MOD_BLOB) == ACID_MOD_BLOB &&
            acid_mod_import(&s_mod, s_blob_tmp, ACID_MOD_BLOB)) {
            ESP_LOGI(TAG, "modulators restored");
        }
        if (pl_grids_user_import(s_gpat, s_blob_tmp, store_load(STORE_GRIDS, s_blob_tmp, PL_GRIDS_BLOB))) {
            ESP_LOGI(TAG, "grids patterns restored");
        }
    }
    wt_apply();
#if MOD_BENCH
    stress_mods();
#endif
}

#ifdef ESPOSC_SEQ_BENCH
#ifndef ESPOSC_SEQ_BENCH_TYPE
#define ESPOSC_SEQ_BENCH_TYPE 21
#endif
static void stress_seq(void)
{
    acid_seq_init(s_seq);
    acid_seq_set_bpm(s_seq, 200);
    s_demo_on = s_drone = s_live = 0;
    s_seq_mode = 1;
    acid_synth_set_drone(&s_synth, 0);
    acid_synth_use_seq(&s_synth, s_seq);
    acid_synth_set_route(&s_synth, 2, ACID_ROUTE_LAYER, 0);
    acid_synth_set_route(&s_synth, 3, ACID_ROUTE_LAYER, 1);
    for (int k = 0; k < 4; k++) {
        int page = k < 2 ? 6 + k : 10 + k - 2;
        acid_synth_set_knob(&s_synth, page, 1, ESPOSC_SEQ_BENCH_TYPE);
        acid_synth_set_knob(&s_synth, page, 5, 120);
        acid_synth_set_knob(&s_synth, page, 13, 110);
        acid_seq_set_len(s_seq, k, 0, 256);
        acid_seq_set_div(s_seq, k, 0, ACID_SEQ_DIV_32);
        for (int st = 0; st < 256; st++) acid_seq_set_step(s_seq, k, 0, st, (st % 7) | ACID_SEQ_ACC);
        for (int st = 0; st < 16; st++) {
            int step = st == 15 ? 255 : st;
            acid_seq_set_lock(s_seq, k, 0, step, 2, 32 + st * 6);
            acid_seq_set_lock(s_seq, k, 0, step, 13, st & 1 ? 127 : 90);
            acid_seq_set_lock(s_seq, k, 0, step, 14, st & 1 ? 90 : 40);
            acid_seq_set_lock(s_seq, k, 0, step, 15, st & 1 ? 110 : 50);
        }
        if (k < 2) acid_synth_seq_run(&s_synth, k, 1);
    }
    // Как в старом проекте: запущены только S1/S2, затем выбираем ALL OWN.
    acid_synth_set_route(&s_synth, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_route(&s_synth, 3, ACID_ROUTE_OWN, 3);
    acid_synth_set_knob(&s_synth, ACID_PAGE_BUS, 7, 100);
    acid_synth_set_knob(&s_synth, ACID_PAGE_BUS, 10, 100);
    acid_synth_set_knob(&s_synth, 8, 15, 80);
    acid_synth_set_knob(&s_synth, ACID_PAGE_GRIDS, DRM_ON, 1);
    acid_synth_set_knob(&s_synth, ACID_PAGE_GRIDS, DRM_KICK, 110);
    acid_synth_set_knob(&s_synth, ACID_PAGE_GRIDS, DRM_SNARE, 110);
    acid_synth_set_knob(&s_synth, ACID_PAGE_GRIDS, DRM_HAT, 110);
    acid_synth_set_knob(&s_synth, ACID_PAGE_GRIDS, DRM_SPEED, 2);
    acid_seq_clk_init(&s_seq_clk);
    acid_midi_event_t start = {.type = ACID_MIDI_START};
    acid_synth_midi(&s_synth, &start);
    acid_midi_event_t clock = {.type = ACID_MIDI_CLOCK};
    acid_synth_midi(&s_synth, &clock);
    ESP_LOGI(TAG, "OWN JOIN %s: run=%d%d%d%d held V3=%d V4=%d",
             seq_run_mask(s_seq) == 15 && s_synth.voice[ACID_SLOTS].nheld &&
                     s_synth.voice[ACID_SLOTS + 1].nheld ? "PASS" : "FAIL",
             s_seq->t[0].run, s_seq->t[1].run, s_seq->t[2].run, s_seq->t[3].run,
             s_synth.voice[ACID_SLOTS].nheld, s_synth.voice[ACID_SLOTS + 1].nheld);
    acid_synth_midi(&s_synth, &start);
    panel_uart_snapshot_due();
    ESP_LOGW(TAG, "SEQ BENCH: 4 voices type %d, 256 steps x2, 200 BPM, 4 locks/step (including 255), 4 MOD, Grids x2; no NVS writes", ESPOSC_SEQ_BENCH_TYPE);
}
#endif

static void set_live_drone(int on)
{
    s_drone = on != 0;
    if (s_drone) {
        acid_synth_use_seq(&s_synth, NULL);
        acid_synth_use_dseq(&s_synth, NULL);
        acid_synth_set_drone(&s_synth, 1);
    } else {
        acid_synth_set_drone(&s_synth, 0);
        acid_synth_use_seq(&s_synth, s_seq);
        acid_synth_use_dseq(&s_synth, &s_dseq);
    }
    panel_uart_snapshot_due();
    ESP_LOGI(TAG, "live drone %d", s_drone);
}

static void synth_task(void *arg)
{
    (void)arg;
    static float out_l[BLOCK], out_r[BLOCK];
    static int16_t pcm[BLOCK * 2];
    uint8_t *blob = alloc_psram_blob(ACID_SYNTH_BLOB);
    uint32_t last_underruns = 0;
    int guard_peak = 0, guard_changes = 0;
    int64_t worst_us = 0, sum_us = 0;
    int64_t lag_us = 0, max_lag_us = 0;
    int blocks = 0;
    int64_t next_stats = esp_timer_get_time() + STATS_PERIOD_US;
    int64_t next_load = esp_timer_get_time() + PL_LOAD_MS * 1000;
    uint32_t load_underruns = 0, over_budget = 0;
    int live = 0;
    int fade = 0; // блоков ухода громкости до смены режима
    int next_song = 0; // уход громкости - ради следующей песни демо, режим тот же
    int next_mode = 0; // какой режим без BSP включить после ухода (next_song)
    int save_pending = 0;
    int draw_pending = 0;
    int wt_pending = 0;
    int quiet = 0;

    acid_lid_init(&s_lid, &s_synth, &s_link, s_seq, &s_dseq, &s_scene);
    s_lid.report = panel_uart_send_knob;
    acid_console_init(&s_console,heap_caps_calloc(1,sizeof *s_console.mem,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!s_console.mem) ESP_LOGW(TAG,"console: effects only, dry");
    s_bank = samples_part_open();
    // blob - ручки пользователя: из flash и после каждого сохранения. Демо их не трогает.
    acid_synth_init(&s_synth, (float)SR);
    size_t bn = blob ? store_load(STORE_KNOBS, blob, ACID_SYNTH_BLOB) : 0; // прежняя версия короче: import её переносит
    int blob_ok = bn > 0 && acid_synth_import(&s_synth, blob, bn);
    if (blob_ok) {
        acid_synth_export(&s_synth, blob, ACID_SYNTH_BLOB); // дальше blob - в нынешнем формате (enter_mode)
        ESP_LOGI(TAG, "knobs restored");
    }
    int custom_pending = 0, scene_pending = 0, mod_pending = 0;
    int gpat_pending = 0;
    int seq_pending = 0, last_seq_run = seq_run_mask(s_seq);
    int dseq_pending = 0, last_dseq_run = s_dseq.run;
    uint8_t mode;
    if (!BENCH && store_load(STORE_MODE, &mode, 1) == 1 && mode <= MODE_SEQ) {
        s_demo_song = mode; // режим без BSP, выбранный тапом по статусу
    } else if (!BENCH) {
        s_demo_song = PL_DEMO_ACID; // без выбора - акид: в метале перегруз, артефакты на слух не отличить
    }
    ESP_LOGI(TAG, "mode %d (0 metal, 1 acid, 2 drone, 3 seq)", s_demo_song);
    enter_mode(0, blob, blob_ok);
#ifdef ESPOSC_SEQ_BENCH
    stress_seq();
#endif
    if (BENCH) {
        ESP_LOGW(TAG, "STRESS BENCH build: stress song, BSP ignored, overload guard %s", GUARD ? "on" : "off");
    }
    ESP_LOGI(TAG, "free: internal %u, psram %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    xTaskCreatePinnedToCore(core0_task, "slot1", 4096, NULL, 6, &s_c0_task, 0);
    for (;;) {
        if (!audio_out_connected()) {
            // Ждём свисток молча, без перебора в цикле.
            audio_out_wait_connected(portMAX_DELAY);
            ESP_LOGI(TAG, "speaker ready");
            acid_midi_event_t stale;
            while (midi_in_receive(&stale)) {
                // Пока свистка не было, накопились старые события: выбрасываем.
            }
            if (live && !s_drone) {
                acid_synth_notes_off(&s_synth); // вместе с событиями ушли и note off: чистим стек нот
            }
        }
        if (!BENCH && midi_in_connected() != live && fade == 0) {
            fade = FADE_BLOCKS; // уходим без щелчка, потом меняем режим
            next_song = 0;
        }
        if (!BENCH && panel_uart_take_demo() && fade == 0) {
            if (live) {
                set_live_drone(!s_drone);
            } else {
                fade = FADE_BLOCKS; // тап по статусу панели: следующая песня или дрон, синт с нуля
                next_song = 1;
                next_mode = (s_demo_song + 1) % (MODE_SEQ + 1);
            }
        }
        int want = BENCH || fade ? -1 : panel_uart_take_mode(); // режим из списка; пока идёт уход - ждёт
        if (want >= 0 && fade == 0 && pl_mode_ok(live, want)) {
            if (live) {
                if ((want == PL_DEMO_DRONE) != s_drone) {
                    set_live_drone(!s_drone);
                }
            } else if (want != s_demo_song) {
                fade = FADE_BLOCKS;
                next_song = 1;
                next_mode = want;
            }
        }
        int64_t t0 = esp_timer_get_time();
        render_block(out_l, out_r);
        if (s_lid.state.game.active || s_console.mix>0)
            acid_console_mix(&s_console,&s_lid.state.game,&s_lid.sound,out_l,out_r,BLOCK);
        if (fade > 0) {
            block_fade(out_l, out_r, (float)fade / FADE_BLOCKS, (float)(fade - 1) / FADE_BLOCKS);
            if (fade == 1) acid_lid_release(&s_lid);
            if (fade == 1 && blob) {
                keep_user_knobs(blob, &blob_ok, &save_pending); // звук ушёл: синт сейчас начнётся с нуля
            }
            if (--fade == 0 && next_song) {
                s_demo_song = next_mode;
                uint8_t mode = (uint8_t)s_demo_song;
                store_save(STORE_MODE, &mode, 1); // звук ушёл: можно писать
                enter_mode(0, blob, blob_ok);
#ifdef ESPOSC_SEQ_BENCH
    stress_seq();
#endif
                ESP_LOGI(TAG, "demo mode %d", s_demo_song);
            } else if (fade == 0) {
                live = !live;
                enter_mode(live, blob, blob_ok);
                ESP_LOGI(TAG, "%s", live ? "midi controller: live mode" : "no midi controller: playing demo");
            }
        }
        ACID_PROF_T(t_pcm);
        acid_pcm_lr_to_s16(out_l, out_r, pcm, BLOCK);
        ACID_PROF_ADD(ACID_PROF_PCM, t_pcm);
        int64_t dt = esp_timer_get_time() - t0;
        if (dt > worst_us) {
            worst_us = dt;
            memcpy(s_peak_cyc, s_block_cyc, sizeof s_peak_cyc);
        }
        over_budget += dt > BLOCK_US;
        // Отставание только рендера. Короткие блоки гасят долг предыдущих, в том числе
        // через границу отчёта. Это оценка, фактические underrun считает драйвер.
        lag_us += dt - BLOCK_US;
        if (lag_us < 0) lag_us = 0;
        if (lag_us > max_lag_us) max_lag_us = lag_us;
        sum_us += dt;
        blocks++;
        s_ota_blocks++;
        s_load.c1_sum_us += (uint32_t)dt;
        s_load.c1_worst_us = (uint32_t)dt > s_load.c1_worst_us ? (uint32_t)dt : s_load.c1_worst_us;
        s_load.blocks++;
        // Защита от лавины: тяжёлый блок - перкуссия и тарелки на одном голосе, пока не отпустит.
        int was_tight = s_synth.tight;
        acid_synth_set_load(&s_synth, GUARD ? (float)dt / (float)BLOCK_US : 0.0f);
        if (s_synth.tight != was_tight) {
            guard_changes++;
            if (s_synth.tight > guard_peak) guard_peak = s_synth.tight;
        }

        // Поменяли ручку или тип: память ручек пишем, когда выход помолчит (flash стопорит кэш) или при смене режима.
        // Ручки демо не сохраняем.
        save_pending |= acid_synth_take_save(&s_synth) && !s_demo_on;
        // Свои страницы, модуляторы и сцены - действия пользователя, пишутся и в демо.
        custom_pending |= s_custom.save;
        mod_pending |= acid_mod_take_save(&s_mod);
        draw_pending |= acid_draw_take_save(&s_draw) | s_draw_save;
        s_draw_save = 0;
        wt_pending |= acid_wt_take_save(&s_wt) | s_wt_save;
        s_wt_save = 0;
        // Секвенсер: правки с панели, локи с BSP и смена ▶ (Stop BSP тоже) - во flash, run переживает выключение.
        int seq_run = seq_run_mask(s_seq);
        seq_pending |= s_seq_save || acid_link_take_seq_save(&s_link) || seq_run != last_seq_run;
        s_seq_save = 0;
        gpat_pending |= s_gpat_save;
        s_gpat_save = 0;
        last_seq_run = seq_run;
        int dseq_run = s_dseq.run;
        dseq_pending |= s_dseq_save || dseq_run != last_dseq_run;
        s_dseq_save = 0;
        last_dseq_run = dseq_run;
        scene_pending |= s_scene.save;
        s_custom.save = s_scene.save = 0;
        if (s_proj_finalize) {
            s_proj_finalize = 0;
            if (blob) {
                acid_synth_export(&s_synth, blob, ACID_SYNTH_BLOB);
                blob_ok = 1;
            }
            save_pending = custom_pending = mod_pending = seq_pending = gpat_pending = scene_pending = 1;
            dseq_pending = 1;
            draw_pending = 1;
            wt_pending = 1;
            panel_uart_snapshot_due();
        }
        quiet = block_peak(out_l, out_r) < QUIET_PEAK ? quiet + 1 : 0;
        // Подтверждаем новую прошивку только на стабильном звуке: тишина 1 с или 15 с работы.
        // В рендере только атомарные флаги, без локов, аллокаций и записи во flash.
        while (__atomic_load_n(&s_ota_pending, __ATOMIC_RELAXED) && s_ota_blocks >= 500 &&
               (quiet >= QUIET_BLOCKS || s_ota_blocks >= 7500)) {
            __atomic_store_n(&s_ota_confirm_due, 1, __ATOMIC_RELAXED);
            __atomic_store_n(&s_ota_pending, 0, __ATOMIC_RELAXED);
        }
        if (!BENCH && !s_proj_loading && !s_lid.temporary && quiet >= QUIET_BLOCKS) {
            if (save_pending && blob) {
                store_save(STORE_KNOBS, blob, acid_synth_export(&s_synth, blob, ACID_SYNTH_BLOB));
                blob_ok = 1;
                save_pending = 0;
            }
            if (s_blob_tmp) {
                if (custom_pending) {
                    store_save(STORE_CUSTOM, s_blob_tmp, acid_custom_export(&s_custom, s_blob_tmp, ACID_CUSTOM_BLOB));
                    custom_pending = 0;
                }
                if (mod_pending) {
                    acid_mod_export(&s_mod, s_blob_tmp);
                    store_save(STORE_MOD, s_blob_tmp, ACID_MOD_BLOB);
                    mod_pending = 0;
                }
                if (draw_pending) {
                    store_save(STORE_DRAW, s_blob_tmp, acid_draw_export(&s_draw, s_blob_tmp, ACID_DRAW_BLOB));
                    draw_pending = 0;
                }
                if (wt_pending) {
                    store_save(STORE_WT, s_blob_tmp, acid_wt_export(&s_wt, s_blob_tmp, ACID_WT_BLOB));
                    wt_pending = 0;
                }
                if (seq_pending) {
                    store_save(STORE_SEQ, s_blob_tmp, acid_seq_export(s_seq, s_blob_tmp, ACID_SEQ_BLOB));
                    seq_pending = 0;
                }
                if (dseq_pending) {
                    store_save(STORE_DSEQ, s_blob_tmp, acid_dseq_export(&s_dseq, s_blob_tmp, ACID_DSEQ_BLOB));
                    dseq_pending = 0;
                }
                if (gpat_pending) {
                    store_save(STORE_GRIDS, s_blob_tmp, pl_grids_user_export(s_gpat, s_blob_tmp, PL_GRIDS_BLOB));
                    gpat_pending = 0;
                }
                if (scene_pending) {
                    store_save(STORE_SCENES, s_blob_tmp, acid_scene_export(&s_scene, s_blob_tmp, ACID_SCENE_BLOB));
                    scene_pending = 0;
                }
            }
        }

        usb_rec_feed(pcm, BLOCK);
        if (audio_out_write(pcm, BLOCK, 50) == 0) {
            // Запись не прошла (устройство пропало или в ошибке): не крутиться вхолостую.
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        if (t0 >= next_load) {
            // Панели - загрузка за полсекунды. Счётчики ядра 0 сбрасываются между его кусками: ядро 0 сейчас ждёт.
            uint32_t u = audio_out_underruns();
            s_load.underruns = u - load_underruns;
            load_underruns = u;
            pl_load_t l;
            pl_load_pack(&l, &s_load, s_synth.tight);
            panel_uart_send_load(&l);
            float spb = acid_clock_spb(&s_synth.clock);
            panel_uart_set_bsp_bpm(s_seq_clk.ext_left > 0 && spb > 0.0f ? (int)(SR * 60.0f / spb + 0.5f) : 0);
            memset(&s_load, 0, sizeof s_load);
            next_load = t0 + PL_LOAD_MS * 1000;
        }
        if (t0 >= next_stats) {
            uint32_t u = audio_out_underruns();
            int64_t mean_us = blocks ? sum_us / blocks : 0;
            int64_t slot1_mean_us = blocks ? s_slot1_sum_us / (blocks * (BLOCK / CHUNK)) : 0;
            stats_msg_t m = {
                .guard = s_synth.tight, .guard_peak = guard_peak, .guard_changes = guard_changes,
                .underruns = u,
                .new_underruns = u - last_underruns,
                .blocks = blocks, .over_budget = over_budget,
                .max_lag_us = max_lag_us, .eco_mask = s_eco_mask,
                .drone = s_drone,
                .run_mask = (s_synth.seq ? seq_run_mask(s_seq) : 0) | (s_synth.dseq && s_dseq.run ? 16 : 0),
                .xfer_errors = audio_out_transfer_errors(),
                .petri = panel_uart_petri_count(),
                .worst_us = worst_us,
                .mean_us = mean_us,
                .slot1_worst_us = s_slot1_worst_us,
                .slot1_mean_us = slot1_mean_us,
            };
            for (int k = 0; k < ACID_VOICES; k++) m.types[k] = s_synth.voice[k].sel_type;
            memcpy(m.peak_cyc, s_peak_cyc, sizeof s_peak_cyc);
            over_budget = 0;
            max_lag_us = 0;
            s_eco_mask = 0;
#ifdef ACID_PROFILE
            uint32_t div = blocks ? (uint32_t)blocks * 240 : 1; // такты -> мкс на блок
            for (int k = 0; k < ACID_PROF_N; k++) {
                m.prof_us[k] = blocks ? acid_prof[k] / div : 0;
                acid_prof[k] = 0;
            }
#endif
            xQueueOverwrite(s_stats_q, &m);
            guard_peak = s_synth.tight; guard_changes = 0;
            last_underruns = u;
            worst_us = sum_us = 0;
            blocks = 0;
            s_slot1_worst_us = s_slot1_sum_us = 0;
            next_stats = t0 + STATS_PERIOD_US;
        }
    }
}

// Что пришло по USB-MIDI за 10 с: каналы 1..16 с нотами или CC, клок, Start/Stop, потери очереди.
static void log_midi_in(void)
{
    static acid_midi_stats_t last;
    static uint32_t last_packets, last_dropped;
    acid_midi_stats_t st;
    uint32_t packets, dropped;
    midi_in_stats(&st, &packets, &dropped);
    char buf[200];
    int len = 0;
    for (int ch = 0; ch < 16 && len < (int)sizeof buf - 32; ch++) {
        uint32_t nt = st.notes[ch] - last.notes[ch], cc = st.cc[ch] - last.cc[ch];
        if (nt || cc) {
            len += snprintf(buf + len, sizeof buf - len, " ch%d n%lu c%lu", ch + 1, (unsigned long)nt,
                            (unsigned long)cc);
        }
    }
    ESP_LOGI(TAG, "midi in: packets %lu, dropped %lu, clock %lu, start %lu, stop %lu,%s",
             (unsigned long)(packets - last_packets), (unsigned long)(dropped - last_dropped),
             (unsigned long)(st.clock - last.clock), (unsigned long)(st.start - last.start),
             (unsigned long)(st.stop - last.stop), len ? buf : " no notes/cc");
    last = st;
    last_packets = packets;
    last_dropped = dropped;
}

static void log_stats(const stats_msg_t *m)
{
    if (m->new_underruns || m->worst_us > BLOCK_US * 7 / 10) {
        ESP_LOGW(TAG, "underruns %lu (+%lu), xfer errors %lu, render worst %lld mean %lld us of %d, "
                 "core 0 worst %lld mean %lld us of %d, petri %lu",
                 (unsigned long)m->underruns, (unsigned long)m->new_underruns, (unsigned long)m->xfer_errors,
                 m->worst_us, m->mean_us, BLOCK_US, m->slot1_worst_us, m->slot1_mean_us, CHUNK * 1000000 / SR,
                 (unsigned long)m->petri);
    } else {
        ESP_LOGI(TAG, "ok, render worst %lld mean %lld us of %d, core 0 worst %lld mean %lld us of %d, petri %lu",
                 m->worst_us, m->mean_us, BLOCK_US, m->slot1_worst_us, m->slot1_mean_us, CHUNK * 1000000 / SR,
                 (unsigned long)m->petri);
    }
    ESP_LOGI(TAG, "guard %d, peak %d, transitions %d", m->guard, m->guard_peak, m->guard_changes);
    ESP_LOGI(TAG, "drone %u run 0x%02x types %u/%u/%u/%u over 2ms %lu/%lu drops %lu (+%lu)",
             m->drone, m->run_mask, m->types[0], m->types[1], m->types[2], m->types[3],
             (unsigned long)m->over_budget, (unsigned long)m->blocks,
             (unsigned long)m->underruns, (unsigned long)m->new_underruns);
    unsigned peak[SPL_N];
    for (int k = 0; k < SPL_N; k++) peak[k] = m->peak_cyc[k] / SPL_CPU_MHZ;
    ESP_LOGI(TAG, "peak block us: v %u/%u/%u/%u drums %u side %u events %u fx %u rev %u",
             peak[SPL_V0], peak[SPL_V1], peak[SPL_V2], peak[SPL_V3], peak[SPL_DRM],
             peak[SPL_SIDE], peak[SPL_EV], peak[SPL_FX], peak[SPL_REV]);
    ESP_LOGI(TAG, "peak events us: midi/clock %u panel/lid %u mod %u switch %u; max render lag %lld us, auto-eco mask 0x%02x",
             peak[SPL_INPUT], peak[SPL_PANEL], peak[SPL_MOD], peak[SPL_SWITCH], m->max_lag_us, m->eco_mask);
#ifdef ACID_PROFILE
    ESP_LOGI(TAG, "c0 us/block: cym %lu perc %lu rev %lu v2 %lu lyr %lu",
             (unsigned long)m->prof_us[ACID_PROF_CYM],
             (unsigned long)m->prof_us[ACID_PROF_PERC],
             (unsigned long)m->prof_us[ACID_PROF_REVERB],
             (unsigned long)m->prof_us[ACID_PROF_SLOT1],
             (unsigned long)m->prof_us[ACID_PROF_LAYERS]);
    ESP_LOGI(TAG, "c1 us/block: ev %lu v1 %lu drm %lu fx %lu pcm %lu w1 %lu w2 %lu",
             (unsigned long)m->prof_us[ACID_PROF_EVENTS],
             (unsigned long)m->prof_us[ACID_PROF_SYNTH1],
             (unsigned long)m->prof_us[ACID_PROF_DRUMS],
             (unsigned long)m->prof_us[ACID_PROF_FX],
             (unsigned long)m->prof_us[ACID_PROF_PCM],
             (unsigned long)m->prof_us[ACID_PROF_WAIT1],
             (unsigned long)m->prof_us[ACID_PROF_WAIT2]);
    ESP_LOGI(TAG, "fx parts: mix %lu delay %lu rv %lu other %lu sat %lu",
             (unsigned long)m->prof_us[ACID_PROF_FXMIX], (unsigned long)m->prof_us[ACID_PROF_FXDELAY],
             (unsigned long)m->prof_us[ACID_PROF_FXRV], (unsigned long)m->prof_us[ACID_PROF_FXOTHER],
             (unsigned long)m->prof_us[ACID_PROF_FXSAT]);
#endif
    ESP_LOGI(TAG, "%s (1 poweron or en, 3 sw, 4 panic, 5-7 wdt, 9 brownout, 14 glitch)", s_boot_str);
    log_midi_in();
}

static void stats_task(void *arg)
{
    (void)arg;
    stats_msg_t m;
    int ota_confirm_pending = (int)__atomic_load_n(&s_ota_pending, __ATOMIC_RELAXED);
    // Новая прошивка: не подтверждаем по одному таймауту, ждём флаг synth_task о стабильном звуке.
    while (ota_confirm_pending) {
        if (xQueueReceive(s_stats_q, &m, pdMS_TO_TICKS(200)) == pdTRUE) {
            log_stats(&m);
        } else if (__atomic_load_n(&s_ota_confirm_due, __ATOMIC_RELAXED)) {
            if (synth_ota_mark_valid()) {
                panel_uart_sys_info_due();
            }
            ota_confirm_pending = 0;
        }
    }
    for (;;) {
        xQueueReceive(s_stats_q, &m, portMAX_DELAY);
        log_stats(&m);
    }
}

#ifdef ESPOSC_MODEL_BENCH
void model_bench_start(void);
#endif

void app_main(void)
{
    if (synth_ota_check_and_run()) {
        return;
    }
    panel_log_start();
    s_ota_pending = (uint8_t)synth_ota_is_pending();
    ESP_ERROR_CHECK(store_start());
    boot_count();
    ESP_LOGI(TAG, "%s", s_boot_str);
#ifdef ESPOSC_MODEL_BENCH
    model_bench_start(); // стенд цены голосов: без звука, MIDI и панели
    return;
#endif
    s_seq = acid_mem_big(sizeof *s_seq, 0);
    ESP_ERROR_CHECK(s_seq ? ESP_OK : ESP_ERR_NO_MEM);
    load_user_data();
    usb_host_start();
    ESP_ERROR_CHECK(midi_in_start());
    ESP_ERROR_CHECK(usb_rec_start());
    ESP_ERROR_CHECK(audio_out_start());
    panel_uart_use_grids(s_gpat);
    panel_uart_use_dseq(&s_dseq);
    panel_uart_use_draw(&s_draw);
    panel_uart_use_wt(&s_wt);
    ESP_ERROR_CHECK(panel_uart_start(&s_synth, &s_link, &s_custom, &s_scene, s_seq, &s_mod, &s_demo_on, &s_live,
                                     &s_demo_song));
    ESP_ERROR_CHECK(lid_uart_start());
    s_stats_q = xQueueCreate(1, sizeof(stats_msg_t));
    xTaskCreatePinnedToCore(stats_task, "stats", 3072, NULL, 1, NULL, 0);
    xTaskCreatePinnedToCore(synth_task, "synth", 4096, NULL, 6, &s_synth_task, 1);
}
