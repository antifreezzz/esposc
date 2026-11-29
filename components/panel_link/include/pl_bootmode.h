// Политика питания при подъеме WiFi-режима (OTA/AGENT).
//
// Панель и синт питаются от общей 5 В шины. Пик тока на старте WiFi уводит
// напряжение в brownout: панель перезагружается, флаг режима в NVS снова ведет
// в тот же режим, и получается петля перезагрузок. Отсюда два правила:
//   * подсветка выключена, пока WiFi не поднялся, и не выше PL_BOOTMODE_BL_CAP
//     после подъема;
//   * после PL_BOOTMODE_TRY_MAX неудачных заходов режим отступает в обычный UI,
//     чтобы панель не крутилась в петле, пока не выдернут кабель.
#pragma once

enum {
    PL_BOOTMODE_TRY_MAX = 3,   // сколько раз подряд можно пытаться поднять WiFi-режим
    PL_BOOTMODE_BL_CAP = 150,  // потолок подсветки 0..255 в WiFi-режиме
};

typedef enum {
    PL_BOOTMODE_ENTER = 0,     // поднимаем режим, счетчик попыток растет
    PL_BOOTMODE_FALLBACK = 1,  // попытки исчерпаны: обычный UI, флаги режима снять
} pl_bootmode_decision_t;

// tries - сколько раз режим уже пытались поднять без успеха.
static inline pl_bootmode_decision_t pl_bootmode_try(int tries)
{
    return tries >= PL_BOOTMODE_TRY_MAX ? PL_BOOTMODE_FALLBACK : PL_BOOTMODE_ENTER;
}

// level - настроенная пользователем яркость 0..255, wifi_up - WiFi уже получил адрес.
static inline int pl_bootmode_backlight(int level, int wifi_up)
{
    if (!wifi_up) {
        return 0;
    }
    if (level < 0) {
        return 0;
    }
    return level > PL_BOOTMODE_BL_CAP ? PL_BOOTMODE_BL_CAP : level;
}
