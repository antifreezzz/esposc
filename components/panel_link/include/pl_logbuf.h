#pragma once
#include <stddef.h>
#include <stdint.h>

// Кольцо байтов для логов: новое вытесняет старое, читатель забирает сколько успел.
// Само по себе не защищено: на плате вызовы оборачивает мьютекс или критическая секция.
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t head; // индекс чтения
    size_t len;  // сколько байт лежит
    uint32_t dropped;
} pl_logbuf_t;

void pl_logbuf_init(pl_logbuf_t *b, uint8_t *buf, size_t cap);
// Вернуть число сохраненных байт (не больше cap; хвост длинной записи важнее начала).
size_t pl_logbuf_write(pl_logbuf_t *b, const void *data, size_t len);
// Вернуть число прочитанных байт, не больше cap.
size_t pl_logbuf_read(pl_logbuf_t *b, void *out, size_t cap);
size_t pl_logbuf_used(const pl_logbuf_t *b);
uint32_t pl_logbuf_dropped(const pl_logbuf_t *b);
