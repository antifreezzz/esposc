#include "netlog.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "pl_logbuf.h"

#define NETLOG_RING (32 * 1024)
#define NETLOG_PORT 3333
#define LOG_LINE_MAX 256
#define SEND_CHUNK 1024

static const char *TAG = "netlog";
static pl_logbuf_t s_ring;
static uint8_t *s_mem;
static vprintf_like_t s_orig;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static int s_init;
static char s_p_line[LOG_LINE_MAX];
static size_t s_p_len;
static char s_s_line[LOG_LINE_MAX];
static size_t s_s_len;

// Собрать полную строку и отдать ее в кольцо одним куском с префиксом.
// Так строки панели и синта не рвутся друг другом и префикс не встает в середину.
static void line_feed_locked(const char tag[3], char *buf, size_t *used, const char *text, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        buf[(*used)++] = c;
        if (c == '\n' || *used == LOG_LINE_MAX) {
            pl_logbuf_write(&s_ring, tag, 3);
            pl_logbuf_write(&s_ring, buf, *used);
            *used = 0;
        }
    }
}

static void panel_line_feed(const char *text, size_t len)
{
    if (!s_init || !text || len == 0) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    line_feed_locked("P: ", s_p_line, &s_p_len, text, len);
    portEXIT_CRITICAL(&s_lock);
}

static int log_hook(const char *fmt, va_list args)
{
    char line[LOG_LINE_MAX];
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(line, sizeof line, fmt, copy);
    va_end(copy);

    vprintf_like_t orig = s_orig;
    int ret = orig ? orig(fmt, args) : vprintf(fmt, args);

    if (n > 0) {
        size_t len = (size_t)n < sizeof line ? (size_t)n : sizeof line - 1;
        panel_line_feed(line, len);
    }
    return ret;
}

void netlog_init(void)
{
    if (s_init) {
        return;
    }
    s_mem = heap_caps_malloc(NETLOG_RING, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_mem) {
        ESP_LOGW(TAG, "no PSRAM for log ring");
        return;
    }
    pl_logbuf_init(&s_ring, s_mem, NETLOG_RING);
    s_init = 1;
    s_orig = esp_log_set_vprintf(log_hook);
    ESP_LOGI(TAG, "network log ring %d bytes, tcp %d", NETLOG_RING, NETLOG_PORT);
}

void netlog_synth(const char *text, size_t len)
{
    if (!s_init || !text || len == 0) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    line_feed_locked("S: ", s_s_line, &s_s_len, text, len);
    portEXIT_CRITICAL(&s_lock);
}

static size_t ring_take(uint8_t *buf, size_t cap)
{
    portENTER_CRITICAL(&s_lock);
    size_t n = pl_logbuf_read(&s_ring, buf, cap);
    portEXIT_CRITICAL(&s_lock);
    return n;
}

static void client_close(int fd)
{
    shutdown(fd, SHUT_RDWR);
    close(fd);
}

static void server_task(void *arg)
{
    (void)arg;
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (srv < 0) {
        ESP_LOGE(TAG, "socket: %s", strerror(errno));
        vTaskDelete(NULL);
        return;
    }
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(NETLOG_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) < 0 || listen(srv, 1) < 0) {
        ESP_LOGE(TAG, "bind/listen: %s", strerror(errno));
        close(srv);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "log server ready on tcp %d", NETLOG_PORT);

    for (;;) {
        struct sockaddr_in peer;
        socklen_t plen = sizeof peer;
        int c = accept(srv, (struct sockaddr *)&peer, &plen);
        if (c < 0) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        struct timeval tv = {.tv_sec = 2, .tv_usec = 0};
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        int one = 1;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        setsockopt(c, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
        ESP_LOGI(TAG, "log client connected");

        uint8_t buf[SEND_CHUNK];
        size_t n;
        // Сначала хвост, накопленный до подключения.
        while ((n = ring_take(buf, sizeof buf)) > 0) {
            size_t off = 0;
            int bad = 0;
            while (off < n) {
                int r = send(c, buf + off, n - off, 0);
                if (r <= 0) {
                    bad = 1;
                    break;
                }
                off += (size_t)r;
            }
            if (bad) {
                break;
            }
        }
        // Дальше - живой поток.
        for (;;) {
            n = ring_take(buf, sizeof buf);
            if (n == 0) {
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            size_t off = 0;
            int bad = 0;
            while (off < n) {
                int r = send(c, buf + off, n - off, 0);
                if (r <= 0) {
                    bad = 1;
                    break;
                }
                off += (size_t)r;
            }
            if (bad) {
                break;
            }
        }
        ESP_LOGW(TAG, "log client disconnected");
        client_close(c);
    }
}

void netlog_start_server(void)
{
    if (!s_init) {
        return;
    }
    if (xTaskCreatePinnedToCore(server_task, "netlog", 4096, NULL, 3, NULL, 0) != pdPASS) {
        ESP_LOGE(TAG, "no task for log server");
    }
}
