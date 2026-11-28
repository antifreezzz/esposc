#include "ota_mode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include "display.h"
#include "ota_web.h"
#include "pl_ota.h"
#include "pl_proto.h"
#include "sys_cfg.h"
#include "ui_priv.h"

#define UART_PORT UART_NUM_1
#define UART_PIN_TX 2
#define UART_PIN_RX 40
#define UART_BAUD 1000000

#define AP_SSID "esposc-ota"
#define AP_PASS "esposc1234"
#define STA_CONNECT_TIMEOUT_MS 12000
#define STA_MAX_RETRY 3

#define BIT_GOT_IP BIT0
#define BIT_STA_FAIL BIT1

#define EXIT_X0 24
#define EXIT_Y0 404
#define EXIT_W 432
#define EXIT_H 58

static const char *TAG = "ota_mode";

enum { REBOOT_NONE = 0, REBOOT_NORMAL = 1, REBOOT_OTA = 2 };

typedef struct {
    lv_obj_t *scr;
    EventGroupHandle_t wifi_ev;
    esp_netif_t *sta_netif;
    esp_netif_t *ap_netif;
    int sta_retry;
    int ap_mode;
    char ip_str[20];
    char net_ssid[36];
    char synth_ver[PL_VER_LEN];
    int have_synth_ver;
    char status[64];
    int status_err;
    int pct;
    uint32_t done_bytes;
    uint32_t total_bytes;
    volatile int busy;
    volatile int reboot_req;
    volatile int64_t reboot_at_us;
} ota_ctx_t;

static ota_ctx_t *s_ctx;
static int s_boot_hold_pct;

static void boot_hold_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text_local = 1;
    l.align = LV_TEXT_ALIGN_CENTER;

    l.font = &bc_22;
    l.color = lv_color_hex(C_ACCENT);
    l.text = "HOLD FOR WIFI OTA";
    lv_area_t ta = {24, 175, 455, 205};
    lv_draw_label(layer, &l, &ta);

    lv_area_t bar = {48, 224, 431, 256};
    f.radius = 10;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, &bar);
    int fw = (431 - 48 - 8) * s_boot_hold_pct / 100;
    if (fw > 0) {
        f.radius = 6;
        f.color = lv_color_hex(C_ACCENT);
        lv_area_t fill = {52, 228, 52 + fw, 252};
        lv_draw_fill(layer, &f, &fill);
    }
    b.radius = 10;
    b.width = 1;
    b.color = lv_color_hex(C_ACCENT);
    lv_draw_border(layer, &b, &bar);

    char sub[24];
    snprintf(sub, sizeof sub, "%d%%", s_boot_hold_pct);
    l.font = &bc_17;
    l.color = lv_color_hex(C_DIM);
    l.text = sub;
    lv_area_t sa = {24, 272, 455, 298};
    lv_draw_label(layer, &l, &sa);
}

int ota_boot_hold_check(void)
{
    int tx = 0, ty = 0;
    if (!display_touch(&tx, &ty)) {
        return 0;
    }

    s_boot_hold_pct = 0;
    lv_obj_t *box = NULL;
    lvgl_port_lock(0);
    lv_obj_t *scr = lv_screen_active();
    box = lv_obj_create(scr);
    lv_obj_set_pos(box, 0, 0);
    lv_obj_set_size(box, UI_W, UI_W);
    lv_obj_set_style_bg_color(box, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(box, boot_hold_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_invalidate(box);
    lvgl_port_unlock();

    int miss = 0;
    int held_ok = 1;
    for (int elapsed = 0; elapsed < 3000; elapsed += 50) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!display_touch(&tx, &ty)) {
            if (++miss >= 2) {
                held_ok = 0;
                break;
            }
        } else {
            miss = 0;
        }
        int pct = ((elapsed + 50) * 100) / 3000;
        if (pct > 100) {
            pct = 100;
        }
        if (pct != s_boot_hold_pct) {
            s_boot_hold_pct = pct;
            lvgl_port_lock(0);
            lv_obj_invalidate(box);
            lvgl_port_unlock();
        }
    }

    lvgl_port_lock(0);
    lv_obj_delete(box);
    lvgl_port_unlock();
    return held_ok;
}

static void ui_set_status(const char *msg, int is_err, int pct, uint32_t done_b, uint32_t total_b)
{
    if (!s_ctx) {
        return;
    }
    lvgl_port_lock(0);
    if (msg) {
        size_t n = strnlen(msg, sizeof s_ctx->status - 1);
        memcpy(s_ctx->status, msg, n);
        s_ctx->status[n] = '\0';
    }
    s_ctx->status_err = is_err;
    s_ctx->pct = pct;
    s_ctx->done_bytes = done_b;
    s_ctx->total_bytes = total_b;
    if (s_ctx->scr) {
        lv_obj_invalidate(s_ctx->scr);
    }
    lvgl_port_unlock();
}

static void ota_screen_draw(lv_event_t *e)
{
    if (!s_ctx) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.text_local = 1;

    // Шапка режима обновления.
    f.radius = 0;
    f.color = lv_color_hex(C_BAR);
    lv_area_t hdr = {0, 0, UI_W - 1, 43};
    lv_draw_fill(layer, &f, &hdr);
    f.color = lv_color_hex(C_TILE_BRD);
    lv_area_t hline = {0, 43, UI_W - 1, 43};
    lv_draw_fill(layer, &f, &hline);

    l.font = &bc_22;
    l.align = LV_TEXT_ALIGN_LEFT;
    l.color = lv_color_hex(C_ACCENT);
    l.text = "WIFI OTA UPDATE";
    lv_area_t hta = {18, 9, 320, 36};
    lv_draw_label(layer, &l, &hta);

    l.font = &bc_15;
    l.align = LV_TEXT_ALIGN_RIGHT;
    l.color = lv_color_hex(s_ctx->ap_mode ? C_WARN : C_OK);
    l.text = s_ctx->ap_mode ? "AP MODE" : "HOME WIFI";
    lv_area_t hba = {320, 13, 462, 34};
    lv_draw_label(layer, &l, &hba);

    // Карточка сети и адреса.
    f.radius = 12;
    f.color = lv_color_hex(C_TILE);
    b.radius = 12;
    b.width = 1;
    b.color = lv_color_hex(C_TILE_BRD);
    lv_area_t net_box = {18, 56, 461, 179};
    lv_draw_fill(layer, &f, &net_box);
    lv_draw_border(layer, &b, &net_box);

    char line[64];
    l.align = LV_TEXT_ALIGN_LEFT;
    l.font = &bc_15;
    l.color = lv_color_hex(C_DIM);
    l.text = s_ctx->ap_mode ? "1. JOIN WIFI AP" : "1. CONNECTED TO WIFI";
    lv_area_t n1 = {32, 66, 446, 84};
    lv_draw_label(layer, &l, &n1);

    l.font = &bc_22;
    l.color = lv_color_hex(C_TEXT);
    if (s_ctx->ap_mode) {
        snprintf(line, sizeof line, "%s   PASS: %s", AP_SSID, AP_PASS);
    } else {
        snprintf(line, sizeof line, "%s", s_ctx->net_ssid);
    }
    l.text = line;
    lv_area_t n2 = {32, 86, 446, 114};
    lv_draw_label(layer, &l, &n2);

    l.font = &bc_15;
    l.color = lv_color_hex(C_DIM);
    l.text = "2. OPEN IN BROWSER OR RUN tools/ota.py";
    lv_area_t n3 = {32, 120, 446, 138};
    lv_draw_label(layer, &l, &n3);

    l.font = &bc_22;
    l.color = lv_color_hex(C_BSP);
    snprintf(line, sizeof line, "http://%s", s_ctx->ip_str[0] ? s_ctx->ip_str : "0.0.0.0");
    l.text = line;
    lv_area_t n4 = {32, 142, 446, 170};
    lv_draw_label(layer, &l, &n4);

    // Карточка версий плат.
    lv_area_t ver_box = {18, 192, 461, 267};
    lv_draw_fill(layer, &f, &ver_box);
    lv_draw_border(layer, &b, &ver_box);

    int slot = sys_ota_slot();
    const char *sname = slot == 0 ? "OTA_0" : slot == 1 ? "OTA_1" : "FACT";
    snprintf(line, sizeof line, "PANEL:  %s  (%s%s)", sys_ota_version(), sname, sys_ota_pending() ? " TEST" : "");
    l.font = &bc_17;
    l.color = lv_color_hex(C_TEXT);
    l.text = line;
    lv_area_t v1 = {32, 204, 446, 228};
    lv_draw_label(layer, &l, &v1);

    if (s_ctx->have_synth_ver) {
        snprintf(line, sizeof line, "SYNTH:  UPDATED (%s)", s_ctx->synth_ver);
        l.color = lv_color_hex(C_OK);
    } else {
        snprintf(line, sizeof line, "SYNTH:  READY ON UART1");
        l.color = lv_color_hex(C_DIM);
    }
    l.text = line;
    lv_area_t v2 = {32, 234, 446, 258};
    lv_draw_label(layer, &l, &v2);

    // Карточка статуса и прогресса.
    lv_area_t st_box = {18, 280, 461, 388};
    lv_draw_fill(layer, &f, &st_box);
    b.color = lv_color_hex(s_ctx->status_err ? C_BAD : s_ctx->busy ? C_ACCENT : C_TILE_BRD);
    lv_draw_border(layer, &b, &st_box);

    l.font = &bc_17;
    l.color = lv_color_hex(s_ctx->status_err ? C_BAD : s_ctx->busy ? C_ACCENT : C_OK);
    l.text = s_ctx->status;
    lv_area_t s1 = {32, 294, 446, 320};
    lv_draw_label(layer, &l, &s1);

    lv_area_t pbar = {32, 328, 446, 352};
    f.radius = 8;
    f.color = lv_color_hex(C_FIELD);
    lv_draw_fill(layer, &f, &pbar);
    int pct = s_ctx->pct < 0 ? 0 : s_ctx->pct > 100 ? 100 : s_ctx->pct;
    int fw = (446 - 32 - 6) * pct / 100;
    if (fw > 0) {
        f.radius = 6;
        f.color = lv_color_hex(s_ctx->status_err ? C_BAD : C_ACCENT);
        lv_area_t pfill = {35, 331, 35 + fw, 349};
        lv_draw_fill(layer, &f, &pfill);
    }
    b.radius = 8;
    b.color = lv_color_hex(C_TILE_BRD);
    lv_draw_border(layer, &b, &pbar);

    if (s_ctx->total_bytes > 0) {
        snprintf(line, sizeof line, "%lu / %lu KB (%d%%)", (unsigned long)(s_ctx->done_bytes / 1024u),
                 (unsigned long)(s_ctx->total_bytes / 1024u), pct);
    } else {
        snprintf(line, sizeof line, "WAITING FOR FIRMWARE...");
    }
    l.font = &bc_15;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.color = lv_color_hex(C_DIM);
    l.text = line;
    lv_area_t s2 = {32, 360, 446, 380};
    lv_draw_label(layer, &l, &s2);

    // Нижняя кнопка выхода.
    lv_area_t eb = {EXIT_X0, EXIT_Y0, EXIT_X0 + EXIT_W - 1, EXIT_Y0 + EXIT_H - 1};
    f.radius = 12;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, &eb);
    b.radius = 12;
    b.width = 1;
    b.color = lv_color_hex(s_ctx->busy ? C_TILE_BRD : C_ACCENT);
    lv_draw_border(layer, &b, &eb);
    l.font = &bc_22;
    l.color = lv_color_hex(s_ctx->busy ? C_MUTED : C_TEXT);
    l.text = "EXIT & REBOOT";
    lv_area_t el = {EXIT_X0 + 8, EXIT_Y0 + 16, EXIT_X0 + EXIT_W - 9, EXIT_Y0 + EXIT_H - 8};
    lv_draw_label(layer, &l, &el);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ota_ctx_t *ctx = (ota_ctx_t *)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (ctx->sta_retry < STA_MAX_RETRY) {
            ctx->sta_retry++;
            esp_wifi_connect();
        } else {
            xEventGroupSetBits(ctx->wifi_ev, BIT_STA_FAIL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(ctx->ip_str, sizeof ctx->ip_str, IPSTR, IP2STR(&ev->ip_info.ip));
        ctx->sta_retry = 0;
        xEventGroupSetBits(ctx->wifi_ev, BIT_GOT_IP);
    }
}

static void start_ap_mode(ota_ctx_t *ctx)
{
    esp_wifi_stop();
    wifi_config_t ap = {0};
    snprintf((char *)ap.ap.ssid, sizeof ap.ap.ssid, "%s", AP_SSID);
    ap.ap.ssid_len = (uint8_t)strlen(AP_SSID);
    snprintf((char *)ap.ap.password, sizeof ap.ap.password, "%s", AP_PASS);
    ap.ap.channel = 1;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());

    esp_netif_ip_info_t ip = {0};
    if (ctx->ap_netif && esp_netif_get_ip_info(ctx->ap_netif, &ip) == ESP_OK) {
        snprintf(ctx->ip_str, sizeof ctx->ip_str, IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(ctx->ip_str, sizeof ctx->ip_str, "192.168.4.1");
    }
    ctx->ap_mode = 1;
    snprintf(ctx->net_ssid, sizeof ctx->net_ssid, "%s", AP_SSID);
}

static void wifi_start(ota_ctx_t *ctx)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ctx->sta_netif = esp_netif_create_default_wifi_sta();
    ctx->ap_netif = esp_netif_create_default_wifi_ap();
    ctx->wifi_ev = xEventGroupCreate();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, ctx));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, ctx));

    const char *ssid = sys_cfg_wifi_ssid();
    const char *pass = sys_cfg_wifi_pass();
    if (sys_cfg_wifi_mode() == SYS_WIFI_AUTO && ssid && ssid[0] != '\0') {
        size_t slen = strnlen(ssid, sizeof ctx->net_ssid - 1);
        memcpy(ctx->net_ssid, ssid, slen);
        ctx->net_ssid[slen] = '\0';
        ui_set_status("CONNECTING TO HOME WIFI...", 0, 0, 0, 0);

        wifi_config_t sta = {0};
        size_t s_n = strnlen(ssid, sizeof sta.sta.ssid - 1);
        memcpy(sta.sta.ssid, ssid, s_n);
        if (pass) {
            size_t p_n = strnlen(pass, sizeof sta.sta.password - 1);
            memcpy(sta.sta.password, pass, p_n);
        }
        sta.sta.threshold.authmode = (pass && pass[0]) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

        ctx->sta_retry = 0;
        xEventGroupClearBits(ctx->wifi_ev, BIT_GOT_IP | BIT_STA_FAIL);
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
        ESP_ERROR_CHECK(esp_wifi_start());

        EventBits_t bits = xEventGroupWaitBits(ctx->wifi_ev, BIT_GOT_IP | BIT_STA_FAIL, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(STA_CONNECT_TIMEOUT_MS));
        if (bits & BIT_GOT_IP) {
            ctx->ap_mode = 0;
            ESP_LOGI(TAG, "connected to %s, IP %s", ctx->net_ssid, ctx->ip_str);
            return;
        }
        ESP_LOGW(TAG, "STA connect failed, falling back to SoftAP");
    }

    start_ap_mode(ctx);
    ESP_LOGI(TAG, "SoftAP %s ready at %s", AP_SSID, ctx->ip_str);
}

static void uart_start(void)
{
    const uart_config_t cfg = {
        .baud_rate = UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT, 4096, 4096, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT, UART_PIN_TX, UART_PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    gpio_pullup_en(UART_PIN_RX);
}

static int wait_uota_reply(pl_ota_rx_t *rx, uint8_t *cmd_out, uint32_t *arg_out, int timeout_ms)
{
    uint8_t buf[64];
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000LL;
    for (;;) {
        uint8_t c = 0;
        uint32_t a = 0;
        const uint8_t *pl = NULL;
        uint16_t len = 0;
        if (pl_ota_rx_next(rx, &c, &a, &pl, &len)) {
            if (c == PL_UOTA_ACK || c == PL_UOTA_NAK) {
                *cmd_out = c;
                *arg_out = a;
                return 1;
            }
        }
        int64_t rem_us = deadline - esp_timer_get_time();
        if (rem_us <= 0) {
            return 0;
        }
        int wait_ms = (int)(rem_us / 1000LL);
        if (wait_ms > 20) {
            wait_ms = 20;
        } else if (wait_ms < 1) {
            wait_ms = 1;
        }
        int n = uart_read_bytes(UART_PORT, buf, sizeof buf, pdMS_TO_TICKS(wait_ms));
        for (int i = 0; i < n; i++) {
            if (pl_ota_rx_feed(rx, buf[i], &c, &a, &pl, &len)) {
                if (c == PL_UOTA_ACK || c == PL_UOTA_NAK) {
                    *cmd_out = c;
                    *arg_out = a;
                    return 1;
                }
            }
        }
    }
}

static int uota_cmd(pl_ota_rx_t *rx, uint8_t *tx, uint8_t cmd, uint32_t arg, const uint8_t *pl, uint16_t len,
                    int timeout_ms, uint8_t *rep_cmd, uint32_t *rep_arg)
{
    size_t fn = pl_ota_encode(cmd, arg, pl, len, tx, PL_UOTA_FRAME_MAX);
    if (fn == 0) {
        return 0;
    }
    pl_ota_rx_init(rx);
    uart_flush_input(UART_PORT);
    uart_write_bytes(UART_PORT, tx, fn);
    return wait_uota_reply(rx, rep_cmd, rep_arg, timeout_ms);
}

static void send_enter_ota(void)
{
    uint8_t f[PL_FRAME_MAX];
    size_t n = pl_encode(PL_OTA_ENTER, PL_OTA_MAGIC_BYTES, PL_OTA_MAGIC_LEN, f);
    uart_write_bytes(UART_PORT, f, n);
}

static int synth_uart_flash(const uint8_t *img, uint32_t total, char *err_buf, size_t err_cap)
{
    pl_ota_rx_t *rx = calloc(1, sizeof *rx);
    uint8_t *tx = malloc(PL_UOTA_FRAME_MAX);
    if (!rx || !tx) {
        free(rx);
        free(tx);
        snprintf(err_buf, err_cap, "Out of memory for UART buffers");
        return 0;
    }

    uint8_t rc = 0;
    uint32_t ra = 0;
    uint32_t max_part = 0;

    // Если синт ещё не в режиме OTA, пробуем разбудить его обычным кадром PL_OTA_ENTER.
    if (!uota_cmd(rx, tx, PL_UOTA_PING, 0, NULL, 0, 250, &rc, &ra) || rc != PL_UOTA_ACK) {
        ui_set_status("ENTERING SYNTH OTA MODE...", 0, 0, 0, total);
        send_enter_ota();
        int64_t start = esp_timer_get_time();
        int resent = 0;
        int ok = 0;
        while (esp_timer_get_time() - start < 4000000LL) {
            vTaskDelay(pdMS_TO_TICKS(150));
            if (!resent && esp_timer_get_time() - start > 1500000LL) {
                send_enter_ota();
                resent = 1;
            }
            if (uota_cmd(rx, tx, PL_UOTA_PING, 0, NULL, 0, 150, &rc, &ra) && rc == PL_UOTA_ACK) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            free(rx);
            free(tx);
            snprintf(err_buf, err_cap, "Synth did not enter UART-OTA mode");
            return 0;
        }
    }
    max_part = ra;
    if (total > max_part) {
        free(rx);
        free(tx);
        snprintf(err_buf, err_cap, "Synth image too large (%lu > %lu)", (unsigned long)total, (unsigned long)max_part);
        return 0;
    }

    int begun = 0;
    for (int t = 0; t < 3; t++) {
        if (uota_cmd(rx, tx, PL_UOTA_BEGIN, total, NULL, 0, 2000, &rc, &ra) && rc == PL_UOTA_ACK) {
            begun = 1;
            break;
        }
    }
    if (!begun) {
        free(rx);
        free(tx);
        snprintf(err_buf, err_cap, "Synth OTA begin failed (err %lu)", (unsigned long)ra);
        return 0;
    }

    ui_set_status("FLASHING SYNTH...", 0, 0, 0, total);
    uint32_t off = 0;
    uint32_t img_crc = 0;
    int last_pct = -1;
    while (off < total) {
        uint16_t chunk = (uint16_t)((total - off > PL_UOTA_CHUNK) ? PL_UOTA_CHUNK : (total - off));
        int ok = 0;
        for (int tries = 0; tries < 5; tries++) {
            if (uota_cmd(rx, tx, PL_UOTA_DATA, off, img + off, chunk, 2000, &rc, &ra)) {
                if (rc == PL_UOTA_ACK && ra >= off + chunk) {
                    ok = 1;
                    break;
                }
                if (rc == PL_UOTA_NAK && (ra == PL_UOTA_ERR_VERIFY || ra == PL_UOTA_ERR_SIZE || ra == PL_UOTA_ERR_FLASH)) {
                    break;
                }
            }
        }
        if (!ok) {
            uota_cmd(rx, tx, PL_UOTA_ABORT, 0, NULL, 0, 200, &rc, &ra);
            free(rx);
            free(tx);
            snprintf(err_buf, err_cap, "Synth write failed at %lu (err %lu)", (unsigned long)off, (unsigned long)ra);
            return 0;
        }
        img_crc = pl_ota_crc32(img_crc, img + off, chunk);
        off += chunk;
        int pct = (int)((uint64_t)off * 100u / total);
        if (pct - last_pct >= 5 || off == total) {
            last_pct = pct;
            char st[48];
            snprintf(st, sizeof st, "FLASHING SYNTH  %d%%", pct);
            ui_set_status(st, 0, pct, off, total);
        }
    }

    int ended = 0;
    for (int t = 0; t < 2; t++) {
        if (uota_cmd(rx, tx, PL_UOTA_END, img_crc, NULL, 0, 5000, &rc, &ra) && rc == PL_UOTA_ACK) {
            ended = 1;
            break;
        }
    }
    free(rx);
    free(tx);
    if (!ended) {
        snprintf(err_buf, err_cap, "Synth verify failed (err %lu)", (unsigned long)ra);
        return 0;
    }
    return 1;
}

static void json_escape(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) {
        return;
    }
    size_t j = 0;
    for (size_t i = 0; src && src[i] != '\0' && j + 2 < cap; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[j++] = '\\';
            dst[j++] = (char)c;
        } else if (c >= 0x20u) {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

static void send_json(httpd_req_t *req, const char *status, const char *body)
{
    if (status) {
        httpd_resp_set_status(req, status);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, body);
}

static esp_err_t handle_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, OTA_WEB_HTML, sizeof OTA_WEB_HTML - 1);
}

static esp_err_t handle_info(httpd_req_t *req)
{
    char esc_ssid[72];
    json_escape(sys_cfg_wifi_ssid(), esc_ssid, sizeof esc_ssid);
    int slot = sys_ota_slot();
    const char *sname = slot == 0 ? "OTA_0" : slot == 1 ? "OTA_1" : "FACT";
    char buf[320];
    snprintf(buf, sizeof buf,
             "{\"panel_ver\":\"%s\",\"panel_slot\":\"%s\",\"panel_pending\":%d,\"wifi_mode\":%d,"
             "\"wifi_ssid\":\"%s\",\"ip\":\"%s\",\"ap_mode\":%d,\"busy\":%d}",
             sys_ota_version(), sname, sys_ota_pending(), sys_cfg_wifi_mode(), esc_ssid, s_ctx->ip_str,
             s_ctx->ap_mode, s_ctx->busy);
    send_json(req, NULL, buf);
    return ESP_OK;
}

static esp_err_t handle_scan(httpd_req_t *req)
{
    if (s_ctx->busy) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) {
        send_json(req, "500 Internal Server Error", "[]");
        return ESP_OK;
    }
    uint16_t cnt = 0;
    esp_wifi_scan_get_ap_num(&cnt);
    if (cnt == 0) {
        send_json(req, NULL, "[]");
        return ESP_OK;
    }
    uint16_t cap = cnt > 32 ? 32 : cnt;
    wifi_ap_record_t *recs = calloc(cap, sizeof *recs);
    if (!recs) {
        send_json(req, "500 Internal Server Error", "[]");
        return ESP_OK;
    }
    esp_wifi_scan_get_ap_records(&cap, recs);

    char *out = malloc(2048);
    if (!out) {
        free(recs);
        send_json(req, "500 Internal Server Error", "[]");
        return ESP_OK;
    }
    size_t pos = 0;
    out[pos++] = '[';
    int emitted = 0;
    for (int i = 0; i < cap && emitted < 16 && pos + 128 < 2048; i++) {
        if (recs[i].ssid[0] == '\0') {
            continue;
        }
        int dup = 0;
        for (int j = 0; j < i; j++) {
            if (strcmp((const char *)recs[i].ssid, (const char *)recs[j].ssid) == 0) {
                dup = 1;
                break;
            }
        }
        if (dup) {
            continue;
        }
        char esc[72];
        json_escape((const char *)recs[i].ssid, esc, sizeof esc);
        pos += (size_t)snprintf(out + pos, 2048 - pos, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"auth\":%d}",
                                emitted ? "," : "", esc, recs[i].rssi, recs[i].authmode != WIFI_AUTH_OPEN);
        emitted++;
    }
    out[pos++] = ']';
    out[pos] = '\0';
    send_json(req, NULL, out);
    free(out);
    free(recs);
    return ESP_OK;
}

static int recv_body_small(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len <= 0 || (size_t)req->content_len >= cap) {
        return -1;
    }
    size_t got = 0;
    int timeouts = 0;
    while (got < (size_t)req->content_len) {
        int r = httpd_req_recv(req, buf + got, (size_t)req->content_len - got);
        if (r > 0) {
            got += (size_t)r;
            timeouts = 0;
        } else if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 10) {
            continue;
        } else {
            return -1;
        }
    }
    buf[got] = '\0';
    return (int)got;
}

static esp_err_t handle_wifi_save(httpd_req_t *req)
{
    if (s_ctx->busy) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    char body[512];
    int blen = recv_body_small(req, body, sizeof body);
    if (blen < 0) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid body\"}");
        return ESP_OK;
    }
    char ssid[33];
    char pass[65];
    int has_ssid = 0, has_pass = 0;
    int mode = sys_cfg_wifi_mode();
    int apply = 0;
    ssid[0] = '\0';
    pass[0] = '\0';

    const char *cur = body;
    const char *end = body + blen;
    while (cur < end) {
        const char *amp = memchr(cur, '&', (size_t)(end - cur));
        size_t plen = amp ? (size_t)(amp - cur) : (size_t)(end - cur);
        const char *eq = memchr(cur, '=', plen);
        if (eq) {
            size_t klen = (size_t)(eq - cur);
            const char *v = eq + 1;
            size_t vlen = plen - klen - 1;
            if (klen == 4 && memcmp(cur, "ssid", 4) == 0) {
                pl_ota_url_decode(v, vlen, ssid, sizeof ssid);
                has_ssid = 1;
            } else if (klen == 4 && memcmp(cur, "pass", 4) == 0) {
                pl_ota_url_decode(v, vlen, pass, sizeof pass);
                has_pass = 1;
            } else if (klen == 4 && memcmp(cur, "mode", 4) == 0) {
                char mb[8];
                pl_ota_url_decode(v, vlen, mb, sizeof mb);
                mode = (mb[0] == '1') ? SYS_WIFI_AP : SYS_WIFI_AUTO;
            } else if (klen == 5 && memcmp(cur, "apply", 5) == 0) {
                char ab[8];
                pl_ota_url_decode(v, vlen, ab, sizeof ab);
                apply = (ab[0] == '1');
            }
        }
        if (!amp) {
            break;
        }
        cur = amp + 1;
    }

    const char *use_ssid = has_ssid ? ssid : sys_cfg_wifi_ssid();
    const char *use_pass = (has_pass && pass[0] != '\0') ? pass : (use_ssid[0] ? sys_cfg_wifi_pass() : "");
    sys_cfg_set_wifi(use_ssid, use_pass, mode);
    send_json(req, NULL, "{\"ok\":true}");
    if (apply) {
        s_ctx->reboot_at_us = esp_timer_get_time() + 400000LL;
        s_ctx->reboot_req = REBOOT_OTA;
    }
    return ESP_OK;
}

static int recv_chunk(httpd_req_t *req, uint8_t *dst, size_t need)
{
    size_t got = 0;
    int timeouts = 0;
    while (got < need) {
        int r = httpd_req_recv(req, (char *)(dst + got), need - got);
        if (r > 0) {
            got += (size_t)r;
            timeouts = 0;
        } else if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 15) {
            continue;
        } else {
            return -1;
        }
    }
    return (int)got;
}

static esp_err_t handle_ota_panel(httpd_req_t *req)
{
    if (s_ctx->busy) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) {
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"No OTA partition\"}");
        return ESP_OK;
    }
    if (req->content_len <= 288 || (size_t)req->content_len > part->size) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid panel image size\"}");
        return ESP_OK;
    }

    uint8_t *buf = malloc(4096);
    if (!buf) {
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Out of memory\"}");
        return ESP_OK;
    }

    s_ctx->busy = 1;
    uint32_t total = (uint32_t)req->content_len;
    ui_set_status("RECEIVING PANEL...", 0, 0, 0, total);

    size_t first = total < 4096u ? total : 4096u;
    if (recv_chunk(req, buf, first) < 0) {
        free(buf);
        s_ctx->busy = 0;
        ui_set_status("PANEL RECEIVE FAILED", 1, 0, 0, 0);
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Receive failed\"}");
        return ESP_OK;
    }

    char ver[PL_VER_LEN];
    char proj[32];
    if (!pl_ota_check_image(buf, first, "esposc_panel", ver, proj)) {
        free(buf);
        s_ctx->busy = 0;
        ui_set_status("WRONG PANEL IMAGE", 1, 0, 0, 0);
        char eb[128];
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"Wrong image: expected esposc_panel, got %s\"}",
                 proj[0] ? proj : "invalid");
        send_json(req, "400 Bad Request", eb);
        return ESP_OK;
    }

    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) {
        free(buf);
        s_ctx->busy = 0;
        ui_set_status("PANEL OTA BEGIN FAILED", 1, 0, 0, 0);
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"esp_ota_begin failed\"}");
        return ESP_OK;
    }

    uint32_t done = 0;
    int last_pct = -1;
    if (esp_ota_write(handle, buf, first) != ESP_OK) {
        esp_ota_abort(handle);
        free(buf);
        s_ctx->busy = 0;
        ui_set_status("PANEL FLASH WRITE FAILED", 1, 0, 0, 0);
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"esp_ota_write failed\"}");
        return ESP_OK;
    }
    done += (uint32_t)first;

    while (done < total) {
        size_t need = (total - done > 4096u) ? 4096u : (total - done);
        if (recv_chunk(req, buf, need) < 0 || esp_ota_write(handle, buf, need) != ESP_OK) {
            esp_ota_abort(handle);
            free(buf);
            s_ctx->busy = 0;
            ui_set_status("PANEL FLASH FAILED", 1, 0, done, total);
            send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Write interrupted\"}");
            return ESP_OK;
        }
        done += (uint32_t)need;
        int pct = (int)((uint64_t)done * 100u / total);
        if (pct - last_pct >= 5 || done == total) {
            last_pct = pct;
            char st[48];
            snprintf(st, sizeof st, "FLASHING PANEL  %d%%", pct);
            ui_set_status(st, 0, pct, done, total);
        }
    }
    free(buf);

    if (esp_ota_end(handle) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) {
        s_ctx->busy = 0;
        ui_set_status("PANEL VERIFY FAILED", 1, 0, 0, 0);
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Image verification failed\"}");
        return ESP_OK;
    }

    ui_set_status("PANEL UPDATED! REBOOTING...", 0, 100, total, total);
    s_ctx->busy = 0;
    char ok[96];
    snprintf(ok, sizeof ok, "{\"ok\":true,\"ver\":\"%s\",\"rebooting\":true}", ver);
    send_json(req, NULL, ok);
    s_ctx->reboot_at_us = esp_timer_get_time() + 500000LL;
    s_ctx->reboot_req = REBOOT_NORMAL;
    return ESP_OK;
}

static esp_err_t handle_ota_synth(httpd_req_t *req)
{
    if (s_ctx->busy) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    if (req->content_len <= 288 || req->content_len > 1048576) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid synth image size\"}");
        return ESP_OK;
    }

    uint32_t total = (uint32_t)req->content_len;
    uint8_t *img = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!img) {
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"PSRAM alloc failed\"}");
        return ESP_OK;
    }

    s_ctx->busy = 1;
    ui_set_status("RECEIVING SYNTH...", 0, 0, 0, total);
    uint32_t done = 0;
    int last_pct = -1;
    while (done < total) {
        size_t need = (total - done > 4096u) ? 4096u : (total - done);
        if (recv_chunk(req, img + done, need) < 0) {
            heap_caps_free(img);
            s_ctx->busy = 0;
            ui_set_status("SYNTH RECEIVE FAILED", 1, 0, 0, 0);
            send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Receive failed\"}");
            return ESP_OK;
        }
        done += (uint32_t)need;
        int pct = (int)((uint64_t)done * 100u / total);
        if (pct - last_pct >= 5 || done == total) {
            last_pct = pct;
            char st[48];
            snprintf(st, sizeof st, "RECEIVING SYNTH  %d%%", pct);
            ui_set_status(st, 0, pct, done, total);
        }
    }

    char ver[PL_VER_LEN];
    char proj[32];
    if (!pl_ota_check_image(img, total, "esposc", ver, proj)) {
        heap_caps_free(img);
        s_ctx->busy = 0;
        ui_set_status("WRONG SYNTH IMAGE", 1, 0, 0, 0);
        char eb[128];
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"Wrong image: expected esposc, got %s\"}",
                 proj[0] ? proj : "invalid");
        send_json(req, "400 Bad Request", eb);
        return ESP_OK;
    }

    char err_msg[96];
    int ok = synth_uart_flash(img, total, err_msg, sizeof err_msg);
    heap_caps_free(img);
    if (!ok) {
        s_ctx->busy = 0;
        ui_set_status(err_msg, 1, 0, 0, 0);
        char eb[160];
        char esc[112];
        json_escape(err_msg, esc, sizeof esc);
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"%s\"}", esc);
        send_json(req, "502 Bad Gateway", eb);
        return ESP_OK;
    }

    size_t vn = strnlen(ver, sizeof s_ctx->synth_ver - 1);
    memcpy(s_ctx->synth_ver, ver, vn);
    s_ctx->synth_ver[vn] = '\0';
    s_ctx->have_synth_ver = 1;
    s_ctx->busy = 0;
    ui_set_status("SYNTH UPDATED! READY.", 0, 100, total, total);
    char ok_json[96];
    snprintf(ok_json, sizeof ok_json, "{\"ok\":true,\"ver\":\"%s\"}", ver);
    send_json(req, NULL, ok_json);
    return ESP_OK;
}

static esp_err_t handle_reboot(httpd_req_t *req)
{
    if (s_ctx->busy) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    send_json(req, NULL, "{\"ok\":true}");
    s_ctx->reboot_at_us = esp_timer_get_time() + 300000LL;
    s_ctx->reboot_req = REBOOT_NORMAL;
    return ESP_OK;
}

static void http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 10;
    cfg.recv_wait_timeout = 30;
    cfg.send_wait_timeout = 60;
    cfg.lru_purge_enable = true;

    httpd_handle_t srv = NULL;
    ESP_ERROR_CHECK(httpd_start(&srv, &cfg));

    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = handle_root},
        {.uri = "/api/info", .method = HTTP_GET, .handler = handle_info},
        {.uri = "/api/scan", .method = HTTP_GET, .handler = handle_scan},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = handle_wifi_save},
        {.uri = "/ota/panel", .method = HTTP_POST, .handler = handle_ota_panel},
        {.uri = "/ota/synth", .method = HTTP_POST, .handler = handle_ota_synth},
        {.uri = "/api/reboot", .method = HTTP_POST, .handler = handle_reboot},
    };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(srv, &routes[i]));
    }
}

void ota_mode_run(void)
{
    s_ctx = calloc(1, sizeof *s_ctx);
    ESP_ERROR_CHECK(s_ctx ? ESP_OK : ESP_ERR_NO_MEM);
    snprintf(s_ctx->status, sizeof s_ctx->status, "STARTING WIFI...");

    lvgl_port_lock(0);
    s_ctx->scr = lv_screen_active();
    lv_obj_set_style_bg_color(s_ctx->scr, lv_color_hex(C_BG), 0);
    lv_obj_set_scrollable(s_ctx->scr, false);
    lv_obj_add_event_cb(s_ctx->scr, ota_screen_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_invalidate(s_ctx->scr);
    lvgl_port_unlock();

    uart_start();
    wifi_start(s_ctx);
    http_start();
    ui_set_status("READY FOR UPDATE", 0, 0, 0, 0);

    int was_down = 0, x0 = 0, y0 = 0, lx = 0, ly = 0;
    for (;;) {
        if (s_ctx->reboot_req != REBOOT_NONE && esp_timer_get_time() >= s_ctx->reboot_at_us) {
            if (s_ctx->reboot_req == REBOOT_OTA) {
                sys_ota_set_flag();
            } else {
                sys_ota_clear_flag();
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_restart();
        }
        int tx = 0, ty = 0;
        int down = display_touch(&tx, &ty);
        if (down) {
            if (!was_down) {
                x0 = tx;
                y0 = ty;
            }
            lx = tx;
            ly = ty;
        } else if (was_down && !s_ctx->busy) {
            int in0 = x0 >= EXIT_X0 && x0 < EXIT_X0 + EXIT_W && y0 >= EXIT_Y0 && y0 < EXIT_Y0 + EXIT_H;
            int in1 = lx >= EXIT_X0 && lx < EXIT_X0 + EXIT_W && ly >= EXIT_Y0 && ly < EXIT_Y0 + EXIT_H;
            if (in0 && in1) {
                sys_ota_clear_flag();
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            }
        }
        was_down = down;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
