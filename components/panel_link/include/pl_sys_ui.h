#pragma once

// Геометрия и попадания экрана настроек (OVL_SYS, 480x480 ниже шапки PL_IA_TOP_H).

enum {
    PL_SYS_NONE = -1,
    PL_SYS_INFO_CARD = 0,   // неинтерактивная карточка версий, слотов и нагрузки
    PL_SYS_BL = 1,          // ползунок яркости подсветки
    PL_SYS_WIFI_AUTO = 2,   // режим WiFi: домашняя сеть -> fallback в AP
    PL_SYS_WIFI_AP = 3,     // режим WiFi: всегда своя точка доступа
    PL_SYS_WIFI_NET = 4,    // неинтерактивная карточка сохранённой сети
    PL_SYS_WIFI_FORGET = 5, // кнопка очистки сохранённой сети
    PL_SYS_OTA_ENTER = 6,   // кнопка входа в режим обновления WiFi (удержание 1 с)
    PL_SYS_AGENT = 7,       // кнопка входа в режим моста для агента: WiFi, OTA и логи (удержание 1 с)
    PL_SYS_SEQ_E3 = 8,
    PL_SYS_CONSOLE = 9,
};

int pl_sys_ui_rect(int item, int *x, int *y, int *w, int *h);
// Интерактивный элемент под точкой (x, y) или PL_SYS_NONE.
int pl_sys_ui_at(int x, int y);

// Преобразование координаты x на ползунке PL_SYS_BL в ШИМ подсветки 40..255 и проценты 15..100.
int pl_sys_bl_from_x(int x);
int pl_sys_bl_pct(int duty);
