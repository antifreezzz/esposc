#include "synth_ota.h"

#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pl_ota.h"

#define PORT UART_NUM_1
#define PIN_TX 17
#define PIN_RX 18
#define BAUD 1000000
#define OTA_RTC_MAGIC 0x4F544131u
#define OTA_IDLE_TIMEOUT_US (60LL * 1000000LL)

static const char *TAG = "synth_ota";

// Флаг переживает программный перезапуск (esp_restart), но пропадает при снятии питания.
RTC_NOINIT_ATTR static uint32_t s_ota_magic;
RTC_NOINIT_ATTR static uint32_t s_ota_inv;

static void send_reply(uint8_t *tx_buf, uint8_t cmd, uint32_t arg)
{
    size_t n = pl_ota_encode(cmd, arg, NULL, 0, tx_buf, PL_UOTA_FRAME_MAX);
    if (n > 0) {
        uart_write_bytes(PORT, tx_buf, n);
    }
}

int synth_ota_check_and_run(void)
{
    int triggered = (esp_reset_reason() == ESP_RST_SW && s_ota_magic == OTA_RTC_MAGIC && s_ota_inv == ~OTA_RTC_MAGIC);
    s_ota_magic = 0;
    s_ota_inv = 0;
    if (!triggered) {
        return 0;
    }

    ESP_LOGI(TAG, "entering UART OTA receiver mode");
    const uart_config_t cfg = {
        .baud_rate = BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    if (uart_driver_install(PORT, 8192, 1024, 0, NULL, 0) != ESP_OK || uart_param_config(PORT, &cfg) != ESP_OK ||
        uart_set_pin(PORT, PIN_TX, PIN_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        ESP_LOGE(TAG, "uart init failed, rebooting");
        esp_restart();
        return 1;
    }
    gpio_pullup_en(PIN_RX);

    pl_ota_rx_t *rx = calloc(1, sizeof *rx);
    uint8_t *tx_buf = malloc(PL_UOTA_FRAME_MAX);
    if (!rx || !tx_buf) {
        ESP_LOGE(TAG, "no mem for OTA buffers, rebooting");
        free(rx);
        free(tx_buf);
        esp_restart();
        return 1;
    }
    pl_ota_rx_init(rx);

    const esp_partition_t *next_part = esp_ota_get_next_update_partition(NULL);
    uint32_t limit = next_part ? next_part->size : 0;
    if (limit > PL_SYNTH_OTA_MAX) limit = PL_SYNTH_OTA_MAX;
    esp_ota_handle_t handle = 0;
    int active = 0;
    int done = 0;
    uint32_t expected_off = 0;
    uint32_t total_size = 0;
    uint32_t img_crc = 0;
    int64_t last_rx_us = esp_timer_get_time();
    // После перезапуска панели обычные PL_HELLO идут и при прерванной прошивке.
    // Они не должны удерживать синт в загрузчике. Для ресинхронизации нужен отдельный таймер.
    int64_t last_ota_us = last_rx_us;
    int64_t done_at_us = 0;

    uint8_t buf[256];
    for (;;) {
        int n = uart_read_bytes(PORT, buf, sizeof buf, pdMS_TO_TICKS(50));
        int64_t now_us = esp_timer_get_time();
        if (n > 0) {
            last_rx_us = now_us;
        }
        // Потерянный на линии байт держит разбор до конца кадра: раз в 150 мс без приёма
        // сбрасываем первый байт буфера, чтобы разбор нашёл следующий sync.
        int resync = 0;
        if (n == 0 && rx->n > 0 && now_us - last_rx_us >= 150000) {
            pl_ota_rx_drop_byte(rx);
            last_rx_us = now_us;
            resync = 1;
        }
        int k = 0;
        for (;;) {
            uint8_t cmd = 0;
            uint32_t arg = 0;
            const uint8_t *pl = NULL;
            uint16_t len = 0;
            int got;
            if (k < n) {
                got = pl_ota_rx_feed(rx, buf[k++], &cmd, &arg, &pl, &len);
            } else if (resync) {
                got = pl_ota_rx_next(rx, &cmd, &arg, &pl, &len);
                if (!got) {
                    resync = 0;
                    break;
                }
            } else {
                break;
            }
            while (got) {
                last_ota_us = now_us;
                if (cmd == PL_UOTA_PING) {
                    if (next_part) {
                        send_reply(tx_buf, PL_UOTA_ACK, limit);
                    } else {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_FLASH);
                    }
                } else if (cmd == PL_UOTA_BEGIN) {
                    if (active) {
                        esp_ota_abort(handle);
                        active = 0;
                    }
                    if (!next_part || arg <= 288u || arg > limit) {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_SIZE);
                    } else {
                        esp_err_t err = esp_ota_begin(next_part, OTA_WITH_SEQUENTIAL_WRITES, &handle);
                        if (err != ESP_OK) {
                            ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
                            send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_FLASH);
                        } else {
                            active = 1;
                            expected_off = 0;
                            total_size = arg;
                            img_crc = 0;
                            ESP_LOGI(TAG, "begin %lu bytes -> %s", (unsigned long)total_size, next_part->label);
                            send_reply(tx_buf, PL_UOTA_ACK, 0);
                        }
                    }
                } else if (cmd == PL_UOTA_DATA) {
                    if (!active) {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_STATE);
                    } else if (arg < expected_off) {
                        // Повтор чанка после потерянного ACK: повторно во флэш не пишем.
                        send_reply(tx_buf, PL_UOTA_ACK, expected_off);
                    } else if (arg == expected_off && len > 0 && expected_off + len <= total_size) {
                        if (expected_off == 0 && len < 112u) {
                            // Первый чанк обязан нести заголовок образа: короткий не пишем.
                            ESP_LOGE(TAG, "first OTA chunk too short: %u bytes", (unsigned)len);
                            esp_ota_abort(handle);
                            active = 0;
                            send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_VERIFY);
                        } else if (expected_off == 0 && !pl_ota_check_image(pl, len, "esposc", NULL, NULL)) {
                            ESP_LOGE(TAG, "invalid synth image header");
                            esp_ota_abort(handle);
                            active = 0;
                            send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_VERIFY);
                        } else {
                            esp_err_t err = esp_ota_write(handle, pl, len);
                            if (err != ESP_OK) {
                                ESP_LOGE(TAG, "esp_ota_write failed at %lu: %s", (unsigned long)expected_off,
                                         esp_err_to_name(err));
                                esp_ota_abort(handle);
                                active = 0;
                                send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_FLASH);
                            } else {
                                img_crc = pl_ota_crc32(img_crc, pl, len);
                                expected_off += len;
                                send_reply(tx_buf, PL_UOTA_ACK, expected_off);
                            }
                        }
                    } else {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_OFFSET);
                    }
                } else if (cmd == PL_UOTA_END) {
                    if (done) {
                        // Панель не дождалась ACK и повторила END: отвечаем ещё раз, перезагрузка по таймеру.
                        send_reply(tx_buf, PL_UOTA_ACK, expected_off);
                    } else if (!active) {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_STATE);
                    } else if (expected_off != total_size) {
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_OFFSET);
                    } else if (img_crc != arg) {
                        ESP_LOGE(TAG, "image crc mismatch: got 0x%08lx want 0x%08lx", (unsigned long)img_crc,
                                 (unsigned long)arg);
                        esp_ota_abort(handle);
                        active = 0;
                        send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_CRC);
                    } else {
                        esp_err_t err = esp_ota_end(handle);
                        if (err != ESP_OK) {
                            active = 0;
                            ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
                            send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_VERIFY);
                        } else {
                            err = esp_ota_set_boot_partition(next_part);
                            if (err != ESP_OK) {
                                active = 0;
                                ESP_LOGE(TAG, "set boot partition failed: %s", esp_err_to_name(err));
                                send_reply(tx_buf, PL_UOTA_NAK, PL_UOTA_ERR_FLASH);
                            } else {
                                ESP_LOGI(TAG, "OTA ok, rebooting into %s", next_part->label);
                                send_reply(tx_buf, PL_UOTA_ACK, total_size);
                                active = 0;
                                done = 1;
                                done_at_us = esp_timer_get_time();
                            }
                        }
                    }
                } else if (cmd == PL_UOTA_ABORT) {
                    if (active) {
                        esp_ota_abort(handle);
                        active = 0;
                    }
                    send_reply(tx_buf, PL_UOTA_ACK, 0);
                    uart_wait_tx_done(PORT, pdMS_TO_TICKS(200));
                    vTaskDelay(pdMS_TO_TICKS(50));
                    esp_restart();
                }
                got = pl_ota_rx_next(rx, &cmd, &arg, &pl, &len);
            }
        }
        // Пока образ уже принят, даём панели 300 мс на повтор END, затем перезагружаемся.
        if (done && now_us - done_at_us >= 300000) {
            uart_wait_tx_done(PORT, pdMS_TO_TICKS(200));
            esp_restart();
        }
        if (!done && esp_timer_get_time() - last_ota_us > OTA_IDLE_TIMEOUT_US) {
            ESP_LOGW(TAG, "UART OTA idle timeout, rebooting to synth");
            if (active) {
                esp_ota_abort(handle);
            }
            esp_restart();
        }
    }
}

void synth_ota_request_reboot(void)
{
    ESP_LOGI(TAG, "rebooting into UART OTA mode");
    s_ota_magic = OTA_RTC_MAGIC;
    s_ota_inv = ~OTA_RTC_MAGIC;
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_restart();
}

int synth_ota_is_pending(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) {
        return 0;
    }
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        return 1;
    }
    return 0;
}

int synth_ota_mark_valid(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) {
        return 0;
    }
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &st) != ESP_OK || st != ESP_OTA_IMG_PENDING_VERIFY) {
        return 0;
    }
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mark valid failed: %s", esp_err_to_name(err));
        return 0;
    }
    ESP_LOGI(TAG, "marked %s valid", running->label);
    return 1;
}

void synth_ota_fill_sys_info(pl_sys_info_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->slot = 0xFF;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running) {
        if (running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0) {
            out->slot = 0;
        } else if (running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) {
            out->slot = 1;
        }
        esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
        if (esp_ota_get_state_partition(running, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
            out->pending = 1;
        }
    }
    const esp_app_desc_t *desc = esp_app_get_description();
    if (desc) {
        size_t n = strnlen(desc->version, sizeof out->ver - 1);
        memcpy(out->ver, desc->version, n);
        out->ver[n] = '\0';
    }
}
