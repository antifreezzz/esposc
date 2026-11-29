#include "display.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "link.h"
#include "ota_mode.h"
#include "petri_bench.h"
#include "petri_task.h"
#include "pl_bootmode.h"
#include "pstore.h"
#include "sys_cfg.h"
#include "ui.h"
#include "ui_bench.h"
#ifdef SEQ_UI_BENCH
#include "pl_pick.h"
#endif

#define STEP_MS 10 // опрос тача и UART

// Данные редакторов не требуют DMA; не отнимаем внутренний непрерывный буфер у LVGL.
static pl_model_t *s_model;

#ifdef SEQ_UI_BENCH
extern int us_picking(void);

static void seq_ui_bench(uint32_t ms, int *down, int *x, int *y)
{
    // n > 0: центр клетки стандартного выбора; иначе абсолютные координаты.
    static const struct { int n, index, x, y; const char *name; } taps[] = {
        {0,0,200,456,"SYN1"}, {0,0,250,58,"SEQ"},
        {0,0,240,96,"settings"}, {9,0,0,0,"length"},
        {0,0,40,20,"close length"},
        {0,0,360,96,"voices"}, {7,4,0,0,"V3 route"},
        {0,0,40,20,"close voices"},
        {0,0,442,96,"brush"}, {6,5,0,0,"LOCK"},
        {0,0,30,220,"step 1 locks"}, {16,0,0,0,"parameter value"},
        {8,7,0,0,"back to locks"}, {0,0,40,20,"close locks"},
        {0,0,442,96,"brush"}, {6,0,0,0,"NOTE"},
        {0,0,26,96,"track S2"}, {0,0,26,96,"track V3"},
        {0,0,240,96,"V3 settings"}, {9,1,0,0,"V3 rate"},
        {0,0,40,20,"close rate"},
        {0,0,26,96,"track V4"}, {0,0,26,96,"track S1"},
    };
    *down = 0;
    if (ms < 5000) return;
    unsigned phase = (ms - 5000) / 2000;
    unsigned i = phase % (sizeof taps / sizeof taps[0]);
    static unsigned logged = (unsigned)-1;
    if (logged != phase) {
        static const int expected[] = {0,0,1,1,0,1,1,0,1,0,1,1,1,0,1,0,0,0,1,1,0,0,0};
        if (logged != (unsigned)-1) {
            int previous = logged % (sizeof expected / sizeof expected[0]);
            if (us_picking() != expected[previous]) ESP_LOGE("seq_ui_bench", "FAIL phase %u: picking=%d expected=%d", logged, us_picking(), expected[previous]);
            else ESP_LOGI("seq_ui_bench", "PASS phase %u", logged);
        }
        ESP_LOGI("seq_ui_bench", "phase %u: %s; linked=%d tracks=%x len=%u locks=%u", phase, taps[i].name,
                 pl_model_linked(s_model, ms), s_model->seq_have, s_model->seq[0].len[0], s_model->seq_nlocks[0][0]);
        logged = phase;
    }
    *x = taps[i].x; *y = taps[i].y;
    if (taps[i].n) {
        int w, h;
        pl_pick_rect(taps[i].n, taps[i].index, x, y, &w, &h);
        *x += w / 2; *y += h / 2;
    }
    *down = (ms - 5000) % 2000 < 80;
}
#endif

void app_main(void)
{
    sys_cfg_init();
    // Причина прошлого сброса в NVS: brownout на старте WiFi теряет лог, а после
    // повторного включения видно, что именно сбросило панель.
    ESP_LOGI("panel", "boot: reset %d, previous reset %d, mode tries %d",
             (int)esp_reset_reason(), sys_cfg_last_reset(), sys_cfg_mode_try());
    sys_cfg_last_reset_set((int)esp_reset_reason());
    // Какой WiFi-режим просят флаги: RTC (кнопка настроек) и NVS (агент, одна попытка).
    int want_ota = sys_ota_flag_consume() || sys_cfg_ota_boot();
#if !defined(UI_BENCH) && !defined(SEQ_UI_BENCH) && !defined(PETRI_BENCH)
    int want_agent = sys_agent_flag() || sys_cfg_agent_boot() || sys_cfg_agent_once();
#else
    int want_agent = 0;
#endif
    // Предел попыток: brownout на старте WiFi перезагружает панель, NVS-флаг снова ведет
    // в тот же режим. Исчерпали попытки - отступаем в обычный UI, а не крутимся в петле.
    if (want_ota || want_agent) {
        int tries = sys_cfg_mode_try();
        if (pl_bootmode_try(tries) == PL_BOOTMODE_FALLBACK) {
            ESP_LOGE("panel", "wifi mode failed %d times, booting normal UI", tries);
            sys_cfg_mode_try_set(0);
            sys_ota_clear_flag();
            sys_agent_clear_flag();
            sys_cfg_agent_boot_set(0);
            want_ota = 0;
            want_agent = 0;
        } else {
            sys_cfg_mode_try_set(tries + 1);
        }
    }

    // Сетки чашки - до буферов экрана: после UI во внутренней RAM уже нет двух кусков по 18,4 КБ.
    // В OTA/AGENT не резервируем: там внутренняя RAM нужна WiFi.
#ifndef PETRI_BENCH
    if (!want_ota && !want_agent) {
        petri_task_reserve();
    }
#endif
    ESP_ERROR_CHECK(display_start());
    if (want_ota || want_agent) {
        display_backlight_off(); // WiFi-режим: пока не поднялся, подсветка не ест 5 В
        display_panel_on(0);     // и панель погашена, чтобы не светить статусом
    } else {
        display_set_backlight(sys_cfg_backlight());
    }

    if (want_ota) {
        ota_mode_run();
        return;
    }
#if !defined(UI_BENCH) && !defined(SEQ_UI_BENCH) && !defined(PETRI_BENCH)
    // AGENT раньше аварийного удержания: палец еще лежит на кнопке после перезагрузки,
    // иначе AGENT MODE превращался бы в OTA. На питании аварийный вход оставляем.
    if (want_agent) {
        if (esp_reset_reason() == ESP_RST_POWERON && ota_boot_hold_check()) {
            ota_mode_run();
            return;
        }
        agent_mode_run();
        return;
    }
#endif
    if (ota_boot_hold_check()) {
        petri_task_release(); // палец на старте: OTA нужна внутренняя RAM, чашка подождёт
        ota_mode_run();
        return;
    }
    ESP_ERROR_CHECK(link_start());
    s_model = heap_caps_calloc(1, sizeof *s_model, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_ERROR_CHECK(s_model ? ESP_OK : ESP_ERR_NO_MEM);
    pl_model_init(s_model);
    pstore_init(); // до ui_start: активный проект из NVS сверяется с записанными слотами
    ui_start();
#ifdef PETRI_BENCH
    petri_bench_start();
#else
    petri_task_start(s_model);
#endif
    ESP_LOGI("panel", "ready");
    TickType_t wake = xTaskGetTickCount();
    int64_t step_us = 0, step_max = 0;
    int steps = 0;
    uint32_t stats_ms = 0;
    int ota_confirmed = 0;
    for (;;) {
        uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (!ota_confirmed && ms >= 2000) {
            ota_confirmed = 1;
            sys_ota_mark_valid();
        }
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        int n_touch = display_touch2(&x1, &y1, &x2, &y2);
        int down = n_touch > 0;
#ifdef UI_BENCH
        ui_bench_touch(ms, &down, &x1, &y1);
        n_touch = down ? 1 : 0;
#endif
        link_poll(s_model, ms);
#ifdef SEQ_UI_BENCH
        seq_ui_bench(ms, &down, &x1, &y1);
        n_touch = down ? 1 : 0;
#endif
        int64_t t0 = esp_timer_get_time();
        ui_step2(s_model, n_touch, x1, y1, x2, y2, ms);
        int64_t dt = esp_timer_get_time() - t0;
        step_us += dt;
        step_max = dt > step_max ? dt : step_max;
        steps++;
        if (ms - stats_ms >= 10000) {
            int f = 0, mean = 0, worst = 0;
#ifndef UI_BENCH
            display_stats(&f, &mean, &worst);
#endif
            ESP_LOGI("panel", "10 s: frames %d, redraw mean %d worst %d us; ui step mean %lld worst %lld us; touch %d",
                     f, mean, worst, step_us / steps, step_max, down);
            int sc[8];
            display_scan_stats(sc);
            ESP_LOGI("panel", "scan: vsync period %d us, late %d (worst %d, over 300 us: %d); frame copy period %d us, "
                     "late %d (worst %d, over 300 us: %d)", sc[0], sc[1], sc[2], sc[3], sc[4], sc[5], sc[6], sc[7]);
            stats_ms = ms;
            step_us = step_max = 0;
            steps = 0;
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(STEP_MS));
    }
}
