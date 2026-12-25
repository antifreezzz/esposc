#pragma once
#include <stdint.h>

#include "esp_err.h"
#include "pl_console.h"

int display_game_frame(const pl_game_t *g,uint16_t *pixels);

// Экран ST7701 480x480 (RGB565), тач GT911, подсветка, LVGL через esp_lvgl_port.
// Рисовать в LVGL - под lvgl_port_lock().
esp_err_t display_start(void);
// Перезапуск RGB-панели после смены частоты или таймингов (использует режим OTA).
void display_rgb_restart(void);
// Яркость подсветки (ШИМ 20..255).
void display_set_backlight(int duty);
// Полное гашение подсветки (ШИМ 0): на время подъема WiFi, когда важен каждый миллиампер.
void display_backlight_off(void);
// Включить или погасить панель командой DISPOFF (черный экран независимо от подсветки).
void display_panel_on(int on);
// Касание: 1 - палец на экране, координаты в пикселях экрана.
int display_touch(int *x, int *y);
// До двух пальцев одновременно (мультитач GT911): возвращает число пальцев 0..2, палец 1 держится по track_id.
int display_touch2(int *x1, int *y1, int *x2, int *y2);
// Кадры LVGL с прошлого вызова, среднее и худшее время перерисовки.
// Диагностика развёртки, мкс: [0..3] кадровый импульс - период, опоздание за окно, худшее с загрузки, опозданий
// больше 300 мкс с загрузки; [4..7] то же для «кадр скопирован из PSRAM».
void display_scan_stats(int out[8]);
// Перерисовка номер i с прошлого display_stats (первые DISPLAY_LOG): длительность в мкс и начало по esp_timer,
// -1 - такой не было. Звать до display_stats.
#define DISPLAY_LOG 6
int display_frame_log(int i, int64_t *start);
void display_stats(int *frames, int *mean_us, int *max_us);
