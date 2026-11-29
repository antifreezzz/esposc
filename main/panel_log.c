#include "panel_log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include "pl_logbuf.h"

#define LOG_RING_BYTES (16 * 1024)
#define LOG_LINE_MAX 256

static const char *TAG = "panel_log";
static pl_logbuf_t s_ring;
static uint8_t *s_mem;
static vprintf_like_t s_orig;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static int s_started;

static int log_hook(const char *fmt, va_list args)
{
    char line[LOG_LINE_MAX];
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(line, sizeof line, fmt, copy);
    va_end(copy);

    vprintf_like_t orig = s_orig;
    int ret = orig ? orig(fmt, args) : vprintf(fmt, args);

    if (n > 0 && s_mem) {
        size_t len = (size_t)n < sizeof line ? (size_t)n : sizeof line - 1;
        portENTER_CRITICAL(&s_lock);
        pl_logbuf_write(&s_ring, line, len);
        portEXIT_CRITICAL(&s_lock);
    }
    return ret;
}

void panel_log_start(void)
{
    if (s_started) {
        return;
    }
    s_mem = heap_caps_malloc(LOG_RING_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_mem) {
        ESP_LOGW(TAG, "no PSRAM for log ring, bridge off");
        return;
    }
    pl_logbuf_init(&s_ring, s_mem, LOG_RING_BYTES);
    s_started = 1;
    s_orig = esp_log_set_vprintf(log_hook);
    ESP_LOGI(TAG, "log bridge on, ring %d bytes", LOG_RING_BYTES);
}

size_t panel_log_read(void *out, size_t cap)
{
    if (!s_started) {
        return 0;
    }
    portENTER_CRITICAL(&s_lock);
    size_t n = pl_logbuf_read(&s_ring, out, cap);
    portEXIT_CRITICAL(&s_lock);
    return n;
}

size_t panel_log_used(void)
{
    if (!s_started) {
        return 0;
    }
    portENTER_CRITICAL(&s_lock);
    size_t n = pl_logbuf_used(&s_ring);
    portEXIT_CRITICAL(&s_lock);
    return n;
}

uint32_t panel_log_dropped(void)
{
    if (!s_started) {
        return 0;
    }
    portENTER_CRITICAL(&s_lock);
    uint32_t n = pl_logbuf_dropped(&s_ring);
    portEXIT_CRITICAL(&s_lock);
    return n;
}
