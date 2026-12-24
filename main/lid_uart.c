#include "lid_uart.h"

#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define LID_UART_NUM   UART_NUM_2
#define LID_PIN_A      7
#define LID_PIN_B      15
#define LID_UART_BAUD  115200
#define LID_QUEUE_LEN  32
#define LID_LINE_MAX   128

static const char *TAG = "lid";
static QueueHandle_t s_q;
static volatile int s_online;
static TickType_t s_last_rx;
static int s_rx_pin = LID_PIN_A;
static int s_tx_pin = LID_PIN_B;

// Диагностика входа до маппинга. Счётчики читает и меняет только задача UART.
static struct {
    unsigned plus[3], minus[3], down[3], up[3];
    unsigned keys, states, held, drops, losses;
} stats;

static void log_inputs(void)
{
    ESP_LOGI(TAG, "online=%d STATE=%u SW=%x K=%u drops=%u losses=%u", s_online, stats.states, stats.held,
             stats.keys, stats.drops, stats.losses);
    ESP_LOGI(TAG, "E1 +%u -%u B1 %u/%u | E2 +%u -%u B2 %u/%u | E3 +%u -%u B3 %u/%u",
             stats.plus[0], stats.minus[0], stats.down[0], stats.up[0],
             stats.plus[1], stats.minus[1], stats.down[1], stats.up[1],
             stats.plus[2], stats.minus[2], stats.down[2], stats.up[2]);
}

static void push_ev(uint8_t type, int id, int val)
{
    if (!s_q) {
        return;
    }
    if (val < -127) {
        val = -127;
    } else if (val > 127) {
        val = 127;
    }
    if (type == LID_EV_ENC) {
        if (val > 0) stats.plus[id - 1] += val;
        else stats.minus[id - 1] += -val;
    } else if (type == LID_EV_BTN) {
        if (val) stats.down[id - 1]++;
        else stats.up[id - 1]++;
    } else if (val) {
        stats.keys++;
    }
    lid_ev_t ev = {.type = type, .id = (uint8_t)id, .val = (int8_t)val};
    if (xQueueSend(s_q, &ev, 0) != pdTRUE) stats.drops++;
}

static void parse_line(const char *line)
{
    if (!line[0]) {
        return;
    }
    if (strncmp(line, "STATE ", 6) == 0) {
        char *end;
        long keys = strtol(line + 6, &end, 16);
        if (end == line + 6 || *end != ' ' || keys < 0 || keys > 4095) return;
        char *b = end + 1;
        long btn = strtol(b, &end, 16);
        if (end == b || *end || btn < 0 || btn > 7) return;
        stats.states++;
        stats.held = btn;
        lid_ev_t ev = {.type = LID_EV_STATE, .keys = keys, .id = btn};
        if (xQueueSend(s_q, &ev, 0) != pdTRUE) stats.drops++;
        s_online = 1;
        return;
    }
    if (strncmp(line, "READY", 5) == 0 || strncmp(line, "PONG", 4) == 0) {
        s_online = 1;
        ESP_LOGI(TAG, "RP2040 online (RX=%d TX=%d): %s", s_rx_pin, s_tx_pin, line);
        return;
    }
    if (strncmp(line, "SAFE_MODE", 9) == 0) {
        s_online = 1;
        ESP_LOGW(TAG, "RP2040 safe mode: %s", line);
        return;
    }
    char kind = line[0];
    if ((kind == 'K' || kind == 'B' || kind == 'E') && line[1] == ' ') {
        char *p1 = NULL;
        long id = strtol(line + 2, &p1, 10);
        if (!p1 || *p1 != ' ') {
            return;
        }
        long val = strtol(p1 + 1, NULL, 10);
        s_online = 1;
        if (kind == 'K' && id >= 1 && id <= 12) {
            push_ev(LID_EV_KEY, (int)id, val ? 1 : 0);
        } else if (kind == 'B' && id >= 1 && id <= 3) {
            push_ev(LID_EV_BTN, (int)id, val ? 1 : 0);
        } else if (kind == 'E' && id >= 1 && id <= 3 && val != 0) {
            push_ev(LID_EV_ENC, (int)id, (int)val);
        }
        return;
    }
    ESP_LOGI(TAG, "rx raw: %s", line);
}

static void lid_task(void *arg)
{
    (void)arg;
    uint8_t rx[64];
    char line[LID_LINE_MAX];
    size_t len = 0;

    static const char ping_cmd[] = "PING\n";
    uart_write_bytes(LID_UART_NUM, ping_cmd, sizeof(ping_cmd) - 1);
    TickType_t last_ping = xTaskGetTickCount();
    TickType_t last_report = last_ping;
    int tries = 1;

    for (;;) {
        // Ждём только первый байт. Короткие команды не должны ждать заполнения буфера.
        int n = uart_read_bytes(LID_UART_NUM, rx, 1, pdMS_TO_TICKS(50));
        if (n > 0) {
            int extra = uart_read_bytes(LID_UART_NUM, rx + 1, sizeof(rx) - 1, 0);
            if (extra > 0) n += extra;
            s_last_rx = xTaskGetTickCount();
            if (!s_online) {
                ESP_LOGD(TAG, "rx %d raw bytes (first=0x%02x)", n, rx[0]);
            }
            for (int i = 0; i < n; i++) {
                char c = (char)rx[i];
                if (c == '\n') {
                    line[len] = '\0';
                    parse_line(line);
                    len = 0;
                } else if (c != '\r' && len + 1 < sizeof(line)) {
                    line[len++] = c;
                }
            }
        }
        TickType_t now = xTaskGetTickCount();
        if (now - last_report >= pdMS_TO_TICKS(10000)) {
            last_report = now;
            log_inputs();
            // Повторно запросить версию после старта моста AGENT.
            if (s_online) uart_write_bytes(LID_UART_NUM, ping_cmd, sizeof(ping_cmd) - 1);
        }
        if (s_online && now - last_ping >= pdMS_TO_TICKS(160)) {
            uart_write_bytes(LID_UART_NUM, "SYNC\n", 5);
            last_ping = now;
            if (now - s_last_rx >= pdMS_TO_TICKS(650)) {
                lid_ev_t ev = {.type=LID_EV_STATE};
                if (xQueueSend(s_q, &ev, 0)==pdTRUE) {
                    s_online = 0;
                    stats.losses++;
                    tries = 6; // после успешного обмена не переставляем линии
                }
            }
        }
        if (!s_online && tries >= 6 && now-last_ping >= pdMS_TO_TICKS(1000)) {
            uart_write_bytes(LID_UART_NUM, ping_cmd, sizeof(ping_cmd)-1);
            last_ping = now;
        }
        // Если RP2040 не отвечает, пробуем поменять TX/RX местами с полным сбросом GPIO-матрицы.
        if (!s_online && tries < 6 && (xTaskGetTickCount() - last_ping) >= pdMS_TO_TICKS(2000)) {
            if (tries == 2 || tries == 4) {
                int tmp = s_rx_pin;
                s_rx_pin = s_tx_pin;
                s_tx_pin = tmp;
                gpio_reset_pin(LID_PIN_A);
                gpio_reset_pin(LID_PIN_B);
                uart_set_pin(LID_UART_NUM, s_tx_pin, s_rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
                uart_flush_input(LID_UART_NUM);
                len = 0;
                ESP_LOGI(TAG, "no reply yet, trying RX=%d TX=%d", s_rx_pin, s_tx_pin);
            }
            uart_write_bytes(LID_UART_NUM, ping_cmd, sizeof(ping_cmd) - 1);
            last_ping = xTaskGetTickCount();
            tries++;
        }
    }
}

esp_err_t lid_uart_start(void)
{
    // Безопасная диагностика линий GPIO 7 и GPIO 15: уровни с подтяжкой вниз и тест КЗ на слабом токе (5 мА).
    gpio_config_t pc = {
        .pin_bit_mask = (1ULL << LID_PIN_A) | (1ULL << LID_PIN_B),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&pc);
    vTaskDelay(pdMS_TO_TICKS(5));
    int v7 = gpio_get_level(LID_PIN_A);
    int v15 = gpio_get_level(LID_PIN_B);

    // Тест КЗ 7 <-> 15: тянем один пин вниз слабым выходом (5 мА, open-drain) и читаем оба.
    gpio_set_drive_capability(LID_PIN_A, GPIO_DRIVE_CAP_0);
    gpio_set_drive_capability(LID_PIN_B, GPIO_DRIVE_CAP_0);

    gpio_set_direction(LID_PIN_A, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_level(LID_PIN_A, 0);
    esp_rom_delay_us(100);
    int a_lo_7 = gpio_get_level(LID_PIN_A);
    int a_lo_15 = gpio_get_level(LID_PIN_B);
    gpio_set_level(LID_PIN_A, 1);
    gpio_set_direction(LID_PIN_A, GPIO_MODE_INPUT);
    esp_rom_delay_us(100);

    gpio_set_direction(LID_PIN_B, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_level(LID_PIN_B, 0);
    esp_rom_delay_us(100);
    int b_lo_7 = gpio_get_level(LID_PIN_A);
    int b_lo_15 = gpio_get_level(LID_PIN_B);
    gpio_set_level(LID_PIN_B, 1);
    gpio_set_direction(LID_PIN_B, GPIO_MODE_INPUT);

    ESP_LOGI(TAG, "probe pd: 7=%d 15=%d | pull7_lo: 7=%d 15=%d | pull15_lo: 7=%d 15=%d",
             v7, v15, a_lo_7, a_lo_15, b_lo_7, b_lo_15);
    if ((a_lo_7 == 0 && a_lo_15 == 0) || (b_lo_7 == 0 && b_lo_15 == 0)) {
        ESP_LOGW(TAG, "SHORT DETECTED between GPIO 7 and GPIO 15!");
    }

    gpio_reset_pin(LID_PIN_A);
    gpio_reset_pin(LID_PIN_B);

    if (v15 && !v7) {
        s_rx_pin = LID_PIN_B;
        s_tx_pin = LID_PIN_A;
    } else {
        s_rx_pin = LID_PIN_A;
        s_tx_pin = LID_PIN_B;
    }

    uart_config_t cfg = {
        .baud_rate = LID_UART_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_driver_install(LID_UART_NUM, 1024, 256, 0, NULL, 0);
    if (err != ESP_OK) {
        return err;
    }
    err = uart_param_config(LID_UART_NUM, &cfg);
    if (err != ESP_OK) {
        return err;
    }
    err = uart_set_pin(LID_UART_NUM, s_tx_pin, s_rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        return err;
    }
    s_q = xQueueCreate(LID_QUEUE_LEN, sizeof(lid_ev_t));
    if (!s_q) {
        return ESP_ERR_NO_MEM;
    }
    xTaskCreatePinnedToCore(lid_task, "lid_uart", 3072, NULL, 2, NULL, 0);
    ESP_LOGI(TAG, "UART2 started (RX=%d TX=%d %d)", s_rx_pin, s_tx_pin, LID_UART_BAUD);
    return ESP_OK;
}

int lid_uart_receive(lid_ev_t *out)
{
    if (!s_q || !out) {
        return 0;
    }
    return xQueueReceive(s_q, out, 0) == pdTRUE ? 1 : 0;
}

int lid_uart_online(void)
{
    return s_online;
}
