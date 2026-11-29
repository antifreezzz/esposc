#include "pl_logbuf.h"

#include <string.h>

void pl_logbuf_init(pl_logbuf_t *b, uint8_t *buf, size_t cap)
{
    if (!b) {
        return;
    }
    b->buf = buf;
    b->cap = buf ? cap : 0;
    b->head = 0;
    b->len = 0;
    b->dropped = 0;
}

size_t pl_logbuf_write(pl_logbuf_t *b, const void *data, size_t len)
{
    if (!b || !b->buf || b->cap == 0 || !data || len == 0) {
        return 0;
    }
    const uint8_t *src = (const uint8_t *)data;

    // Слишком длинная запись: в кольце остается только хвост.
    if (len >= b->cap) {
        b->dropped += (uint32_t)(len - b->cap);
        src += len - b->cap;
        len = b->cap;
        b->head = 0;
        b->len = 0;
    } else if (b->len + len > b->cap) {
        size_t need = b->len + len - b->cap;
        b->head = (b->head + need) % b->cap;
        b->len -= need;
        b->dropped += (uint32_t)need;
    }

    size_t tail = (b->head + b->len) % b->cap;
    size_t first = b->cap - tail;
    if (first > len) {
        first = len;
    }
    memcpy(b->buf + tail, src, first);
    if (len > first) {
        memcpy(b->buf, src + first, len - first);
    }
    b->len += len;
    return len;
}

size_t pl_logbuf_read(pl_logbuf_t *b, void *out, size_t cap)
{
    if (!b || !b->buf || b->len == 0 || !out || cap == 0) {
        return 0;
    }
    size_t n = b->len < cap ? b->len : cap;
    size_t first = b->cap - b->head;
    if (first > n) {
        first = n;
    }
    memcpy(out, b->buf + b->head, first);
    if (n > first) {
        memcpy((uint8_t *)out + first, b->buf, n - first);
    }
    b->head = (b->head + n) % b->cap;
    b->len -= n;
    return n;
}

size_t pl_logbuf_used(const pl_logbuf_t *b)
{
    return b ? b->len : 0;
}

uint32_t pl_logbuf_dropped(const pl_logbuf_t *b)
{
    return b ? b->dropped : 0;
}
