#include "sys_cfg.h"

#include <string.h>

#include "display.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NVS_NS "esposc_sys"
#define KEY_MODE "wifi_mode"
#define KEY_SSID "wifi_ssid"
#define KEY_PASS "wifi_pass"
#define KEY_BL "bl"
#define KEY_PROJ "proj"
#define KEY_AGENT "agent_boot"
#define KEY_OTA_ONCE "ota_boot"
#define KEY_AGENT_ONCE "agent_once"
#define KEY_MODE_TRY "mode_try"
#define KEY_LAST_RST "last_rst"
#define PROJ_SLOTS 16
#define BL_DEFAULT 200
#define BL_MIN 40
#define BL_MAX 255
#define OTA_RTC_MAGIC 0x504F5441u // "POTA"
#define AGENT_RTC_MAGIC 0x4147454Eu // "AGEN"

static const char *TAG = "sys_cfg";

// Флаг переживает esp_restart(), сбрасывается при снятии питания.
RTC_NOINIT_ATTR static uint32_t s_ota_magic;
RTC_NOINIT_ATTR static uint32_t s_ota_inv;
// Режим AGENT: не сбрасывается при чтении, выход только по команде или питанию.
RTC_NOINIT_ATTR static uint32_t s_agent_magic;
RTC_NOINIT_ATTR static uint32_t s_agent_inv;

static struct {
    int wifi_mode;
    char ssid[33];
    char pass[65];
    int backlight;
    int proj;
    int agent_boot;
    uint32_t rev;
    int nvs_ok;
} s_cfg;

static int clamp_bl(int duty)
{
    if (duty < BL_MIN) {
        return BL_MIN;
    }
    if (duty > BL_MAX) {
        return BL_MAX;
    }
    return duty;
}

static void save_u8(const char *key, uint8_t val)
{
    if (!s_cfg.nvs_ok) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, val);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void save_i8(const char *key, int8_t val)
{
    if (!s_cfg.nvs_ok) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i8(h, key, val);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void save_str(const char *key, const char *val)
{
    if (!s_cfg.nvs_ok) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, key, val ? val : "");
        nvs_commit(h);
        nvs_close(h);
    }
}

void sys_cfg_init(void)
{
    s_cfg.wifi_mode = SYS_WIFI_AUTO;
    s_cfg.ssid[0] = '\0';
    s_cfg.pass[0] = '\0';
    s_cfg.backlight = BL_DEFAULT;
    s_cfg.proj = -1;
    s_cfg.agent_boot = 0;
    s_cfg.rev = 1;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "erasing nvs (%s)", esp_err_to_name(err));
        if (nvs_flash_erase() == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return;
    }
    s_cfg.nvs_ok = 1;

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t u = 0;
    if (nvs_get_u8(h, KEY_MODE, &u) == ESP_OK) {
        s_cfg.wifi_mode = u == SYS_WIFI_AP ? SYS_WIFI_AP : SYS_WIFI_AUTO;
    }
    if (nvs_get_u8(h, KEY_BL, &u) == ESP_OK) {
        s_cfg.backlight = clamp_bl(u);
    }
    if (nvs_get_u8(h, KEY_AGENT, &u) == ESP_OK) {
        s_cfg.agent_boot = u ? 1 : 0;
    }
    int8_t pj = -1;
    if (nvs_get_i8(h, KEY_PROJ, &pj) == ESP_OK && pj >= 0 && pj < PROJ_SLOTS) {
        s_cfg.proj = pj;
    }
    size_t len = sizeof s_cfg.ssid;
    if (nvs_get_str(h, KEY_SSID, s_cfg.ssid, &len) != ESP_OK) {
        s_cfg.ssid[0] = '\0';
    }
    len = sizeof s_cfg.pass;
    if (nvs_get_str(h, KEY_PASS, s_cfg.pass, &len) != ESP_OK) {
        s_cfg.pass[0] = '\0';
    }
    nvs_close(h);
}

int sys_cfg_wifi_mode(void)
{
    return s_cfg.wifi_mode;
}

void sys_cfg_set_wifi_mode(int mode)
{
    int m = mode == SYS_WIFI_AP ? SYS_WIFI_AP : SYS_WIFI_AUTO;
    if (m != s_cfg.wifi_mode) {
        s_cfg.wifi_mode = m;
        s_cfg.rev++;
        save_u8(KEY_MODE, (uint8_t)m);
    }
}

const char *sys_cfg_wifi_ssid(void)
{
    return s_cfg.ssid;
}

const char *sys_cfg_wifi_pass(void)
{
    return s_cfg.pass;
}

void sys_cfg_set_wifi(const char *ssid, const char *pass, int mode)
{
    int m = mode == SYS_WIFI_AP ? SYS_WIFI_AP : SYS_WIFI_AUTO;
    s_cfg.wifi_mode = m;
    s_cfg.ssid[0] = '\0';
    s_cfg.pass[0] = '\0';
    if (ssid) {
        size_t n = strnlen(ssid, sizeof s_cfg.ssid - 1);
        memcpy(s_cfg.ssid, ssid, n);
        s_cfg.ssid[n] = '\0';
    }
    if (pass) {
        size_t n = strnlen(pass, sizeof s_cfg.pass - 1);
        memcpy(s_cfg.pass, pass, n);
        s_cfg.pass[n] = '\0';
    }
    s_cfg.rev++;
    if (!s_cfg.nvs_ok) {
        return;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi nvs_open: %s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_u8(h, KEY_MODE, (uint8_t)m);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi nvs_set mode: %s", esp_err_to_name(err));
    }
    err = nvs_set_str(h, KEY_SSID, s_cfg.ssid);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi nvs_set ssid: %s", esp_err_to_name(err));
    }
    err = nvs_set_str(h, KEY_PASS, s_cfg.pass);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi nvs_set pass: %s", esp_err_to_name(err));
    }
    err = nvs_commit(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi nvs_commit: %s", esp_err_to_name(err));
    }
    nvs_close(h);
}

void sys_cfg_forget_wifi(void)
{
    if (s_cfg.ssid[0] == '\0' && s_cfg.pass[0] == '\0') {
        return;
    }
    s_cfg.ssid[0] = '\0';
    s_cfg.pass[0] = '\0';
    s_cfg.rev++;
    save_str(KEY_SSID, "");
    save_str(KEY_PASS, "");
}

int sys_cfg_backlight(void)
{
    return s_cfg.backlight;
}

void sys_cfg_set_backlight(int duty)
{
    int d = clamp_bl(duty);
    if (d == s_cfg.backlight) {
        return;
    }
    s_cfg.backlight = d;
    s_cfg.rev++;
    if (!s_cfg.nvs_ok) {
        return;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "backlight nvs_open: %s", esp_err_to_name(err));
        return;
    }
    err = nvs_set_u8(h, KEY_BL, (uint8_t)d);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "backlight nvs_set: %s", esp_err_to_name(err));
    }
    err = nvs_commit(h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "backlight nvs_commit: %s", esp_err_to_name(err));
    }
    nvs_close(h);
}

int sys_cfg_proj(void)
{
    return s_cfg.proj;
}

// Флаг в NVS: агент ставит его перед обновлением панели, чтобы после перезагрузки или USB-прошивки
// снова подняться в AGENT. Выход из AGENT его снимает.
int sys_cfg_agent_boot(void)
{
    return s_cfg.agent_boot;
}

void sys_cfg_agent_boot_set(int on)
{
    int v = on ? 1 : 0;
    if (v == s_cfg.agent_boot) {
        return;
    }
    s_cfg.agent_boot = v;
    save_u8(KEY_AGENT, (uint8_t)v);
}

// Одноразовые флаги входа в OTA и AGENT: NVS переживает просадку питания при перезагрузке.
// Флаг снимается самим режимом через несколько секунд, когда WiFi уже поднялся.
static int nvs_get_u8_val(const char *key)
{
    if (!s_cfg.nvs_ok) {
        return 0;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    uint8_t v = 0;
    int ok = nvs_get_u8(h, key, &v) == ESP_OK;
    nvs_close(h);
    return ok ? v : 0;
}

static int nvs_get_u8_key(const char *key)
{
    return nvs_get_u8_val(key) ? 1 : 0;
}

void sys_cfg_ota_boot_set(void)
{
    save_u8(KEY_OTA_ONCE, 1);
}

int sys_cfg_ota_boot(void)
{
    return nvs_get_u8_key(KEY_OTA_ONCE);
}

void sys_cfg_ota_boot_clear(void)
{
    save_u8(KEY_OTA_ONCE, 0);
}

void sys_cfg_agent_once_set(void)
{
    save_u8(KEY_AGENT_ONCE, 1);
}

int sys_cfg_agent_once(void)
{
    return nvs_get_u8_key(KEY_AGENT_ONCE);
}

void sys_cfg_agent_once_clear(void)
{
    save_u8(KEY_AGENT_ONCE, 0);
}

// Счетчик попыток поднять WiFi-режим. Brownout на старте WiFi перезагружает панель,
// NVS-флаг снова ведет в тот же режим: без предела получается вечная петля.
int sys_cfg_mode_try(void)
{
    return nvs_get_u8_val(KEY_MODE_TRY);
}

void sys_cfg_mode_try_set(int n)
{
    if (n < 0) {
        n = 0;
    } else if (n > 255) {
        n = 255;
    }
    save_u8(KEY_MODE_TRY, (uint8_t)n);
}

// Прошлая причина сброса: brownout на старте WiFi перезагружает панель, и лог теряется.
int sys_cfg_last_reset(void)
{
    return nvs_get_u8_val(KEY_LAST_RST);
}

void sys_cfg_last_reset_set(int reason)
{
    if (reason < 0 || reason > 255) {
        reason = 0;
    }
    save_u8(KEY_LAST_RST, (uint8_t)reason);
}

void sys_cfg_proj_set(int slot)
{
    if (slot < 0 || slot >= PROJ_SLOTS) {
        slot = -1;
    }
    if (slot == s_cfg.proj) {
        return;
    }
    s_cfg.proj = slot;
    save_i8(KEY_PROJ, (int8_t)slot);
}

uint32_t sys_cfg_rev(void)
{
    return s_cfg.rev;
}

int sys_ota_flag_consume(void)
{
    int on = (esp_reset_reason() == ESP_RST_SW && s_ota_magic == OTA_RTC_MAGIC && s_ota_inv == ~OTA_RTC_MAGIC);
    s_ota_magic = 0;
    s_ota_inv = 0;
    return on;
}

void sys_ota_set_flag(void)
{
    s_ota_magic = OTA_RTC_MAGIC;
    s_ota_inv = ~OTA_RTC_MAGIC;
    save_u8(KEY_OTA_ONCE, 1); // NVS переживает просадку питания на перезагрузке
}

void sys_ota_clear_flag(void)
{
    s_ota_magic = 0;
    s_ota_inv = 0;
    save_u8(KEY_OTA_ONCE, 0);
    save_u8(KEY_MODE_TRY, 0); // явный выход: попытки brownout не копятся между заходами
}

void sys_ota_request_and_reboot(void)
{
    ESP_LOGI(TAG, "rebooting into WiFi OTA mode");
    display_panel_on(0); // панель гаснет до перезагрузки и остается черной, пока не поднимется WiFi
    display_backlight_off();
    sys_ota_set_flag();
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_restart();
}

int sys_agent_flag(void)
{
    return s_agent_magic == AGENT_RTC_MAGIC && s_agent_inv == ~AGENT_RTC_MAGIC;
}

void sys_agent_set_flag(void)
{
    s_agent_magic = AGENT_RTC_MAGIC;
    s_agent_inv = ~AGENT_RTC_MAGIC;
    save_u8(KEY_AGENT_ONCE, 1); // NVS переживает просадку питания на перезагрузке
}

void sys_agent_clear_flag(void)
{
    s_agent_magic = 0;
    s_agent_inv = 0;
    save_u8(KEY_AGENT_ONCE, 0);
    save_u8(KEY_MODE_TRY, 0); // явный выход: попытки brownout не копятся между заходами
}

void sys_agent_request_and_reboot(void)
{
    ESP_LOGI(TAG, "rebooting into agent bridge mode");
    display_panel_on(0); // панель гаснет до перезагрузки и остается черной, пока не поднимется WiFi
    display_backlight_off();
    sys_agent_set_flag();
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_restart();
}

void sys_agent_exit_and_reboot(void)
{
    ESP_LOGI(TAG, "leaving agent bridge mode");
    display_set_backlight(0);
    sys_agent_clear_flag();
    sys_cfg_agent_boot_set(0);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_restart();
}

void sys_ota_rollback_and_reboot(void)
{
    display_set_backlight(0);
    sys_ota_clear_flag();
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rollback failed: %s", esp_err_to_name(err));
    }
}

const char *sys_ota_version(void)
{
    const esp_app_desc_t *desc = esp_app_get_description();
    return desc ? desc->version : "?";
}

int sys_ota_slot(void)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    if (!p) {
        return -1;
    }
    if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0) {
        return 0;
    }
    if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) {
        return 1;
    }
    return -1;
}

int sys_ota_pending(void)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    if (!p) {
        return 0;
    }
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    return esp_ota_get_state_partition(p, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
}

void sys_ota_mark_valid(void)
{
    if (sys_ota_pending()) {
        ESP_LOGI(TAG, "marking panel OTA partition valid");
        esp_ota_mark_app_valid_cancel_rollback();
    }
}
