#include "link.h"
#include "ui_lid.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "pl_log.h"

#define PORT UART_NUM_1
#define PIN_TX 2
#define PIN_RX 40
#define BAUD 1000000

static const char *TAG = "link";
static pl_rx_t s_rx;
static link_log_cb_t s_log_cb;

void link_set_log_cb(link_log_cb_t cb)
{
    s_log_cb = cb;
}

void link_reset(void)
{
    pl_rx_init(&s_rx);
}

static void send(uint8_t type, const void *p, size_t n)
{
    uint8_t f[PL_FRAME_MAX];
    uart_write_bytes(PORT, f, pl_encode(type, p, n, f));
}

esp_err_t link_start(void)
{
    const uart_config_t cfg = {.baud_rate = BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                               .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                               .source_clk = UART_SCLK_DEFAULT};
    ESP_RETURN_ON_ERROR(uart_driver_install(PORT, 4096, 1024, 0, NULL, 0), TAG, "install");
    ESP_RETURN_ON_ERROR(uart_param_config(PORT, &cfg), TAG, "config");
    ESP_RETURN_ON_ERROR(uart_set_pin(PORT, PIN_TX, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), TAG, "pins");
    gpio_pullup_en(PIN_RX); // синт без питания: вход в покое единица
    pl_rx_init(&s_rx);
    return ESP_OK;
}

void link_poll(pl_model_t *m, uint32_t ms)
{
    uint8_t buf[256];
    int n;
    while ((n = uart_read_bytes(PORT, buf, sizeof buf, 0)) > 0) {
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            size_t len;
            int got = pl_rx_feed(&s_rx, buf[i], &type, &p, &len);
            while (got) {
                if (type == PL_LID_STATE && len == sizeof(pl_lid_state_t)) {
                    ul_receive(m, p, ms);
                } else if (type == PL_LOG) {
                    char text[PL_LOG_CHUNK];
                    size_t n = pl_log_unpack(p, len, text, sizeof text);
                    if (s_log_cb && n > 0) {
                        s_log_cb(text, n);
                    }
                } else {
                    pl_model_apply(m, type, p, len, ms);
                }
                got = pl_rx_next(&s_rx, &type, &p, &len);
            }
        }
    }
    pl_model_mod_expire(m, ms); // в демо синт выход модуляторов не шлёт: точки на ручках встают на базу
    static int linked, seen;
    int now_linked = pl_model_linked(m, ms);
    if (m->have && (!seen || now_linked != linked)) {
        uint32_t age = ms - m->last_rx_ms;
        if (now_linked) {
            ESP_LOGI(TAG, "synth link up, rx age %lu ms", (unsigned long)age);
        } else {
            ESP_LOGW(TAG, "synth link lost: no valid frame for %lu ms (now %lu, last %lu)", (unsigned long)age,
                     (unsigned long)ms, (unsigned long)m->last_rx_ms);
        }
        linked = now_linked;
        seen = 1;
    }
    if (pl_model_need_hello(m, ms)) {
        send(PL_HELLO, NULL, 0);
        pl_model_hello_sent(m, ms);
    }
}

void link_set(int page, int enc, int v)
{
    pl_set_t s = {(uint8_t)page, (uint8_t)enc, (uint8_t)v};
    send(PL_SET, &s, sizeof s);
}

void link_page(int page)
{
    uint8_t p = (uint8_t)page;
    send(PL_PAGE, &p, 1);
}

void link_custom_edit(const pl_custom_edit_t *e)
{
    send(PL_CUSTOM_EDIT, e, sizeof *e);
}

void link_mod_edit(const pl_mod_edit_t *e)
{
    send(PL_MOD_EDIT, e, sizeof *e);
}

void link_scene(int op, int n, int bars)
{
    pl_scene_t s = {(uint8_t)op, (uint8_t)n, (uint8_t)bars};
    send(PL_SCENE, &s, sizeof s);
}

void link_mode(int mode)
{
    uint8_t m = (uint8_t)mode;
    send(PL_MODE, &m, 1);
}

void link_petri(const uint8_t out[4][PL_PETRI_PART_MAX], const size_t len[4])
{
    for (int k = 0; k < 4; k++) {
        send((uint8_t)(PL_PETRI_0 + k), out[k], len[k]); // uart_write_bytes под мьютексом: кадр не рвётся
    }
}

void link_seq_step(int synth, int pat, int step, int v)
{
    uint8_t p[4] = {(uint8_t)synth, (uint8_t)pat, (uint8_t)step, (uint8_t)v};
    send(PL_SEQ_STEP, p, sizeof p);
}

void link_seq_oct(int synth, int pat, int oct)
{
    uint8_t p[3] = {(uint8_t)synth, (uint8_t)pat, (uint8_t)(oct + 2)};
    send(PL_SEQ_OCT, p, sizeof p);
}

void link_seq_scale(int synth, int pat, int scale)
{
    uint8_t p[3] = {(uint8_t)synth, (uint8_t)pat, (uint8_t)scale};
    send(PL_SEQ_SCALE, p, sizeof p);
}

void link_seq_len(int synth, int pat, int len)
{
    uint8_t p[3];
    size_t n = (size_t)pl_pack_seq_len(p, synth, pat, len);
    send(PL_SEQ_LEN, p, n);
}

void link_seq_div(int synth, int pat, int div)
{
    uint8_t p[3];
    size_t n = (size_t)pl_pack_seq_div(p, synth, pat, div);
    send(PL_SEQ_DIV, p, n);
}

void link_seq_row(int synth, int row, const uint8_t cells[PL_SEQ_CELLS], int rep)
{
    uint8_t p[3 + PL_SEQ_CELLS];
    p[0] = (uint8_t)synth;
    p[1] = (uint8_t)row;
    memcpy(p + 2, cells, PL_SEQ_CELLS);
    p[2 + PL_SEQ_CELLS] = (uint8_t)rep;
    send(PL_SEQ_ROW, p, sizeof p);
}

void link_seq_ctrl(int synth, int run, int edit)
{
    uint8_t p[3] = {(uint8_t)synth, (uint8_t)run, (uint8_t)edit};
    send(PL_SEQ_CTRL, p, sizeof p);
}

void link_seq_bpm(int bpm)
{
    uint8_t b = (uint8_t)bpm;
    send(PL_SEQ_BPM, &b, 1);
}

void link_seq_dup(int synth, int pat)
{
    uint8_t p[2];
    size_t n = (size_t)pl_pack_seq_dup(p, synth, pat);
    send(PL_SEQ_DUP, p, n);
}

void link_seq_hold(int synth, int pat, int step, int hold)
{
    uint8_t p[3];
    int n = pl_pack_seq_hold(p, hold ? synth : 0xFF, pat, step);
    if (n > 0) {
        send(PL_SEQ_HOLD, p, (size_t)n);
    }
}

void link_seq_lock(int synth, int pat, int step, int enc, int val)
{
    uint8_t p[5];
    int n = pl_pack_seq_lock(p, synth, pat, step, enc, val);
    if (n > 0) {
        send(PL_SEQ_LOCK, p, (size_t)n);
    }
}

void link_dseq_step(int pat, int drum, int step, uint8_t v)
{
    uint8_t p[4] = {(uint8_t)pat, (uint8_t)drum, (uint8_t)step, v};
    send(PL_DSEQ_STEP, p, sizeof p);
}

void link_dseq_pat_drum(int pat, int drum, const uint8_t steps[PL_DSEQ_STEPS])
{
    pl_dseq_pat_drum_t f;
    f.pat = (uint8_t)pat;
    f.drum = (uint8_t)drum;
    memcpy(f.steps, steps, PL_DSEQ_STEPS);
    send(PL_DSEQ_PAT_DRUM, &f, sizeof f);
}

void link_dseq_ctrl(int run, int edit, int cfg_pat, int len, int div, int swing)
{
    uint8_t p[5] = {(uint8_t)run, (uint8_t)edit, (uint8_t)cfg_pat, (uint8_t)len,
                    (uint8_t)((div & 0x0F) | ((swing & 0x03) << 4))};
    send(PL_DSEQ_CTRL, p, sizeof p);
}

void link_dseq_row(int row, const uint8_t cell[PL_DSEQ_CELLS], int rep)
{
    uint8_t p[1 + PL_DSEQ_CELLS + 1];
    p[0] = (uint8_t)row;
    memcpy(p + 1, cell, PL_DSEQ_CELLS);
    p[1 + PL_DSEQ_CELLS] = (uint8_t)rep;
    send(PL_DSEQ_ROW, p, sizeof p);
}

void link_grids_cell(int slot, int part, int step, int lv)
{
    uint8_t p[4] = {(uint8_t)slot, (uint8_t)part, (uint8_t)step, (uint8_t)lv};
    send(PL_GRIDS_CELL, p, sizeof p);
}

void link_wave(int mod, const uint8_t pt[PL_WAVE_POINTS], int used)
{
    pl_wave_frame_t f = {.slot = (uint8_t)mod, .used = (uint8_t)(used ? 1 : 0)};
    memcpy(f.pt, pt, PL_WAVE_POINTS);
    send(PL_WAVE, &f, sizeof f);
}

void link_wt(int cell, const uint8_t pt[PL_WT_POINTS])
{
    pl_wt_frame_t f = {.cell = (uint8_t)cell};
    memcpy(f.pt, pt, PL_WT_POINTS);
    send(PL_WT, &f, sizeof f);
}

void link_grids_pat(int slot, const pl_grids_pat_t *pat)
{
    pl_grids_pat_frame_t fr = {.slot = (uint8_t)slot, .pat = *pat};
    send(PL_GRIDS_PAT, &fr, sizeof fr);
}

void link_poly_size(int leader, int count)
{
    uint8_t buf[2] = {(uint8_t)leader, (uint8_t)count};
    send(PL_POLY_SIZE, buf, sizeof buf);
}

void link_voice_route(int voice, int mode, int target)
{
    uint8_t buf[3];
    if (pl_pack_voice_route(buf, voice, mode, target) == 3) {
        send(PL_VOICE_ROUTE, buf, 3);
    }
}

void link_raw(uint8_t type, const void *payload, size_t len)
{
    send(type, payload, len);
}

void link_proj_ctl(int op)
{
    uint8_t b = (uint8_t)op;
    send(PL_PROJ_CTL, &b, 1);
}

void link_rec_ctl(int cmd)
{
    uint8_t b = (uint8_t)cmd;
    send(PL_REC_CTL, &b, 1);
}


void link_seq_copy(int synth, int pat, int src_page, int dst_page)
{
    uint8_t p[4] = {synth, pat, src_page, dst_page};
    send(PL_SEQ_COPY, p, sizeof p);
}
