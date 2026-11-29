#include "pl_log.h"

#include <string.h>

size_t pl_log_pack(const char *text, size_t len, uint8_t out[PL_LOG_CHUNK])
{
    size_t n = len > PL_LOG_TEXT_MAX ? PL_LOG_TEXT_MAX : len;
    memset(out, 0, PL_LOG_CHUNK);
    out[0] = (uint8_t)n;
    if (n > 0 && text) {
        memcpy(out + 1, text, n);
    }
    return n;
}

size_t pl_log_unpack(const uint8_t *payload, size_t len, char *out, size_t cap)
{
    size_t n = 0;
    if (payload && len > 0) {
        n = payload[0];
        if (n > PL_LOG_TEXT_MAX) {
            n = PL_LOG_TEXT_MAX;
        }
        if (n > len - 1) {
            n = len - 1;
        }
    }
    if (out && cap > 0) {
        size_t copy = n < cap - 1 ? n : cap - 1;
        if (copy > 0) {
            memcpy(out, payload + 1, copy);
        }
        out[copy] = '\0';
    }
    return n;
}
