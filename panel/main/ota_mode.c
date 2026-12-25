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
#include "link.h"
#include "netlog.h"
#include "ota_web.h"
#include "pl_bootmode.h"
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
// 20 = 5 dBm вместо 20 dBm: панель стоит рядом с роутером, а пик тока на общей 5 В шине
// уводит ее в brownout. Для OTA и логов на паре метров мощности хватает с запасом.
#define WIFI_TX_QDBM 20
#define STA_MAX_RETRY 3

#define BIT_GOT_IP BIT0
#define BIT_STA_FAIL BIT1

#define BTN_Y0 404
#define BTN_H 58
#define BTN_FULL_X0 24
#define BTN_FULL_W 432
#define BTN_SPLIT_W 212
#define BTN_GAP 8
#define BTN_SPLIT_X0 (BTN_FULL_X0 + BTN_SPLIT_W + BTN_GAP)

#define UPLOAD_RESTART_BYTES 65536u
#define STALL_DEADLINE_US 20000000LL
#define BOOT_HOLD_US 3000000LL
#define EXIT_HOLD_US 3000000LL

static const char *TAG = "ota_mode";

enum { REBOOT_NONE = 0, REBOOT_NORMAL = 1, REBOOT_OTA = 2, REBOOT_ROLLBACK = 3 };

typedef struct {
    lv_obj_t *scr;
    EventGroupHandle_t wifi_ev;
    esp_netif_t *sta_netif;
    esp_netif_t *ap_netif;
    volatile int want_sta;
    int sta_retry;
    int ap_mode;
    int panel_pending;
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
    int agent; // мост для агента: синт играет, панель отдает WiFi OTA и логи
} ota_ctx_t;

static ota_ctx_t *s_ctx;
static int s_boot_hold_pct;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static pl_model_t *s_link_model;
static volatile int s_link_paused;

static void ctx_ui_lock(void)
{
    lvgl_port_lock(0);
}

static void ctx_ui_unlock(void)
{
    if (s_ctx && s_ctx->scr) {
        lv_obj_invalidate(s_ctx->scr);
    }
    lvgl_port_unlock();
}

static void ctx_set_ip(const char *ip)
{
    if (!s_ctx) {
        return;
    }
    ctx_ui_lock();
    size_t n = strnlen(ip, sizeof s_ctx->ip_str - 1);
    memcpy(s_ctx->ip_str, ip, n);
    s_ctx->ip_str[n] = '\0';
    ctx_ui_unlock();
}

static void ctx_set_network(const char *ip, const char *ssid, int ap_mode)
{
    if (!s_ctx) {
        return;
    }
    ctx_ui_lock();
    if (ip) {
        size_t n = strnlen(ip, sizeof s_ctx->ip_str - 1);
        memcpy(s_ctx->ip_str, ip, n);
        s_ctx->ip_str[n] = '\0';
    }
    if (ssid) {
        size_t n = strnlen(ssid, sizeof s_ctx->net_ssid - 1);
        memcpy(s_ctx->net_ssid, ssid, n);
        s_ctx->net_ssid[n] = '\0';
    }
    s_ctx->ap_mode = ap_mode;
    ctx_ui_unlock();
}

static void ctx_set_synth_ver(const char *ver)
{
    if (!s_ctx) {
        return;
    }
    ctx_ui_lock();
    size_t n = strnlen(ver, sizeof s_ctx->synth_ver - 1);
    memcpy(s_ctx->synth_ver, ver, n);
    s_ctx->synth_ver[n] = '\0';
    s_ctx->have_synth_ver = 1;
    ctx_ui_unlock();
}

static int ctx_busy_acquire(void)
{
    int ok = 0;
    portENTER_CRITICAL(&s_lock);
    if (!s_ctx->busy) {
        s_ctx->busy = 1;
        ok = 1;
    }
    portEXIT_CRITICAL(&s_lock);
    return ok;
}

static void ctx_busy_release(void)
{
    portENTER_CRITICAL(&s_lock);
    s_ctx->busy = 0;
    portEXIT_CRITICAL(&s_lock);
}

static void ctx_schedule_reboot(int code, int64_t delay_us)
{
    portENTER_CRITICAL(&s_lock);
    s_ctx->reboot_at_us = esp_timer_get_time() + delay_us;
    s_ctx->reboot_req = code;
    portEXIT_CRITICAL(&s_lock);
}

static void btn_areas(int *rb_x0, int *rb_w, int *ex_x0, int *ex_w)
{
    if (s_ctx && s_ctx->panel_pending) {
        *rb_x0 = BTN_FULL_X0;
        *rb_w = BTN_SPLIT_W;
        *ex_x0 = BTN_SPLIT_X0;
        *ex_w = BTN_SPLIT_W;
    } else {
        *rb_x0 = BTN_FULL_X0;
        *rb_w = 0;
        *ex_x0 = BTN_FULL_X0;
        *ex_w = BTN_FULL_W;
    }
}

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
    lv_obj_set_scrollable(box, false);
    lv_obj_add_event_cb(box, boot_hold_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_invalidate(box);
    lvgl_port_unlock();

    int miss = 0;
    int held_ok = 1;
    int last_pct = -1;
    int64_t start = esp_timer_get_time();
    for (;;) {
        int64_t elapsed = esp_timer_get_time() - start;
        int pct = (int)(elapsed * 100 / BOOT_HOLD_US);
        if (pct > 100) {
            pct = 100;
        }
        if (pct != last_pct) {
            last_pct = pct;
            lvgl_port_lock(0);
            s_boot_hold_pct = pct;
            lv_obj_invalidate(box);
            lvgl_port_unlock();
        }
        if (elapsed >= BOOT_HOLD_US) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!display_touch(&tx, &ty)) {
            if (++miss >= 2) {
                held_ok = 0;
                break;
            }
        } else {
            miss = 0;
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
    l.text = s_ctx->agent ? "AGENT BRIDGE" : "WIFI OTA UPDATE";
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
    if (s_ctx->agent) {
        l.text = "2. LOGS: TCP 3333, HTTP FOR FLASH";
    }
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
    snprintf(line, sizeof line, "PANEL:  %s  (%s%s)", sys_ota_version(), sname,
             s_ctx->panel_pending ? " TEST" : "");
    l.font = &bc_17;
    l.color = lv_color_hex(C_TEXT);
    l.text = line;
    lv_area_t v1 = {32, 204, 446, 228};
    lv_draw_label(layer, &l, &v1);

    if (s_ctx->have_synth_ver) {
        snprintf(line, sizeof line, "SYNTH:  UPDATED (%s)", s_ctx->synth_ver);
        l.color = lv_color_hex(C_OK);
    } else if (s_ctx->agent && s_link_model) {
        int linked = pl_model_linked(s_link_model, (uint32_t)(esp_timer_get_time() / 1000));
        snprintf(line, sizeof line, "SYNTH:  %s", linked ? "LINKED, LOGS ON" : "WAITING...");
        l.color = lv_color_hex(linked ? C_OK : C_DIM);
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
    } else if (s_ctx->agent) {
        snprintf(line, sizeof line, "TCP LOGS ON PORT 3333");
    } else {
        snprintf(line, sizeof line, "WAITING FOR FIRMWARE...");
    }
    l.font = &bc_15;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.color = lv_color_hex(C_DIM);
    l.text = line;
    lv_area_t s2 = {32, 360, 446, 380};
    lv_draw_label(layer, &l, &s2);

    // Нижняя кнопка выхода и, при не подтверждённой прошивке, кнопка отката.
    int rb_x0, rb_w, ex_x0, ex_w;
    btn_areas(&rb_x0, &rb_w, &ex_x0, &ex_w);

    if (rb_w > 0) {
        lv_area_t rb = {rb_x0, BTN_Y0, rb_x0 + rb_w - 1, BTN_Y0 + BTN_H - 1};
        f.radius = 12;
        f.color = lv_color_hex(C_TILE);
        lv_draw_fill(layer, &f, &rb);
        b.radius = 12;
        b.width = 1;
        b.color = lv_color_hex(s_ctx->busy ? C_TILE_BRD : C_BAD);
        lv_draw_border(layer, &b, &rb);
        l.font = &bc_22;
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(s_ctx->busy ? C_MUTED : C_BAD);
        l.text = "ROLLBACK";
        lv_area_t rl = {rb_x0 + 4, BTN_Y0 + 16, rb_x0 + rb_w - 5, BTN_Y0 + BTN_H - 8};
        lv_draw_label(layer, &l, &rl);
    }

    lv_area_t eb = {ex_x0, BTN_Y0, ex_x0 + ex_w - 1, BTN_Y0 + BTN_H - 1};
    f.radius = 12;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, &eb);
    b.radius = 12;
    b.width = 1;
    b.color = lv_color_hex(s_ctx->busy ? C_TILE_BRD : C_ACCENT);
    lv_draw_border(layer, &b, &eb);
    l.font = rb_w > 0 ? &bc_17 : &bc_22;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.color = lv_color_hex(s_ctx->busy ? C_MUTED : C_TEXT);
    l.text = "EXIT & REBOOT";
    lv_area_t el = {ex_x0 + 4, BTN_Y0 + (rb_w > 0 ? 20 : 16), ex_x0 + ex_w - 5, BTN_Y0 + BTN_H - 8};
    lv_draw_label(layer, &l, &el);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    ota_ctx_t *ctx = (ota_ctx_t *)arg;
    if (!ctx->want_sta) {
        return;
    }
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
        char ip[20];
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&ev->ip_info.ip));
        ctx_set_ip(ip);
        ctx->sta_retry = 0;
        xEventGroupSetBits(ctx->wifi_ev, BIT_GOT_IP);
    }
}

static void start_ap_mode(ota_ctx_t *ctx)
{
    ctx->want_sta = 0;
    esp_wifi_stop();
    wifi_config_t empty = {0};
    esp_wifi_set_config(WIFI_IF_STA, &empty);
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
    esp_err_t txp = esp_wifi_set_max_tx_power(WIFI_TX_QDBM);
    if (txp != ESP_OK) {
        ESP_LOGW(TAG, "max tx power: %s", esp_err_to_name(txp));
    }
    esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20);

    esp_netif_ip_info_t ip = {0};
    char ip_buf[20];
    if (ctx->ap_netif && esp_netif_get_ip_info(ctx->ap_netif, &ip) == ESP_OK) {
        snprintf(ip_buf, sizeof ip_buf, IPSTR, IP2STR(&ip.ip));
    } else {
        snprintf(ip_buf, sizeof ip_buf, "192.168.4.1");
    }
    ctx_set_network(ip_buf, AP_SSID, 1);
}

static void wifi_start(ota_ctx_t *ctx)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ctx->sta_netif = esp_netif_create_default_wifi_sta();
    ctx->ap_netif = esp_netif_create_default_wifi_ap();
    ctx->wifi_ev = xEventGroupCreate();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    init_cfg.tx_buf_type = 1;
    init_cfg.static_tx_buf_num = 0;
    init_cfg.dynamic_tx_buf_num = 16;
    ESP_LOGI(TAG, "before wifi_init: internal free=%u largest=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, ctx));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, ctx));

    const char *ssid = sys_cfg_wifi_ssid();
    const char *pass = sys_cfg_wifi_pass();
    if (sys_cfg_wifi_mode() == SYS_WIFI_AUTO && ssid && ssid[0] != '\0') {
        ctx_set_network(NULL, ssid, 0);
        ui_set_status("CONNECTING TO HOME WIFI...", 0, 0, 0, 0);

        wifi_config_t sta = {0};
        size_t s_n = strnlen(ssid, sizeof sta.sta.ssid - 1);
        memcpy(sta.sta.ssid, ssid, s_n);
        if (pass && pass[0]) {
            size_t p_n = strnlen(pass, sizeof sta.sta.password - 1);
            memcpy(sta.sta.password, pass, p_n);
        }
        sta.sta.threshold.authmode = (pass && pass[0]) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

        ctx->sta_retry = 0;
        ctx->want_sta = 1;
        xEventGroupClearBits(ctx->wifi_ev, BIT_GOT_IP | BIT_STA_FAIL);
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
        ESP_ERROR_CHECK(esp_wifi_start());
        // 5 dBm вместо 20 и 20 МГц: панель рядом с роутером, пик по питанию заметно ниже.
        esp_err_t txp = esp_wifi_set_max_tx_power(WIFI_TX_QDBM);
        if (txp != ESP_OK) {
            ESP_LOGW(TAG, "max tx power: %s", esp_err_to_name(txp));
        }
        esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20);

        EventBits_t bits = xEventGroupWaitBits(ctx->wifi_ev, BIT_GOT_IP | BIT_STA_FAIL, pdFALSE, pdFALSE,
                                               pdMS_TO_TICKS(STA_CONNECT_TIMEOUT_MS));
        if (bits & BIT_GOT_IP) {
            ctx_set_network(NULL, NULL, 0);
            ESP_LOGI(TAG, "connected to %s, IP %s", ctx->net_ssid, ctx->ip_str);
            return;
        }
        ctx->want_sta = 0;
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
        rc = 0;
        ra = 0;
        while (esp_timer_get_time() - start < 4000000LL) {
            vTaskDelay(pdMS_TO_TICKS(150));
            if (!resent && esp_timer_get_time() - start > 1500000LL) {
                send_enter_ota();
                resent = 1;
            }
            rc = 0;
            ra = 0;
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
    rc = 0;
    ra = 0;
    for (int t = 0; t < 3; t++) {
        rc = 0;
        ra = 0;
        if (uota_cmd(rx, tx, PL_UOTA_BEGIN, total, NULL, 0, 2000, &rc, &ra) && rc == PL_UOTA_ACK) {
            begun = 1;
            break;
        }
    }
    if (!begun) {
        free(rx);
        free(tx);
        if (rc == 0) {
            snprintf(err_buf, err_cap, "Synth OTA begin timeout");
        } else {
            snprintf(err_buf, err_cap, "Synth OTA begin failed (err %lu)", (unsigned long)ra);
        }
        return 0;
    }

    ui_set_status("FLASHING SYNTH...", 0, 0, 0, total);
    uint32_t off = 0;
    uint32_t img_crc = 0;
    int last_pct = -1;
    while (off < total) {
        uint16_t chunk = (uint16_t)((total - off > PL_UOTA_CHUNK) ? PL_UOTA_CHUNK : (total - off));
        int ok = 0;
        rc = 0;
        ra = 0;
        for (int tries = 0; tries < 5; tries++) {
            rc = 0;
            ra = 0;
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
            uint8_t err_cmd = rc;
            uint32_t err_arg = ra;
            uota_cmd(rx, tx, PL_UOTA_ABORT, 0, NULL, 0, 200, &rc, &ra);
            free(rx);
            free(tx);
            if (err_cmd == 0) {
                snprintf(err_buf, err_cap, "Synth write timeout at %lu", (unsigned long)off);
            } else {
                snprintf(err_buf, err_cap, "Synth write failed at %lu (err %lu)", (unsigned long)off,
                         (unsigned long)err_arg);
            }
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
    rc = 0;
    ra = 0;
    for (int t = 0; t < 2; t++) {
        rc = 0;
        ra = 0;
        int got = uota_cmd(rx, tx, PL_UOTA_END, img_crc, NULL, 0, 5000, &rc, &ra);
        if (got) {
            if (rc == PL_UOTA_ACK) {
                ended = 1;
            }
            break;
        }
    }
    free(rx);
    free(tx);
    if (!ended) {
        if (rc == 0) {
            snprintf(err_buf, err_cap, "Synth verify timeout");
        } else {
            snprintf(err_buf, err_cap, "Synth verify failed (err %lu)", (unsigned long)ra);
        }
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
    char esc_ver[64];
    char esc_ip[48];
    json_escape(sys_cfg_wifi_ssid(), esc_ssid, sizeof esc_ssid);
    json_escape(sys_ota_version(), esc_ver, sizeof esc_ver);
    json_escape(s_ctx->ip_str, esc_ip, sizeof esc_ip);
    int slot = sys_ota_slot();
    const char *sname = slot == 0 ? "OTA_0" : slot == 1 ? "OTA_1" : "FACT";
    int has_pass = sys_cfg_wifi_pass()[0] ? 1 : 0;
    char buf[448];
    snprintf(buf, sizeof buf,
             "{\"panel_ver\":\"%s\",\"panel_slot\":\"%s\",\"panel_pending\":%d,\"wifi_mode\":%d,"
             "\"wifi_ssid\":\"%s\",\"wifi_has_pass\":%d,\"ip\":\"%s\",\"ap_mode\":%d,\"busy\":%d,\"agent\":%d}",
             esc_ver, sname, s_ctx->panel_pending, sys_cfg_wifi_mode(), esc_ssid, has_pass, esc_ip,
             s_ctx->ap_mode, s_ctx->busy, s_ctx->agent);
    send_json(req, NULL, buf);
    return ESP_OK;
}

static esp_err_t handle_scan(httpd_req_t *req)
{
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    wifi_scan_config_t sc = {.show_hidden = false};
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) {
        ctx_busy_release();
        send_json(req, "500 Internal Server Error", "[]");
        return ESP_OK;
    }
    uint16_t cnt = 0;
    esp_wifi_scan_get_ap_num(&cnt);
    if (cnt == 0) {
        ctx_busy_release();
        send_json(req, NULL, "[]");
        return ESP_OK;
    }
    uint16_t cap = cnt > 32 ? 32 : cnt;
    wifi_ap_record_t *recs = calloc(cap, sizeof *recs);
    if (!recs) {
        ctx_busy_release();
        send_json(req, "500 Internal Server Error", "[]");
        return ESP_OK;
    }
    esp_wifi_scan_get_ap_records(&cap, recs);

    char *out = malloc(2048);
    if (!out) {
        free(recs);
        ctx_busy_release();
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
    ctx_busy_release();
    return ESP_OK;
}

static int recv_body_small(httpd_req_t *req, char *buf, size_t cap)
{
    if (req->content_len <= 0 || (size_t)req->content_len >= cap) {
        return -1;
    }
    size_t got = 0;
    int timeouts = 0;
    int64_t deadline = esp_timer_get_time() + STALL_DEADLINE_US;
    while (got < (size_t)req->content_len) {
        int r = httpd_req_recv(req, buf + got, (size_t)req->content_len - got);
        if (r > 0) {
            got += (size_t)r;
            timeouts = 0;
            deadline = esp_timer_get_time() + STALL_DEADLINE_US;
        } else if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 10 && esp_timer_get_time() < deadline) {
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
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    char body[512];
    int blen = recv_body_small(req, body, sizeof body);
    if (blen < 0) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid body\"}");
        return ESP_FAIL;
    }
    char ssid[33];
    char pass[65];
    int has_ssid = 0, has_pass = 0;
    int keep_pass = 0;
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
            } else if (klen == 9 && memcmp(cur, "keep_pass", 9) == 0) {
                char kb[8];
                pl_ota_url_decode(v, vlen, kb, sizeof kb);
                keep_pass = (kb[0] == '1');
            }
        }
        if (!amp) {
            break;
        }
        cur = amp + 1;
    }

    char use_ssid_buf[33];
    char use_pass_buf[65];
    const char *use_ssid = has_ssid ? ssid : sys_cfg_wifi_ssid();
    if (!has_ssid) {
        size_t n = strnlen(use_ssid, sizeof use_ssid_buf - 1);
        memcpy(use_ssid_buf, use_ssid, n);
        use_ssid_buf[n] = '\0';
        use_ssid = use_ssid_buf;
    }
    const char *use_pass;
    if (keep_pass && strcmp(use_ssid, sys_cfg_wifi_ssid()) == 0) {
        const char *saved = sys_cfg_wifi_pass();
        size_t n = strnlen(saved, sizeof use_pass_buf - 1);
        memcpy(use_pass_buf, saved, n);
        use_pass_buf[n] = '\0';
        use_pass = use_pass_buf;
    } else {
        use_pass = has_pass ? pass : "";
    }
    sys_cfg_set_wifi(use_ssid, use_pass, mode);
    send_json(req, NULL, "{\"ok\":true}");
    if (apply) {
        // В режиме моста возвращаемся в него же с новыми настройками, а не в OTA.
        ctx_schedule_reboot(s_ctx->agent ? REBOOT_NORMAL : REBOOT_OTA, 400000LL);
    } else {
        ctx_busy_release();
    }
    return ESP_OK;
}

static int recv_chunk(httpd_req_t *req, uint8_t *dst, size_t need)
{
    size_t got = 0;
    int timeouts = 0;
    int64_t deadline = esp_timer_get_time() + STALL_DEADLINE_US;
    while (got < need) {
        int r = httpd_req_recv(req, (char *)(dst + got), need - got);
        if (r > 0) {
            got += (size_t)r;
            timeouts = 0;
            deadline = esp_timer_get_time() + STALL_DEADLINE_US;
        } else if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 15 && esp_timer_get_time() < deadline) {
            continue;
        } else {
            return -1;
        }
    }
    return (int)got;
}

static esp_err_t handle_ota_panel(httpd_req_t *req)
{
    if (!ctx_busy_acquire()) {
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_FAIL;
    }
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"No OTA partition\"}");
        return ESP_FAIL;
    }
    if (req->content_len <= 288 || (size_t)req->content_len > part->size) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid panel image size\"}");
        return ESP_FAIL;
    }

    uint8_t *buf = malloc(4096);
    if (!buf) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Out of memory\"}");
        return ESP_FAIL;
    }

    uint32_t total = (uint32_t)req->content_len;
    ui_set_status("RECEIVING PANEL...", 0, 0, 0, total);

    size_t first = total < 4096u ? total : 4096u;
    if (recv_chunk(req, buf, first) < 0) {
        free(buf);
        ctx_busy_release();
        ui_set_status("PANEL RECEIVE FAILED", 1, 0, 0, 0);
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Receive failed\"}");
        return ESP_FAIL;
    }

    char ver[PL_VER_LEN];
    char proj[32];
    if (!pl_ota_check_image(buf, first, "esposc_panel", ver, proj)) {
        free(buf);
        ctx_busy_release();
        ui_set_status("WRONG PANEL IMAGE", 1, 0, 0, 0);
        char esc_proj[72];
        json_escape(proj[0] ? proj : "invalid", esc_proj, sizeof esc_proj);
        char eb[160];
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"Wrong image: expected esposc_panel, got %s\"}", esc_proj);
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "400 Bad Request", eb);
        return ESP_FAIL;
    }

    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) {
        free(buf);
        ctx_busy_release();
        ui_set_status("PANEL OTA BEGIN FAILED", 1, 0, 0, 0);
        char eb[256];
        if (err == ESP_ERR_OTA_ROLLBACK_INVALID_STATE) {
            snprintf(eb, sizeof eb,
                     "{\"ok\":false,\"error\":\"esp_ota_begin failed: %s. Current slot is pending verification, "
                     "run ROLLBACK first.\"}",
                     esp_err_to_name(err));
        } else {
            snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"esp_ota_begin failed: %s\"}", esp_err_to_name(err));
        }
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "500 Internal Server Error", eb);
        return ESP_FAIL;
    }

    uint32_t done = 0;
    int last_pct = -1;
    uint32_t next_restart = UPLOAD_RESTART_BYTES;
    if (esp_ota_write(handle, buf, first) != ESP_OK) {
        esp_ota_abort(handle);
        display_rgb_restart();
        free(buf);
        ctx_busy_release();
        ui_set_status("PANEL FLASH WRITE FAILED", 1, 0, 0, 0);
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"esp_ota_write failed\"}");
        return ESP_FAIL;
    }
    done += (uint32_t)first;

    while (done < total) {
        size_t need = (total - done > 4096u) ? 4096u : (total - done);
        if (recv_chunk(req, buf, need) < 0 || esp_ota_write(handle, buf, need) != ESP_OK) {
            esp_ota_abort(handle);
            display_rgb_restart();
            free(buf);
            ctx_busy_release();
            ui_set_status("PANEL FLASH FAILED", 1, 0, done, total);
            httpd_resp_set_hdr(req, "Connection", "close");
            send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Write interrupted\"}");
            return ESP_FAIL;
        }
        done += (uint32_t)need;
        if (done >= next_restart) {
            display_rgb_restart();
            next_restart += UPLOAD_RESTART_BYTES;
        }
        int pct = (int)((uint64_t)done * 100u / total);
        if (pct - last_pct >= 5 || done == total) {
            last_pct = pct;
            char st[48];
            snprintf(st, sizeof st, "FLASHING PANEL  %d%%", pct);
            ui_set_status(st, 0, pct, done, total);
        }
    }
    free(buf);
    display_rgb_restart();

    if (esp_ota_end(handle) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) {
        ctx_busy_release();
        ui_set_status("PANEL VERIFY FAILED", 1, 0, 0, 0);
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Image verification failed\"}");
        return ESP_OK;
    }

    // Агент обновляет панель: после перезагрузки возвращаемся в мост, даже если RTC-флаг потерялся.
    if (s_ctx->agent) {
        sys_cfg_agent_boot_set(1);
    }

    ui_set_status("PANEL UPDATED! REBOOTING...", 0, 100, total, total);
    char esc_ver[64];
    json_escape(ver, esc_ver, sizeof esc_ver);
    char ok[128];
    snprintf(ok, sizeof ok, "{\"ok\":true,\"ver\":\"%s\",\"rebooting\":true}", esc_ver);
    send_json(req, NULL, ok);
    ctx_schedule_reboot(REBOOT_NORMAL, 500000LL);
    return ESP_OK;
}

static esp_err_t handle_ota_synth(httpd_req_t *req)
{
    if (!ctx_busy_acquire()) {
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_FAIL;
    }
    if (req->content_len <= 288 || req->content_len > PL_SYNTH_OTA_MAX) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Invalid synth image size\"}");
        return ESP_FAIL;
    }

    uint32_t total = (uint32_t)req->content_len;
    uint8_t *img = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!img) {
        ctx_busy_release();
        httpd_resp_set_hdr(req, "Connection", "close");
        send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"PSRAM alloc failed\"}");
        return ESP_FAIL;
    }

    ui_set_status("RECEIVING SYNTH...", 0, 0, 0, total);
    uint32_t done = 0;
    int last_pct = -1;
    while (done < total) {
        size_t need = (total - done > 4096u) ? 4096u : (total - done);
        if (recv_chunk(req, img + done, need) < 0) {
            heap_caps_free(img);
            ctx_busy_release();
            ui_set_status("SYNTH RECEIVE FAILED", 1, 0, 0, 0);
            httpd_resp_set_hdr(req, "Connection", "close");
            send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Receive failed\"}");
            return ESP_FAIL;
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
        ctx_busy_release();
        ui_set_status("WRONG SYNTH IMAGE", 1, 0, 0, 0);
        char esc_proj[72];
        json_escape(proj[0] ? proj : "invalid", esc_proj, sizeof esc_proj);
        char eb[160];
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"Wrong image: expected esposc, got %s\"}", esc_proj);
        send_json(req, "400 Bad Request", eb);
        return ESP_OK;
    }

    char err_msg[96];
    if (s_ctx->agent) {
        // Остановить разбор связи: UART1 на время прошивки принадлежит OTA-протоколу.
        s_link_paused = 1;
        vTaskDelay(pdMS_TO_TICKS(40));
        uart_flush_input(UART_PORT);
        link_reset();
    }
    int ok = synth_uart_flash(img, total, err_msg, sizeof err_msg);
    if (s_ctx->agent) {
        link_reset();
        s_link_paused = 0;
    }
    heap_caps_free(img);
    if (!ok) {
        ctx_busy_release();
        ui_set_status(err_msg, 1, 0, 0, 0);
        char eb[160];
        char esc[112];
        json_escape(err_msg, esc, sizeof esc);
        snprintf(eb, sizeof eb, "{\"ok\":false,\"error\":\"%s\"}", esc);
        send_json(req, "502 Bad Gateway", eb);
        return ESP_OK;
    }

    ctx_set_synth_ver(ver);
    ui_set_status("SYNTH UPDATED! READY.", 0, 100, total, total);
    char esc_ver[64];
    json_escape(ver, esc_ver, sizeof esc_ver);
    char ok_json[128];
    snprintf(ok_json, sizeof ok_json, "{\"ok\":true,\"ver\":\"%s\"}", esc_ver);
    send_json(req, NULL, ok_json);
    ctx_busy_release();
    return ESP_OK;
}

static esp_err_t handle_rollback(httpd_req_t *req)
{
    if (!sys_ota_pending()) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Nothing to roll back\"}");
        return ESP_OK;
    }
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    send_json(req, NULL, "{\"ok\":1,\"msg\":\"Rolling back to previous firmware...\"}");
    ctx_schedule_reboot(REBOOT_ROLLBACK, 300000LL);
    return ESP_OK;
}

static esp_err_t handle_reboot(httpd_req_t *req)
{
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    send_json(req, NULL, "{\"ok\":true}");
    ctx_schedule_reboot(REBOOT_NORMAL, 300000LL);
    return ESP_OK;
}

static esp_err_t handle_agent_exit(httpd_req_t *req)
{
    if (!s_ctx->agent) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Not in agent mode\"}");
        return ESP_OK;
    }
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    send_json(req, NULL, "{\"ok\":true,\"rebooting\":true}");
    sys_agent_clear_flag();
    sys_cfg_agent_boot_set(0);
    ctx_schedule_reboot(REBOOT_NORMAL, 300000LL);
    return ESP_OK;
}

static esp_err_t handle_agent_persist(httpd_req_t *req)
{
    if (!s_ctx->agent) {
        send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"Not in agent mode\"}");
        return ESP_OK;
    }
    if (!ctx_busy_acquire()) {
        send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"Busy\"}");
        return ESP_OK;
    }
    sys_cfg_agent_boot_set(1);
    ctx_busy_release();
    send_json(req, NULL, "{\"ok\":true,\"agent_boot\":1}");
    return ESP_OK;
}

static void http_start(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 12;
    cfg.recv_wait_timeout = 5;
    cfg.send_wait_timeout = 60;
    cfg.lru_purge_enable = true;

    httpd_handle_t srv = NULL;
    ESP_ERROR_CHECK(httpd_start(&srv, &cfg));

    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = handle_root},
        {.uri = "/api/info", .method = HTTP_GET, .handler = handle_info},
        {.uri = "/api/status", .method = HTTP_GET, .handler = handle_info},
        {.uri = "/api/scan", .method = HTTP_GET, .handler = handle_scan},
        {.uri = "/api/wifi", .method = HTTP_POST, .handler = handle_wifi_save},
        {.uri = "/api/rollback", .method = HTTP_POST, .handler = handle_rollback},
        {.uri = "/ota/panel", .method = HTTP_POST, .handler = handle_ota_panel},
        {.uri = "/ota/synth", .method = HTTP_POST, .handler = handle_ota_synth},
        {.uri = "/api/reboot", .method = HTTP_POST, .handler = handle_reboot},
        {.uri = "/api/agent/exit", .method = HTTP_POST, .handler = handle_agent_exit},
        {.uri = "/api/agent/persist", .method = HTTP_POST, .handler = handle_agent_persist},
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
    int pending = sys_ota_pending();

    lvgl_port_lock(0);
    s_ctx->panel_pending = pending;
    s_ctx->scr = lv_screen_active();
    lv_obj_set_style_bg_color(s_ctx->scr, lv_color_hex(C_BG), 0);
    lv_obj_set_scrollable(s_ctx->scr, false);
    lv_obj_add_event_cb(s_ctx->scr, ota_screen_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_invalidate(s_ctx->scr);
    lvgl_port_unlock();

    display_backlight_off(); // пока WiFi не поднялся, подсветка не ест 5 В вместе с его пиком
    display_panel_on(0);     // и сама панель погашена: на экране черно, пока нет сети
    uart_start();
    wifi_start(s_ctx);
    http_start();
    display_panel_on(1);
    display_set_backlight(pl_bootmode_backlight(sys_cfg_backlight(), 1));
    ui_set_status("READY FOR UPDATE", 0, 0, 0, 0);

    int was_down = 0, x0 = 0, y0 = 0, lx = 0, ly = 0;
    int exit_hold = 0;
    int64_t exit_hold_start = 0;
    int tx = 0, ty = 0;
    while (display_touch(&tx, &ty)) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    // Флаг в NVS держим, пока WiFi не проживет несколько секунд: просадка питания на старте
    // не должна выбрасывать из OTA. После этого режим считается поднятым, флаг снимаем.
    int64_t started = esp_timer_get_time();
    int boot_flag_cleared = 0;
    for (;;) {
        int rreq;
        int64_t rat;
        portENTER_CRITICAL(&s_lock);
        rreq = s_ctx->reboot_req;
        rat = s_ctx->reboot_at_us;
        portEXIT_CRITICAL(&s_lock);
        if (!boot_flag_cleared && esp_timer_get_time() - started >= 5000000LL) {
            boot_flag_cleared = 1;
            sys_cfg_ota_boot_clear();
            sys_cfg_mode_try_set(0); // режим поднялся: счетчик brownout-попыток обнулен
        }
        if (rreq != REBOOT_NONE && esp_timer_get_time() >= rat) {
            if (rreq == REBOOT_ROLLBACK) {
                sys_ota_rollback_and_reboot();
                sys_ota_clear_flag();
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            } else {
                display_set_backlight(0);
                if (rreq == REBOOT_OTA) {
                    sys_ota_set_flag();
                } else {
                    sys_ota_clear_flag();
                }
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            }
        }

        int down = display_touch(&tx, &ty);
        int rb_x0, rb_w, ex_x0, ex_w;
        btn_areas(&rb_x0, &rb_w, &ex_x0, &ex_w);
        int in_exit = tx >= ex_x0 && tx < ex_x0 + ex_w && ty >= BTN_Y0 && ty < BTN_Y0 + BTN_H;

        if (down) {
            if (!was_down) {
                x0 = tx;
                y0 = ty;
                if (in_exit) {
                    exit_hold = 1;
                    exit_hold_start = esp_timer_get_time();
                }
            }
            lx = tx;
            ly = ty;
            if (exit_hold) {
                if (!in_exit) {
                    exit_hold = 0;
                } else if (esp_timer_get_time() - exit_hold_start >= EXIT_HOLD_US) {
                    display_set_backlight(0);
                    sys_ota_clear_flag();
                    vTaskDelay(pdMS_TO_TICKS(50));
                    esp_restart();
                }
            }
        } else if (was_down) {
            exit_hold = 0;
            if (!s_ctx->busy) {
                int ox_exit = x0 >= ex_x0 && x0 < ex_x0 + ex_w && y0 >= BTN_Y0 && y0 < BTN_Y0 + BTN_H;
                int lx_exit = lx >= ex_x0 && lx < ex_x0 + ex_w && ly >= BTN_Y0 && ly < BTN_Y0 + BTN_H;
                int ox_roll = rb_w > 0 && x0 >= rb_x0 && x0 < rb_x0 + rb_w && y0 >= BTN_Y0 && y0 < BTN_Y0 + BTN_H;
                int lx_roll = rb_w > 0 && lx >= rb_x0 && lx < rb_x0 + rb_w && ly >= BTN_Y0 && ly < BTN_Y0 + BTN_H;
                if (ox_exit && lx_exit) {
                    display_set_backlight(0);
                    sys_ota_clear_flag();
                    vTaskDelay(pdMS_TO_TICKS(50));
                    esp_restart();
                } else if (ox_roll && lx_roll) {
                    sys_ota_rollback_and_reboot();
                }
            }
        }
        was_down = down;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// Мост для агента: синт продолжает играть, панель поднимает WiFi, HTTP-прошивку и TCP-логи.
// Полный интерфейс и чашка Петри не запускаются: на экране только статус.
void agent_mode_run(void)
{
    s_ctx = calloc(1, sizeof *s_ctx);
    ESP_ERROR_CHECK(s_ctx ? ESP_OK : ESP_ERR_NO_MEM);
    s_ctx->agent = 1;
    snprintf(s_ctx->status, sizeof s_ctx->status, "STARTING AGENT BRIDGE...");
    int pending = sys_ota_pending();

    lvgl_port_lock(0);
    s_ctx->panel_pending = pending;
    s_ctx->scr = lv_screen_active();
    lv_obj_set_style_bg_color(s_ctx->scr, lv_color_hex(C_BG), 0);
    lv_obj_set_scrollable(s_ctx->scr, false);
    lv_obj_add_event_cb(s_ctx->scr, ota_screen_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_invalidate(s_ctx->scr);
    lvgl_port_unlock();

    display_backlight_off(); // пока WiFi не поднялся, подсветка не ест 5 В вместе с его пиком
    display_panel_on(0);     // и сама панель погашена: на экране черно, пока нет сети
    // UART1 уже настроен на те же пины и скорость, что нужны прошивке синта.
    ESP_ERROR_CHECK(link_start());
    link_set_log_cb(netlog_synth);
    s_link_model = heap_caps_calloc(1, sizeof *s_link_model, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_link_model) {
        pl_model_init(s_link_model);
    } else {
        ESP_LOGE(TAG, "no PSRAM for link model");
    }

    netlog_init();
    wifi_start(s_ctx);
    http_start();
    netlog_start_server();
    display_panel_on(1);
    display_set_backlight(pl_bootmode_backlight(sys_cfg_backlight(), 1));
    ui_set_status("READY: WIFI, OTA AND TCP 3333", 0, 0, 0, 0);
    ESP_LOGI(TAG, "agent ready: internal free=%u largest=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    int was_down = 0, x0 = 0, y0 = 0, lx = 0, ly = 0;
    int exit_hold = 0;
    int64_t exit_hold_start = 0;
    int tx = 0, ty = 0;
    int ota_confirmed = 0;
    int last_linked = -1;
    uint32_t last_stats = 0;
    while (display_touch(&tx, &ty)) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    // Одноразовый флаг AGENT снимаем, когда WiFi уже пожил: просадка питания не выбросит из моста.
    int64_t started = esp_timer_get_time();
    int boot_flag_cleared = 0;
    for (;;) {
        int rreq;
        int64_t rat;
        portENTER_CRITICAL(&s_lock);
        rreq = s_ctx->reboot_req;
        rat = s_ctx->reboot_at_us;
        portEXIT_CRITICAL(&s_lock);
        if (!boot_flag_cleared && esp_timer_get_time() - started >= 5000000LL) {
            boot_flag_cleared = 1;
            sys_cfg_agent_once_clear();
            sys_cfg_mode_try_set(0); // режим поднялся: счетчик brownout-попыток обнулен
        }
        if (rreq != REBOOT_NONE && esp_timer_get_time() >= rat) {
            if (rreq == REBOOT_ROLLBACK) {
                sys_ota_rollback_and_reboot();
                sys_ota_clear_flag();
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            } else {
                display_set_backlight(0);
                if (rreq == REBOOT_OTA) {
                    sys_ota_set_flag();
                } else {
                    sys_ota_clear_flag();
                }
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            }
        }

        uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (!ota_confirmed && ms >= 2000) {
            ota_confirmed = 1;
            sys_ota_mark_valid();
            s_ctx->panel_pending = sys_ota_pending();
        }
        if (s_link_model && !s_link_paused) {
            link_poll(s_link_model, ms);
        }
        if (ms - last_stats >= 10000u) {
            const pl_model_t *m = s_link_model;
            if (m && m->have && !s_link_paused && pl_model_linked(m, ms)) {
                ESP_LOGI(TAG, "drive=%u/%u/%u/%u master=%u bpm=%u load=%u/%u%% core0=%u/%u%% guard=%u drops=%lu",
                         m->raw[6][13], m->raw[7][13], m->raw[10][13], m->raw[11][13], m->raw[0][2], m->seq[0].bpm,
                         m->load.c1_mean, m->load.c1_worst, m->load.c0_mean, m->load.c0_worst, m->load.guard,
                         (unsigned long)m->load_drops);
                ESP_LOGI(TAG, "seq run=%u/%u/%u/%u drums=%u route=%u/%u/%u/%u",
                         m->seq[0].run, m->seq[1].run, m->seq[2].run, m->seq[3].run, m->dseq.run,
                         m->route[0].mode, m->route[1].mode, m->route[2].mode, m->route[3].mode);
                ESP_LOGI(TAG, "synth mode=%u demo=%u types=%u/%u/%u/%u bus=%u/%u/%u/%u grids=%u",
                         m->mode, m->demo, m->raw[6][1], m->raw[7][1], m->raw[10][1], m->raw[11][1],
                         m->raw[PL_PAGE_BUS][1], m->raw[PL_PAGE_BUS][4], m->raw[PL_PAGE_BUS][7],
                         m->raw[PL_PAGE_BUS][10], m->raw[PL_PAGE_GRIDS][1]);
            }
            last_stats = ms;
            int f = 0, mean = 0, worst = 0;
            display_stats(&f, &mean, &worst);
            int sc[8];
            display_scan_stats(sc);
            ESP_LOGI(TAG, "agent 10 s: frames %d, redraw mean %d worst %d us; scan late %d (worst %d, over 300 us: %d)",
                     f, mean, worst, sc[1], sc[2], sc[3]);
        }
        if (!s_ctx->busy) {
            int linked = s_link_model && pl_model_linked(s_link_model, ms);
            if (linked != last_linked) {
                last_linked = linked;
                ui_set_status(linked ? "READY: LINK UP, LOGS ON 3333" : "READY: WAITING FOR SYNTH, TCP 3333", 0, 0, 0, 0);
            }
        }

        int down = display_touch(&tx, &ty);
        int rb_x0, rb_w, ex_x0, ex_w;
        btn_areas(&rb_x0, &rb_w, &ex_x0, &ex_w);
        int in_exit = tx >= ex_x0 && tx < ex_x0 + ex_w && ty >= BTN_Y0 && ty < BTN_Y0 + BTN_H;

        if (down) {
            if (!was_down) {
                x0 = tx;
                y0 = ty;
                if (in_exit) {
                    exit_hold = 1;
                    exit_hold_start = esp_timer_get_time();
                }
            }
            lx = tx;
            ly = ty;
            if (exit_hold) {
                if (!in_exit) {
                    exit_hold = 0;
                } else if (esp_timer_get_time() - exit_hold_start >= EXIT_HOLD_US) {
                    sys_agent_exit_and_reboot();
                }
            }
        } else if (was_down) {
            exit_hold = 0;
            if (!s_ctx->busy) {
                int ox_exit = x0 >= ex_x0 && x0 < ex_x0 + ex_w && y0 >= BTN_Y0 && y0 < BTN_Y0 + BTN_H;
                int lx_exit = lx >= ex_x0 && lx < ex_x0 + ex_w && ly >= BTN_Y0 && ly < BTN_Y0 + BTN_H;
                int ox_roll = rb_w > 0 && x0 >= rb_x0 && x0 < rb_x0 + rb_w && y0 >= BTN_Y0 && y0 < BTN_Y0 + BTN_H;
                int lx_roll = rb_w > 0 && lx >= rb_x0 && lx < rb_x0 + rb_w && ly >= BTN_Y0 && ly < BTN_Y0 + BTN_H;
                if (ox_exit && lx_exit) {
                    sys_agent_exit_and_reboot();
                } else if (ox_roll && lx_roll) {
                    sys_ota_rollback_and_reboot();
                }
            }
        }
        was_down = down;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
