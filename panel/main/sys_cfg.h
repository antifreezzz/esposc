#pragma once
#include <stdint.h>

// Системные настройки панели в NVS (WiFi, подсветка) и флаг перезагрузки в режим OTA через RTC RAM.

enum { SYS_WIFI_AUTO = 0, SYS_WIFI_AP = 1 };

void sys_cfg_init(void);

int sys_cfg_wifi_mode(void);
void sys_cfg_set_wifi_mode(int mode);

const char *sys_cfg_wifi_ssid(void);
const char *sys_cfg_wifi_pass(void);
void sys_cfg_set_wifi(const char *ssid, const char *pass, int mode);
void sys_cfg_forget_wifi(void);

int sys_cfg_backlight(void);
void sys_cfg_set_backlight(int duty);

// Активный проект панели 0..15 или -1: подсвечивается в сетке и в шапке после перезагрузки.
int sys_cfg_proj(void);
void sys_cfg_proj_set(int slot);

// AGENT в NVS: агент обновляет панель и хочет после перезагрузки/USB-прошивки снова попасть в мост.
int sys_cfg_agent_boot(void);
void sys_cfg_agent_boot_set(int on);

// Одноразовые флаги входа в OTA/AGENT в NVS: переживают просадку питания при перезагрузке.
// Режим снимает свой флаг через несколько секунд после старта WiFi.
void sys_cfg_ota_boot_set(void);
int sys_cfg_ota_boot(void);
void sys_cfg_ota_boot_clear(void);
void sys_cfg_agent_once_set(void);
int sys_cfg_agent_once(void);
void sys_cfg_agent_once_clear(void);

// Счетчик неудачных попыток поднять WiFi-режим (OTA/AGENT): предел против петли brownout.
int sys_cfg_mode_try(void);
void sys_cfg_mode_try_set(int n);

// Последняя причина сброса панели (esp_reset_reason): brownout виден после повторного включения,
// когда кабель уже воткнут и лог читается.
int sys_cfg_last_reset(void);
void sys_cfg_last_reset_set(int reason);

uint32_t sys_cfg_rev(void);

// Проверяет и сбрасывает флаг RTC входа в WiFi OTA (срабатывает только после программного перезапуска).
int sys_ota_flag_consume(void);
void sys_ota_set_flag(void);
void sys_ota_clear_flag(void);
void sys_ota_request_and_reboot(void);
// Флаг режима AGENT: живет в RTC до снятия питания или явного выхода, переживает OTA-перезагрузки.
int sys_agent_flag(void);
void sys_agent_set_flag(void);
void sys_agent_clear_flag(void);
void sys_agent_request_and_reboot(void);
void sys_agent_exit_and_reboot(void);
// Пометить текущую прошивку негодной и перезагрузиться в рабочий слот (откат после неудачного OTA).
void sys_ota_rollback_and_reboot(void);

const char *sys_ota_version(void);
int sys_ota_slot(void);
int sys_ota_pending(void);
void sys_ota_mark_valid(void);
