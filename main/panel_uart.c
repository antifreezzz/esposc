#include "panel_uart.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "panel_log.h"
#include "pl_log.h"
#include "synth_ota.h"
#include "usb_rec.h"

#define PORT UART_NUM_1
#define PIN_TX 17
#define PIN_RX 18
#define BAUD 1000000
#define RX_BUF 2048 // таблица чашки - 4 кадра, 532 байта подряд
#define TX_BUF 4096
#define SET_QUEUE 32
#define KNOB_QUEUE 128
#define POLL_TICKS 1 // тик 10 мс: опрос не чаще, иначе задача не спит

static const char *TAG = "panel";

_Static_assert(ACID_PAGE_PETRI == PL_PAGE_PETRI && ACID_BSP_PETRI == 18 && ACID_TYPE_PETRI == PL_TYPE_PETRI &&
                   ACID_TYPE_DRAW == PL_TYPE_DRAW && ACID_TYPE_POLY_VA == PL_TYPE_POLY_VA &&
                   ACID_TYPE_POLY_EP == PL_TYPE_POLY_EP && ACID_TYPE_OFF == PL_TYPE_OFF &&
                   ACID_PETRI_TABLE == PL_PETRI_POINTS,
               "petri numbers shared by synth and panel (pl_proto.h, pl_page_bsp)");
_Static_assert(ACID_PAGES == PL_PAGES && ACID_PAGE_BUS == PL_PAGE_BUS && ACID_PAGE_GRIDS == PL_PAGE_GRIDS &&
                   ACID_USER_FIRST == PL_USER_FIRST && ACID_PAGE_REVERB == PL_PAGE_REVERB &&
                   ACID_REVERB_KNOBS == PL_REVERB_KNOBS && ACID_PAGE_PITCH == PL_PAGE_PITCH &&
                   ACID_PITCH_KNOBS == PL_PITCH_KNOBS && ACID_PAGE_MOD1 == PL_PAGE_MOD1,
               "synth and panel page numbering");
_Static_assert(sizeof(pl_snapshot_t) <= PL_PAYLOAD_MAX && sizeof(pl_snapshot2_t) <= PL_PAYLOAD_MAX &&
                   sizeof(pl_scene_data_t) <= PL_PAYLOAD_MAX,
               "snapshot and scene frames fit UART payload");
_Static_assert(ACID_SEQ_REST == PL_SEQ_REST && ACID_SEQ_DEG == PL_SEQ_DEG && ACID_SEQ_ACC == PL_SEQ_ACC &&
                   ACID_SEQ_SLIDE == PL_SEQ_SLIDE && ACID_SEQ_EMPTY == PL_SEQ_EMPTY && ACID_SEQ_SYNTHS == PL_SEQ_SYNTHS &&
                   ACID_SEQ_PATS == PL_SEQ_PATS && ACID_SEQ_STEPS == PL_SEQ_STEPS && ACID_SEQ_ROWS == PL_SEQ_ROWS &&
                   ACID_SEQ_CELLS == PL_SEQ_CELLS && PANEL_SEQ_MAX == 3 + PL_SEQ_CELLS && ACID_SEQ_UP == PL_SEQ_UP &&
                   ACID_SEQ_SCALES == PL_SEQ_SCALES && ACID_SEQ_RTG == PL_SEQ_RTG && ACID_SEQ_DIVS == PL_SEQ_DIVS,
               "step sequencer byte format shared by synth and panel");
_Static_assert(ACID_PAGE_MOD1 == PL_PAGE_MOD1 && ACID_BSP_MOD_FIRST == PL_BSP_MOD_FIRST &&
                   ACID_MODS == PL_MOD_PAGES && ACID_MOD_TARGETS == PL_MOD_TARGETS && ACID_MOD_NONE == PL_NONE &&
                   ACID_SHAPE_ENV == PL_MOD_SHAPE_ENV && ACID_DRAW_POINTS == PL_WAVE_POINTS &&
                   ACID_DRAW_SLOTS == PL_WAVE_SLOTS,
               "modulator numbers shared by synth and panel");
_Static_assert((int)PL_ROUTES == (int)ACID_ROUTES && (int)PL_ROUTE_OWN == (int)ACID_ROUTE_OWN &&
                   (int)PL_ROUTE_LAYER == (int)ACID_ROUTE_LAYER && (int)PL_ROUTE_DUO == (int)ACID_ROUTE_DUO &&
                   (int)PL_ROUTE_POLY == (int)ACID_ROUTE_POLY && PL_VOICES == ACID_VOICES,
               "routes and voices shared between synth and panel");
_Static_assert(ACID_DSEQ_DRUMS == PL_DSEQ_DRUMS && ACID_DSEQ_PATS == PL_DSEQ_PATS &&
                   ACID_DSEQ_STEPS == PL_DSEQ_STEPS && ACID_DSEQ_ROWS == PL_DSEQ_ROWS &&
                   ACID_DSEQ_CELLS == PL_DSEQ_CELLS && ACID_DSEQ_SWING_MAX == PL_DSEQ_SWING_MAX &&
                   ACID_DSEQ_OFF == PL_DSEQ_OFF && ACID_DSEQ_GHOST == PL_DSEQ_GHOST &&
                   ACID_DSEQ_HIT == PL_DSEQ_HIT && ACID_DSEQ_ACCENT == PL_DSEQ_ACCENT,
               "drum step sequencer constants shared by synth and panel");
_Static_assert(acid_dseq_step_lv(0xE5) == pl_dseq_step_lv(0xE5) &&
                   acid_dseq_step_sub(0xE5) == pl_dseq_step_sub(0xE5) &&
                   acid_dseq_step_roll(0xE5) == pl_dseq_step_roll(0xE5),
               "drum step byte format shared by synth and panel");
_Static_assert(ACID_DSEQ_DIVS == PL_DSEQ_DIVS && ACID_DSEQ_DIV_16 == PL_DSEQ_DIV_16 &&
                   ACID_DSEQ_DIV_8T == PL_DSEQ_DIV_8T,
               "drum sequencer dividers");
_Static_assert(ACID_SEQ_DIV_16 == PL_DSEQ_DIV_16 && ACID_SEQ_DIV_8T == PL_DSEQ_DIV_8T &&
                   ACID_SEQ_DIVS == PL_DSEQ_DIVS,
               "grids stamping dividers shared with acid_seq");


_Static_assert(sizeof(pl_grids_pat_frame_t) == 3 + PL_GRIDS_PARTS * PL_GRIDS_STEPS && ACID_BEAT_STEPS * 2 == PL_GRIDS_STEPS,
               "grids pattern frame is bytes only, two bars of sixteenths");

typedef struct {
    uint8_t type, p[PANEL_SEQ_MAX];
} seq_frame_t;

typedef struct {
    uint8_t type, p[PANEL_GRIDS_MAX];
} grids_frame_t;

typedef struct {
    uint8_t type, p[PANEL_DSEQ_MAX];
} dseq_frame_t;

static QueueHandle_t s_set_q, s_knob_q, s_page_q, s_edit_q, s_mod_edit_q, s_scene_q, s_petri_q, s_seq_q, s_grids_q;
static QueueHandle_t s_dseq_q, s_dseq_pat_q, s_wave_q, s_wt_q;
static const pl_grids_pat_t *s_gpat;
static const acid_draw_t *s_draw;
static const acid_wt_t *s_wt;
static const acid_seq_t *s_seq;
static const acid_dseq_t *s_dseq;
static const acid_mod_t *s_mod;
static volatile int s_bsp_bpm;
static volatile int s_seq_pos_due;
static volatile int s_dseq_pos_due;
static const volatile int *s_live;
static volatile uint32_t s_petri_count;
static const acid_synth_t *s_synth;
static const acid_link_t *s_link;
static const acid_custom_t *s_custom;
static const acid_scene_t *s_scene;
static const volatile int *s_demo_on;
static const volatile int *s_demo_song;
static volatile int s_demo_due; // панель попросила следующее демо
static volatile int s_mode_due = -1; // панель выбрала режим (PL_MODE), -1 - нет
static volatile int s_snapshot_due;
static volatile uint8_t s_sys_info_due;
static volatile uint8_t s_rec_due;
static unsigned s_custom_due; // бит своей страницы; ставит ядро 1, забирает задача связи (атомарно)
static unsigned s_mod_due;    // бит модулятора; так же
static volatile int s_scene_due;
static unsigned s_scene_data_due;
static QueueHandle_t s_seq_chunk_q, s_scene_data_q, s_proj_ctl_q;

// Биты непустых очередей приёма: при тишине по UART рендер не заходит в 15 спинлоков FreeRTOS на кусок.
enum {
    RX_EDIT,
    RX_MOD_EDIT,
    RX_SCENE,
    RX_SEQ_CHUNK,
    RX_SCENE_DATA,
    RX_PROJ_CTL,
    RX_PETRI,
    RX_SEQ,
    RX_WAVE,
    RX_WT,
    RX_GRIDS,
    RX_DSEQ,
    RX_DSEQ_PAT,
    RX_SET,
    RX_PAGE,
    RX_LID_PART,
    RX_LID_CMD,
};
static uint32_t s_rx_pending;

static inline void rx_push(QueueHandle_t q, int bit, const void *item)
{
    if (xQueueSend(q, item, 0) == pdTRUE) {
        __atomic_fetch_or(&s_rx_pending, 1u << bit, __ATOMIC_RELEASE);
    }
}

static inline int rx_pop(QueueHandle_t q, int bit, void *out)
{
    if (!q || !(__atomic_load_n(&s_rx_pending, __ATOMIC_ACQUIRE) & (1u << bit))) {
        return 0;
    }
    if (xQueueReceive(q, out, 0) == pdTRUE) {
        return 1;
    }
    __atomic_fetch_and(&s_rx_pending, ~(1u << bit), __ATOMIC_ACQ_REL);
    if (uxQueueMessagesWaiting(q) > 0) {
        __atomic_fetch_or(&s_rx_pending, 1u << bit, __ATOMIC_RELEASE);
        return xQueueReceive(q, out, 0) == pdTRUE;
    }
    return 0;
}

int panel_uart_receive_edit(pl_custom_edit_t *out)
{
    return rx_pop(s_edit_q, RX_EDIT, out);
}

int panel_uart_receive_mod_edit(pl_mod_edit_t *out)
{
    return rx_pop(s_mod_edit_q, RX_MOD_EDIT, out);
}

int panel_uart_receive_scene(pl_scene_t *out)
{
    return rx_pop(s_scene_q, RX_SCENE, out);
}

void panel_uart_custom_due(unsigned mask)
{
    __atomic_fetch_or(&s_custom_due, mask, __ATOMIC_RELAXED);
}

void panel_uart_mod_due(unsigned mask)
{
    __atomic_fetch_or(&s_mod_due, mask, __ATOMIC_RELAXED);
}

void panel_uart_scene_due(void)
{
    s_scene_due = 1;
}

int panel_uart_receive_seq_chunk(pl_seq_chunk_t *out)
{
    return rx_pop(s_seq_chunk_q, RX_SEQ_CHUNK, out);
}

int panel_uart_receive_scene_data(pl_scene_data_t *out)
{
    return rx_pop(s_scene_data_q, RX_SCENE_DATA, out);
}

int panel_uart_receive_proj_ctl(uint8_t *op)
{
    return rx_pop(s_proj_ctl_q, RX_PROJ_CTL, op);
}

void panel_uart_scene_data_due(unsigned mask)
{
    __atomic_fetch_or(&s_scene_data_due, mask, __ATOMIC_RELAXED);
}

int panel_uart_receive_petri(acid_petri_frame_t *out)
{
    return rx_pop(s_petri_q, RX_PETRI, out);
}

uint32_t panel_uart_petri_count(void)
{
    return s_petri_count;
}

int panel_uart_receive_seq(uint8_t *type, uint8_t p[PANEL_SEQ_MAX])
{
    seq_frame_t f;
    if (!rx_pop(s_seq_q, RX_SEQ, &f)) {
        return 0;
    }
    *type = f.type;
    memcpy(p, f.p, PANEL_SEQ_MAX);
    return 1;
}

void panel_uart_use_grids(const pl_grids_pat_t *user)
{
    s_gpat = user;
}

void panel_uart_use_draw(const acid_draw_t *d)
{
    s_draw = d;
}

int panel_uart_receive_wave(pl_wave_frame_t *out)
{
    return rx_pop(s_wave_q, RX_WAVE, out);
}

void panel_uart_use_wt(const acid_wt_t *w)
{
    s_wt = w;
}

int panel_uart_receive_wt(pl_wt_frame_t *out)
{
    return rx_pop(s_wt_q, RX_WT, out);
}

int panel_uart_receive_grids(uint8_t *type, uint8_t p[PANEL_GRIDS_MAX])
{
    grids_frame_t f;
    if (!rx_pop(s_grids_q, RX_GRIDS, &f)) {
        return 0;
    }
    *type = f.type;
    memcpy(p, f.p, PANEL_GRIDS_MAX);
    return 1;
}

void panel_uart_seq_pos_due(void)
{
    s_seq_pos_due = 1;
}

void panel_uart_use_dseq(const acid_dseq_t *dq)
{
    s_dseq = dq;
}

void panel_uart_dseq_pos_due(void)
{
    s_dseq_pos_due = 1;
}

int panel_uart_receive_dseq(uint8_t *type, uint8_t p[PANEL_DSEQ_MAX])
{
    dseq_frame_t f;
    if (!rx_pop(s_dseq_q, RX_DSEQ, &f)) {
        return 0;
    }
    *type = f.type;
    memcpy(p, f.p, PANEL_DSEQ_MAX);
    return 1;
}

int panel_uart_receive_dseq_pat(pl_dseq_pat_drum_t *out)
{
    return rx_pop(s_dseq_pat_q, RX_DSEQ_PAT, out);
}

void panel_uart_set_bsp_bpm(int bpm)
{
    s_bsp_bpm = bpm;
}

int panel_uart_receive(pl_set_t *out)
{
    return rx_pop(s_set_q, RX_SET, out);
}

int panel_uart_receive_page(int *page)
{
    uint8_t p;
    if (!rx_pop(s_page_q, RX_PAGE, &p)) {
        return 0;
    }
    *page = p;
    return 1;
}

void panel_uart_send_knob(const acid_link_ev_t *ev)
{
    if (s_knob_q) {
        xQueueSend(s_knob_q, ev, 0);
    }
}

static pl_load_t s_load;
static volatile int s_load_due;

void panel_uart_send_load(const pl_load_t *l)
{
    s_load = *l; // 6 байт, рваное значение - одна неверная цифра на полсекунды
    s_load_due = 1;
}

int panel_uart_take_demo(void)
{
    if (!s_demo_due) {
        return 0;
    }
    s_demo_due = 0;
    return 1;
}

int panel_uart_take_mode(void)
{
    return __atomic_exchange_n(&s_mode_due, -1, __ATOMIC_RELAXED);
}

void panel_uart_snapshot_due(void)
{
    s_snapshot_due = 1;
}

void panel_uart_sys_info_due(void)
{
    s_sys_info_due = 1;
}

void panel_uart_rec_due(void)
{
    s_rec_due = 1;
}

static QueueHandle_t s_lid_parts, s_lid_cmds, s_lid_status;
int panel_uart_lid_part(pl_lid_part_t *p) { return rx_pop(s_lid_parts, RX_LID_PART, p); }
int panel_uart_lid_cmd(pl_lid_cmd_t *c) { return rx_pop(s_lid_cmds, RX_LID_CMD, c); }
void panel_uart_lid_status(const pl_lid_state_t *s) { xQueueOverwrite(s_lid_status, s); }

static void send(uint8_t type, const void *p, size_t n)
{
    uint8_t f[PL_FRAME_MAX];
    size_t len = pl_encode(type, p, n, f);
    uart_write_bytes(PORT, f, len);
}

// Логи копятся в PSRAM (panel_log); панель получает их кусками по 127 байт.
// Не больше четырех кадров за проход, чтобы не задерживать снимок и ручки.
static void send_logs(void)
{
    uint8_t text[PL_LOG_TEXT_MAX];
    uint8_t payload[PL_LOG_CHUNK];
    for (int i = 0; i < 4; i++) {
        size_t n = panel_log_read(text, sizeof text);
        if (n == 0) {
            return;
        }
        pl_log_pack((const char *)text, n, payload);
        send(PL_LOG, payload, sizeof payload);
    }
}

static void send_sys_info(void)
{
    pl_sys_info_t sinfo;
    synth_ota_fill_sys_info(&sinfo);
    send(PL_SYS_INFO, &sinfo, sizeof sinfo);
}

static void send_rec_state(void)
{
    pl_rec_state_t st;
    usb_rec_get_state(&st);
    send(PL_REC_STATE, &st, sizeof st);
}

static void send_snapshot(void)
{
    static pl_snapshot_t snap;
    static pl_snapshot2_t snap2;
    memset(&snap, 0, sizeof snap);
    memset(&snap2, 0, sizeof snap2);
    snap.mode = *s_live ? 1 : 0; // демо, дрон и секвенсер без BSP - 0: статус панели по demo
    snap.demo = s_synth->drone ? PL_DEMO_DRONE : snap.mode ? PL_MODE_LIVE : (uint8_t)*s_demo_song;
    snap.bsp_page = (uint8_t)acid_link_page(s_link, s_synth);
    for (int p = 0; p < PL_PAGES; p++) {
        for (int e = 0; e < PL_KNOBS; e++) {
            snap.raw[p][e] = (uint8_t)acid_synth_user_knob(s_synth, p, e);
            int i = p * PL_KNOBS + e;
            snap2.held[i / 8] |= (uint8_t)((s_link->held[p][e] ? 1 : 0) << (i % 8));
        }
    }
    memcpy(snap2.bsp_pos, s_link->bsp_pos, sizeof snap2.bsp_pos);
    for (int e = 0; e < ACID_REVERB_KNOBS; e++) {
        snap2.reverb[e] = (uint8_t)acid_synth_knob(s_synth, ACID_PAGE_REVERB, e + 1);
    }
    for (int e = 0; e < ACID_PITCH_KNOBS; e++) {
        snap2.pitch[e] = (uint8_t)acid_synth_knob(s_synth, ACID_PAGE_PITCH, e + 1);
    }
    uint8_t shape[PL_VOICES][PL_KNOBS];
    for (int k = 0; k < PL_VOICES; k++) memcpy(shape[k], s_synth->voice[k].shape.raw, PL_KNOBS);
    send(PL_SHAPE_STATE, shape, sizeof shape);
    send(PL_SNAPSHOT, &snap, sizeof snap);
    send(PL_SNAPSHOT2, &snap2, sizeof snap2); // вторая часть снимка: BSP, подхват, реверб, pitch
}

static void send_custom(int up)
{
    static pl_custom_t f;
    f.up = (uint8_t)up;
    memset(f.held, 0, sizeof f.held);
    for (int e = 1; e < PL_KNOBS; e++) {
        for (int i = 0; i < PL_TARGETS; i++) {
            const acid_target_t *t = &s_custom->t[up][e][i];
            f.t[e - 1][i] = t->page == ACID_CUSTOM_NONE ? (pl_target_t){PL_NONE, 0, 0}
                                                        : (pl_target_t){(uint8_t)(t->page << 4 | t->enc), t->lo, t->hi};
        }
        f.val[e - 1] = (uint8_t)acid_custom_value(s_custom, s_synth, up, e);
        f.held[(e - 1) / 8] |= (uint8_t)((s_link->held[ACID_USER_FIRST + up][e] ? 1 : 0) << ((e - 1) % 8));
    }
    send(PL_CUSTOM, &f, sizeof f);
}

static void send_mod(int k)
{
    pl_mod_t f = {.mod = (uint8_t)k};
    memcpy(f.knob, s_mod->m[k].knob, PL_KNOBS);
    for (int i = 0; i < PL_MOD_TARGETS; i++) {
        f.t[i].page = s_mod->m[k].t[i].page;
        f.t[i].enc = s_mod->m[k].t[i].enc;
    }
    for (int e = 1; e < PL_KNOBS; e++) {
        f.held[(e - 1) / 8] |= (uint8_t)((s_link->held[ACID_PAGE_MOD1 + k][e] ? 1 : 0) << ((e - 1) % 8));
    }
    send(PL_MOD, &f, sizeof f);
}

static int mod_pos_active(void)
{
    if (*s_demo_on) {
        return 0;
    }
    if (s_link->mod_page >= 0) {
        return 1;
    }
    for (int k = 0; k < ACID_MODS; k++) {
        for (int i = 0; i < ACID_MOD_TARGETS; i++) {
            if (s_mod->m[k].t[i].page != ACID_MOD_NONE) {
                return 1;
            }
        }
    }
    return 0;
}

static void send_scene_state(void)
{
    pl_scene_state_t st = {s_scene->used, s_scene->cur < 0 ? PL_NONE : (uint8_t)s_scene->cur, (uint8_t)s_scene->state};
    send(PL_SCENE_STATE, &st, sizeof st);
}

static void send_scene_data(int idx)
{
    pl_scene_data_t sd;
    sd.idx = (uint8_t)idx;
    sd.used = (uint8_t)((s_scene->used >> idx) & 1);
    for (int p = 0; p < PL_PAGES; p++) {
        for (int e = 1; e < PL_KNOBS; e++) {
            sd.knob[p][e - 1] = s_scene->knob[idx][p][e];
        }
    }
    for (int e = 1; e < PL_KNOBS; e++) {
        sd.user0[e - 1] = s_scene->user[idx][0][e];
    }
    send(PL_SCENE_DATA, &sd, sizeof sd);
}

// Всё секвенсера синта k: ядро 1 может править посреди копии - старое значение до следующего HELLO, звук не трогает.
static void send_seq_meta(int k)
{
    pl_seq_meta_t meta;
    const acid_seq_track_t *t = &s_seq->t[k];
    meta.synth = (uint8_t)k;
    for (int i = 0; i < PL_SEQ_PATS; i++) {
        meta.oct[i] = (uint8_t)(t->oct[i] + 2);
    }
    memcpy(meta.scale, t->scale, sizeof meta.scale);
    for (int i = 0; i < PL_SEQ_PATS; i++) meta.len[i] = (uint8_t)t->len[i];
    memcpy(meta.div, t->div, sizeof meta.div);
    memcpy(meta.cell, t->cell, sizeof meta.cell);
    memcpy(meta.rep, t->rep, sizeof meta.rep);
    meta.run = t->run;
    meta.edit = t->edit;
    meta.bpm = s_seq->bpm;
    send(PL_SEQ_META, &meta, sizeof meta);
}

static void seq_pos(int k, pl_seq_pos_t *p)
{
    const acid_seq_track_t *t = &s_seq->t[k];
    int bpm = s_bsp_bpm;
    *p = (pl_seq_pos_t){(uint8_t)k, t->cur_pat, t->step, t->row, t->c, t->n, t->run,
                        (uint8_t)(bpm > 0 ? bpm : s_seq->bpm)};
}

static void link_task(void *arg)
{
    (void)arg;
    static pl_rx_t rx;
    static pl_petri_rx_t prx;
    static acid_petri_frame_t pf;
    pl_rx_init(&rx);
    uint8_t buf[64];
    int mod_div = 0;
    uint32_t last_ms = 0;
    for (;;) {
        int n = uart_read_bytes(PORT, buf, sizeof buf, POLL_TICKS);
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (last_ms && now_ms - last_ms > 1000) {
            ESP_LOGW(TAG, "link task gap %lu ms", (unsigned long)(now_ms - last_ms));
        }
        last_ms = now_ms;
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            size_t len;
            int got = pl_rx_feed(&rx, buf[i], &type, &p, &len);
            while (got) {
                if (type == PL_SET && len == sizeof(pl_set_t)) {
                    pl_set_t set;
                    memcpy(&set, p, sizeof set);
                    rx_push(s_set_q, RX_SET, &set);
                } else if (type == PL_PAGE && len == 1) {
                    rx_push(s_page_q, RX_PAGE, p);
                } else if (type == PL_CUSTOM_EDIT && len == sizeof(pl_custom_edit_t)) {
                    rx_push(s_edit_q, RX_EDIT, p);
                } else if (type == PL_MOD_EDIT && len == sizeof(pl_mod_edit_t)) {
                    rx_push(s_mod_edit_q, RX_MOD_EDIT, p);
                } else if (type == PL_SCENE && len == sizeof(pl_scene_t)) {
                    rx_push(s_scene_q, RX_SCENE, p);
                } else if (type == PL_SEQ_PAT_CHUNK && len == sizeof(pl_seq_chunk_t)) {
                    rx_push(s_seq_chunk_q, RX_SEQ_CHUNK, p);
                } else if (type == PL_SCENE_DATA && len == sizeof(pl_scene_data_t)) {
                    rx_push(s_scene_data_q, RX_SCENE_DATA, p);
                } else if (type == PL_PROJ_CTL && len == 1) {
                    rx_push(s_proj_ctl_q, RX_PROJ_CTL, p);
                } else if (type >= PL_PETRI_0 && type <= PL_PETRI_3) {
                    if (pl_petri_collect(&prx, type, p, len)) {
                        memcpy(pf.tab, prx.tab, sizeof pf.tab);
                        memcpy(pf.mods, prx.mods, sizeof pf.mods);
                        pf.jumps = prx.jumps;
                        xQueueOverwrite(s_petri_q, &pf); // синту нужна только последняя
                        __atomic_fetch_or(&s_rx_pending, 1u << RX_PETRI, __ATOMIC_RELEASE);
                        s_petri_count++;
                    }
                } else if (((type >= PL_SEQ_STEP && type <= PL_SEQ_BPM) || type == PL_SEQ_SCALE || type == PL_SEQ_LEN || type == PL_SEQ_DIV || type == PL_SEQ_DUP || type == PL_VOICE_ROUTE || type == PL_POLY_SIZE || type == PL_SEQ_LOCK || type == PL_SEQ_HOLD || type == PL_SEQ_COPY) && len <= PANEL_SEQ_MAX) {
                    seq_frame_t f = {.type = type};
                    memcpy(f.p, p, len);
                    rx_push(s_seq_q, RX_SEQ, &f);
                } else if ((type == PL_GRIDS_PAT || type == PL_GRIDS_CELL) && len <= PANEL_GRIDS_MAX) {
                    grids_frame_t f = {.type = type};
                    memcpy(f.p, p, len);
                    rx_push(s_grids_q, RX_GRIDS, &f);
                } else if ((type == PL_DSEQ_STEP || type == PL_DSEQ_CTRL || type == PL_DSEQ_ROW) &&
                           len <= PANEL_DSEQ_MAX) {
                    dseq_frame_t f = {.type = type};
                    memcpy(f.p, p, len);
                    rx_push(s_dseq_q, RX_DSEQ, &f);
                } else if (type == PL_DSEQ_PAT_DRUM && len == sizeof(pl_dseq_pat_drum_t)) {
                    rx_push(s_dseq_pat_q, RX_DSEQ_PAT, p);
                } else if (type == PL_DEMO) {
                    s_demo_due = 1;
                } else if (type == PL_MODE && len == 1) {
                    s_mode_due = p[0];
                } else if (type == PL_WAVE && len == sizeof(pl_wave_frame_t)) {
                    pl_wave_frame_t w;
                    memcpy(&w, p, sizeof w);
                    rx_push(s_wave_q, RX_WAVE, &w);
                } else if (type == PL_WT && len == sizeof(pl_wt_frame_t)) {
                    pl_wt_frame_t wt;
                    memcpy(&wt, p, sizeof wt);
                    rx_push(s_wt_q, RX_WT, &wt);
                } else if (type == PL_LID_PART) {
                    rx_push(s_lid_parts, RX_LID_PART, p);
                } else if (type == PL_LID_CMD) {
                    rx_push(s_lid_cmds, RX_LID_CMD, p);
                } else if (type == PL_HELLO) {
                    seq_frame_t hf = {.type = PL_SEQ_HOLD, .p = {0xFF, 0, 0}};
                    rx_push(s_seq_q, RX_SEQ, &hf);
                    s_snapshot_due = 1;
                    s_rec_due = 1;
                } else if (type == PL_REC_CTL && len == 1) {
                    usb_rec_cmd(p[0]);
                } else if (type == PL_OTA_ENTER && len == PL_OTA_MAGIC_LEN &&
                           memcmp(p, PL_OTA_MAGIC_BYTES, PL_OTA_MAGIC_LEN) == 0) {
                    synth_ota_request_reboot();
                }
                got = pl_rx_next(&rx, &type, &p, &len);
            }
        }
        pl_lid_state_t lid;
        if (xQueueReceive(s_lid_status, &lid, 0) == pdTRUE) send(PL_LID_STATE, &lid, sizeof lid);
        uint8_t l_synth, l_pat, l_step, l_enc, l_val;
        while (acid_link_lock_take((acid_link_t *)s_link, &l_synth, &l_pat, &l_step, &l_enc, &l_val)) {
            uint8_t lbuf[5];
            if (pl_pack_seq_lock(lbuf, l_synth, l_pat, l_step, l_enc, l_val) == 5) {
                send(PL_SEQ_LOCK, lbuf, 5);
            }
        }
        unsigned due = __atomic_exchange_n(&s_custom_due, 0, __ATOMIC_RELAXED);
        unsigned mdue = __atomic_exchange_n(&s_mod_due, 0, __ATOMIC_RELAXED);
        static int s_chunk_synth = -1;
        static int s_chunk_pat = 0;
        static int s_chunk_offset = 0;
        static int s_lock_synth = -1;
        static int s_lock_pat = 0;
        static int s_lock_step = 0;
        static int s_dseq_pat = -1;
        static int s_dseq_drm = 0;
        if (s_sys_info_due) {
            s_sys_info_due = 0;
            send_sys_info();
        }
        if (s_rec_due) {
            s_rec_due = 0;
            send_rec_state();
        }
        if (s_snapshot_due) {
            s_snapshot_due = 0;
            send_snapshot();
            send_sys_info();
            due = (1u << ACID_USER_PAGES) - 1; // за снимком - свои страницы, модуляторы и сцены
            mdue = (1u << ACID_MODS) - 1;
            s_scene_due = 1;
            __atomic_fetch_or(&s_scene_data_due, s_scene->used, __ATOMIC_RELAXED);
            for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
                send_seq_meta(k);
            }
            if (s_dseq) {
                pl_dseq_meta_t meta;
                meta.run = s_dseq->run;
                meta.edit = s_dseq->edit;
                memcpy(meta.len, s_dseq->len, sizeof meta.len);
                memcpy(meta.div, s_dseq->div, sizeof meta.div);
                memcpy(meta.swing, s_dseq->swing, sizeof meta.swing);
                memcpy(meta.cell, s_dseq->cell, sizeof meta.cell);
                memcpy(meta.rep, s_dseq->rep, sizeof meta.rep);
                send(PL_DSEQ_META, &meta, sizeof meta);
                s_dseq_pat = 0;
                s_dseq_drm = 0;
                s_dseq_pos_due = 1;
            } else {
                s_dseq_pat = -1;
            }
            // Два прохода: сначала OWN, затем ведомые, иначе цель выше по номеру ещё не станет OWN.
            for (int pass = 0; pass < 2; pass++) {
                for (int k = 0; k < ACID_VOICES; k++) {
                    int mode = acid_synth_route(s_synth, k);
                    if ((pass == 0) != (mode == ACID_ROUTE_OWN)) {
                        continue;
                    }
                    uint8_t route_buf[3];
                    if (pl_pack_voice_route(route_buf, k, mode, acid_synth_route_target(s_synth, k)) == 3) {
                        send(PL_VOICE_ROUTE, route_buf, 3);
                    }
                }
            }
            s_chunk_synth = 0;
            s_chunk_pat = 0;
            s_chunk_offset = 0;
            s_lock_synth = 0;
            s_lock_pat = 0;
            s_lock_step = 0;
            for (int k = 0; s_gpat && k < PL_GRIDS_USER; k++) {
                pl_grids_pat_frame_t fr = {.slot = (uint8_t)k, .pat = s_gpat[k]};
                send(PL_GRIDS_PAT, &fr, sizeof fr);
            }
            for (int k = 0; s_draw && k < ACID_DRAW_SLOTS; k++) {
                pl_wave_frame_t fr = {.slot = (uint8_t)k, .used = (uint8_t)(s_draw->used ? 1 : 0)};
                memcpy(fr.pt, s_draw->pt[k], PL_WAVE_POINTS);
                send(PL_WAVE, &fr, sizeof fr);
            }
            for (int k = 0; s_wt && k < ACID_WT_CELLS; k++) {
                pl_wt_frame_t fr = {.cell = (uint8_t)k};
                memcpy(fr.pt, s_wt->pt[k], PL_WT_POINTS);
                send(PL_WT, &fr, sizeof fr);
            }
        }
        if (s_chunk_synth >= 0) {
            int sent = 0;
            while (sent < 4 && s_chunk_synth < ACID_SEQ_SYNTHS) {
                const acid_seq_track_t *t = &s_seq->t[s_chunk_synth];
                int empty = 1;
                for (int i = 0; i < PL_SEQ_CHUNK_STEPS; i++) {
                    if (t->pat[s_chunk_pat][s_chunk_offset + i] != ACID_SEQ_REST) {
                        empty = 0;
                        break;
                    }
                }
                if (!empty) {
                    pl_seq_chunk_t chunk;
                    chunk.synth = (uint8_t)s_chunk_synth;
                    chunk.pat = (uint8_t)s_chunk_pat;
                    chunk.offset = (uint8_t)s_chunk_offset;
                    memcpy(chunk.steps, &t->pat[s_chunk_pat][s_chunk_offset], PL_SEQ_CHUNK_STEPS);
                    send(PL_SEQ_PAT_CHUNK, &chunk, sizeof chunk);
                    sent++;
                }
                s_chunk_offset += PL_SEQ_CHUNK_STEPS;
                if (s_chunk_offset >= PL_SEQ_STEPS) {
                    s_chunk_offset = 0;
                    s_chunk_pat++;
                    if (s_chunk_pat >= PL_SEQ_PATS) {
                        s_chunk_pat = 0;
                        s_chunk_synth++;
                        if (s_chunk_synth >= ACID_SEQ_SYNTHS) {
                            s_chunk_synth = -1;
                            break;
                        }
                    }
                }
            }
        }
        if (s_lock_synth >= 0) {
            int sent_locks = 0;
            while (sent_locks < 4 && s_lock_synth < ACID_SEQ_SYNTHS) {
                acid_seq_lock_t locks[ACID_SEQ_LOCKS_PER_STEP];
                int nlocks = acid_seq_step_locks(s_seq, s_lock_synth, s_lock_pat, s_lock_step, locks);
                for (int i = 0; i < nlocks && sent_locks < 4; i++) {
                    uint8_t lbuf[5];
                    if (pl_pack_seq_lock(lbuf, s_lock_synth, s_lock_pat, s_lock_step, locks[i].enc, locks[i].val) == 5) {
                        send(PL_SEQ_LOCK, lbuf, 5);
                        sent_locks++;
                    }
                }
                s_lock_step++;
                if (s_lock_step >= ACID_SEQ_STEPS) {
                    s_lock_step = 0;
                    s_lock_pat++;
                    if (s_lock_pat >= ACID_SEQ_PATS) {
                        s_lock_pat = 0;
                        s_lock_synth++;
                        if (s_lock_synth >= ACID_SEQ_SYNTHS) {
                            s_lock_synth = -1;
                            break;
                        }
                    }
                }
            }
        }
        if (s_dseq && s_dseq_pat >= 0) {
            int sent_pat = 0;
            while (sent_pat < 4 && s_dseq_pat < PL_DSEQ_PATS) {
                const uint8_t *steps = s_dseq->pat[s_dseq_pat][s_dseq_drm];
                int nonempty = 0;
                for (int st = 0; st < PL_DSEQ_STEPS; st++) {
                    if (steps[st] != 0) {
                        nonempty = 1;
                        break;
                    }
                }
                if (nonempty) {
                    pl_dseq_pat_drum_t f;
                    f.pat = (uint8_t)s_dseq_pat;
                    f.drum = (uint8_t)s_dseq_drm;
                    memcpy(f.steps, steps, PL_DSEQ_STEPS);
                    send(PL_DSEQ_PAT_DRUM, &f, sizeof f);
                    sent_pat++;
                }
                if (++s_dseq_drm >= PL_DSEQ_DRUMS) {
                    s_dseq_drm = 0;
                    if (++s_dseq_pat >= PL_DSEQ_PATS) {
                        s_dseq_pat = -1;
                        break;
                    }
                }
            }
        }
        for (int up = 0; up < ACID_USER_PAGES; up++) {
            if (due & (1u << up)) {
                send_custom(up);
            }
        }
        for (int k = 0; k < ACID_MODS; k++) {
            if (mdue & (1u << k)) {
                send_mod(k);
            }
        }
        if (++mod_div >= 5) { // ~20 Гц при POLL_TICKS = 10 мс
            mod_div = 0;
            if (mod_pos_active()) {
                uint8_t mpos[PL_MOD_POS_LEN]; // выходы int8 и следом место в периоде
                for (int k = 0; k < PL_MOD_PAGES; k++) {
                    float o = acid_mod_out(s_mod, k) * 127.0f;
                    int v = (int)(o + (o < 0.0f ? -0.5f : 0.5f));
                    mpos[k] = (uint8_t)(int8_t)(v < -127 ? -127 : v > 127 ? 127 : v);
                    mpos[PL_MOD_PAGES + k] = (uint8_t)acid_mod_pos(s_mod, k);
                }
                send(PL_MOD_POS, mpos, sizeof mpos);
            }
        }
        if (s_scene_due) {
            s_scene_due = 0;
            send_scene_state();
        }
        unsigned sd_due = __atomic_load_n(&s_scene_data_due, __ATOMIC_RELAXED);
        if (sd_due) {
            int sd_sent = 0;
            unsigned sd_clear = 0;
            for (int k = 0; k < PL_SCENES && sd_sent < 2; k++) {
                if (sd_due & (1u << k)) {
                    send_scene_data(k);
                    sd_clear |= 1u << k;
                    sd_sent++;
                }
            }
            if (sd_clear) {
                __atomic_fetch_and(&s_scene_data_due, ~sd_clear, __ATOMIC_RELAXED);
            }
        }
        if (s_load_due) {
            s_load_due = 0;
            pl_load_t l = s_load;
            send(PL_LOAD, &l, sizeof l);
        }
        // Шаг Grids: синт меняет его на тике клока (раз в шестнадцатую), опрос раз в 10 мс успевает.
        static int grids_sent = -2;
        int g = s_synth->grids_step;
        if (g != grids_sent) {
            grids_sent = g;
            uint8_t b = g < 0 ? 0xFF : (uint8_t)g;
            send(PL_GRIDS_STEP, &b, 1);
        }
        // Позиция секвенсеров: шаг меняется раз в шестнадцатую, опрос раз в 10 мс успевает.
        static pl_seq_pos_t seq_sent[ACID_SEQ_SYNTHS];
        if (s_seq_pos_due) {
            s_seq_pos_due = 0;
            memset(seq_sent, 0xFF, sizeof seq_sent); // такой позиции не бывает: уйдёт заново
        }
        for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
            pl_seq_pos_t pos;
            seq_pos(k, &pos);
            if (memcmp(&pos, &seq_sent[k], sizeof pos) != 0) {
                seq_sent[k] = pos;
                send(PL_SEQ_POS, &pos, sizeof pos);
            }
        }
        static pl_dseq_pos_t dseq_pos_sent;
        if (s_dseq_pos_due) {
            s_dseq_pos_due = 0;
            memset(&dseq_pos_sent, 0xFF, sizeof dseq_pos_sent); // такой позиции не бывает: уйдёт заново
        }
        if (s_dseq) {
            pl_dseq_pos_t pos = {s_dseq->cur_pat, s_dseq->step, s_dseq->row, s_dseq->c, s_dseq->n, s_dseq->run};
            if (memcmp(&pos, &dseq_pos_sent, sizeof pos) != 0) {
                dseq_pos_sent = pos;
                send(PL_DSEQ_POS, &pos, sizeof pos);
            }
        }
        acid_link_ev_t ev;
        while (xQueueReceive(s_knob_q, &ev, 0) == pdTRUE) {
            pl_knob_t k = {ev.page, ev.enc, ev.value, ev.src, ev.bsp_pos, ev.held};
            send(PL_KNOB, &k, sizeof k);
        }
        send_logs();
    }
}

esp_err_t panel_uart_start(const acid_synth_t *s, const acid_link_t *l, const acid_custom_t *c, const acid_scene_t *sc,
                           const acid_seq_t *q, const acid_mod_t *m, const volatile int *demo_on,
                           const volatile int *live, const volatile int *demo_song)
{
    s_live = live;
    s_synth = s;
    s_seq = q;
    s_mod = m;
    s_link = l;
    s_custom = c;
    s_scene = sc;
    s_demo_on = demo_on;
    s_demo_song = demo_song;
    const uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_driver_install(PORT, RX_BUF, TX_BUF, 0, NULL, 0), TAG, "uart install");
    ESP_RETURN_ON_ERROR(uart_param_config(PORT, &cfg), TAG, "uart config");
    ESP_RETURN_ON_ERROR(uart_set_pin(PORT, PIN_TX, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), TAG, "uart pins");
    gpio_pullup_en(PIN_RX); // панель без питания: вход в покое единица, меньше мусора
    s_lid_parts = xQueueCreate(2, sizeof(pl_lid_part_t));
    s_lid_cmds = xQueueCreate(8, sizeof(pl_lid_cmd_t));
    s_lid_status = xQueueCreate(1, sizeof(pl_lid_state_t));
    if (!s_lid_parts || !s_lid_cmds || !s_lid_status) return ESP_ERR_NO_MEM;
    s_set_q = xQueueCreate(SET_QUEUE, sizeof(pl_set_t));
    s_knob_q = xQueueCreate(KNOB_QUEUE, sizeof(acid_link_ev_t));
    s_page_q = xQueueCreate(4, 1);
    s_edit_q = xQueueCreate(8, sizeof(pl_custom_edit_t));
    s_mod_edit_q = xQueueCreate(8, sizeof(pl_mod_edit_t));
    s_scene_q = xQueueCreate(4, sizeof(pl_scene_t));
    s_petri_q = xQueueCreate(1, sizeof(acid_petri_frame_t));
    s_seq_q = xQueueCreate(32, sizeof(seq_frame_t)); // рисование пальцем: шаг за шагом, кадр на шаг
    s_grids_q = xQueueCreate(8, sizeof(grids_frame_t)); // тапы по клеткам редактора и целые рисунки
    s_wave_q = xQueueCreate(4, sizeof(pl_wave_frame_t)); // рисование формы: последняя на модулятор
    s_wt_q = xQueueCreate(16, sizeof(pl_wt_frame_t));    // 2D-вейвтейбл DRAW: до всех 16 ячеек за раз (FILL)
    s_seq_chunk_q = xQueueCreate(8, sizeof(pl_seq_chunk_t));
    s_scene_data_q = xQueueCreate(8, sizeof(pl_scene_data_t));
    s_proj_ctl_q = xQueueCreate(4, 1);
    s_dseq_q = xQueueCreate(32, sizeof(dseq_frame_t));
    s_dseq_pat_q = xQueueCreate(8, sizeof(pl_dseq_pat_drum_t));
    if (!s_set_q || !s_knob_q || !s_page_q || !s_edit_q || !s_mod_edit_q || !s_scene_q || !s_petri_q || !s_seq_q ||
        !s_grids_q || !s_wave_q || !s_wt_q || !s_seq_chunk_q || !s_scene_data_q || !s_proj_ctl_q || !s_dseq_q ||
        !s_dseq_pat_q) {
        return ESP_ERR_NO_MEM;
    }
    // Ниже slot1 и USB: связь с экраном подождёт, звук нет.
    xTaskCreatePinnedToCore(link_task, "panel", 4096, NULL, 3, NULL, 0);
    return ESP_OK;
}
