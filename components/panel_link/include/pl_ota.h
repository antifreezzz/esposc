#pragma once
#include <stddef.h>
#include <stdint.h>

#include "pl_proto.h"

// Протокол передачи прошивки по UART (панель -> синт в режиме OTA) и разбор заголовков образа ESP-IDF.
// CRC-32 здесь служит только для контроля целостности кадров и образа при передаче по UART, без шифрования.

#define PL_SYNTH_OTA_MAX 0xF0000u // размер каждого слота синта в partitions.csv
#define PL_UOTA_SYNC0 0x55u
#define PL_UOTA_SYNC1 0xAAu
#define PL_UOTA_CHUNK 2048u
#define PL_UOTA_HDR_LEN 10u
#define PL_UOTA_CRC_LEN 4u
#define PL_UOTA_OVERHEAD (PL_UOTA_HDR_LEN + PL_UOTA_CRC_LEN)
#define PL_UOTA_FRAME_MAX (PL_UOTA_OVERHEAD + PL_UOTA_CHUNK)

enum {
    PL_UOTA_PING = 1,
    PL_UOTA_BEGIN = 2,
    PL_UOTA_DATA = 3,
    PL_UOTA_END = 4,
    PL_UOTA_ABORT = 5,
    PL_UOTA_ACK = 0x80,
    PL_UOTA_NAK = 0x81,
};

enum {
    PL_UOTA_ERR_SIZE = 1,
    PL_UOTA_ERR_OFFSET = 2,
    PL_UOTA_ERR_FLASH = 3,
    PL_UOTA_ERR_CRC = 4,
    PL_UOTA_ERR_VERIFY = 5,
    PL_UOTA_ERR_STATE = 6,
};

typedef struct {
    uint8_t buf[PL_UOTA_FRAME_MAX + 1];
    size_t n;
    size_t used;
} pl_ota_rx_t;

// Стандартная контрольная сумма IEEE 802.3 CRC-32 (начальное значение init при первом вызове = 0).
uint32_t pl_ota_crc32(uint32_t init, const uint8_t *buf, size_t len);

// Упаковка кадра UART-OTA в out; возвращает длину или 0 при ошибке буфера/длины.
size_t pl_ota_encode(uint8_t cmd, uint32_t arg, const void *payload, uint16_t len, uint8_t *out, size_t out_cap);

void pl_ota_rx_init(pl_ota_rx_t *r);
int pl_ota_rx_feed(pl_ota_rx_t *r, uint8_t byte, uint8_t *cmd, uint32_t *arg, const uint8_t **payload, uint16_t *len);
int pl_ota_rx_next(pl_ota_rx_t *r, uint8_t *cmd, uint32_t *arg, const uint8_t **payload, uint16_t *len);
// Сбросить один байт из буфера приёма: потерянный на линии байт не должен держать разбор до таймаута.
void pl_ota_rx_drop_byte(pl_ota_rx_t *r);

// Проверка заголовка бинарника ESP-IDF (0xE9 + esp_app_desc_t по смещению 32): ожидаемое имя проекта, версия.
int pl_ota_check_image(const uint8_t *hdr, size_t len, const char *expected_proj, char ver_out[PL_VER_LEN],
                       char got_proj_out[32]);

// Декодирование application/x-www-form-urlencoded ('+' -> ' ', %XX -> байт); всегда ставит NUL при out_cap > 0.
size_t pl_ota_url_decode(const char *in, size_t in_len, char *out, size_t out_cap);
