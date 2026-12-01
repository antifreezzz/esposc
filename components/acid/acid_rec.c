#include "acid_rec.h"

#include <stdio.h>
#include <string.h>

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

int acid_rec_ring_init(acid_rec_ring_t *r, uint8_t *buf, uint32_t cap_bytes)
{
    if (!r || !buf || cap_bytes < 16 || (cap_bytes & (cap_bytes - 1)) != 0) {
        return 0;
    }
    r->buf = buf;
    r->cap = cap_bytes;
    r->mask = cap_bytes - 1;
    r->wr = 0;
    r->rd = 0;
    r->drops = 0;
    return 1;
}

void acid_rec_ring_reset(acid_rec_ring_t *r)
{
    if (!r) {
        return;
    }
    __atomic_store_n(&r->wr, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&r->rd, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&r->drops, 0, __ATOMIC_RELAXED);
}

uint32_t acid_rec_ring_used(const acid_rec_ring_t *r)
{
    uint32_t wr = __atomic_load_n(&r->wr, __ATOMIC_ACQUIRE);
    uint32_t rd = __atomic_load_n(&r->rd, __ATOMIC_ACQUIRE);
    return wr - rd;
}

uint32_t acid_rec_ring_free(const acid_rec_ring_t *r)
{
    return r->cap - acid_rec_ring_used(r);
}

int acid_rec_ring_push(acid_rec_ring_t *r, const int16_t *pcm, size_t frames)
{
    size_t bytes = frames * 4;
    if (bytes == 0) {
        return 1;
    }
    uint32_t wr = __atomic_load_n(&r->wr, __ATOMIC_RELAXED);
    uint32_t rd = __atomic_load_n(&r->rd, __ATOMIC_ACQUIRE);
    if (bytes > r->cap - (wr - rd)) {
        __atomic_fetch_add(&r->drops, 1, __ATOMIC_RELAXED);
        return 0;
    }
    const uint8_t *src = (const uint8_t *)pcm;
    uint32_t pos = wr & r->mask;
    uint32_t first = r->cap - pos;
    if (first > bytes) {
        first = (uint32_t)bytes;
    }
    memcpy(r->buf + pos, src, first);
    if (bytes > first) {
        memcpy(r->buf, src + first, bytes - first);
    }
    __atomic_store_n(&r->wr, wr + (uint32_t)bytes, __ATOMIC_RELEASE);
    return 1;
}

size_t acid_rec_ring_peek(const acid_rec_ring_t *r, const uint8_t **ptr, size_t max_bytes)
{
    uint32_t wr = __atomic_load_n(&r->wr, __ATOMIC_ACQUIRE);
    uint32_t rd = __atomic_load_n(&r->rd, __ATOMIC_RELAXED);
    uint32_t avail = wr - rd;
    if (avail == 0 || max_bytes == 0) {
        if (ptr) {
            *ptr = NULL;
        }
        return 0;
    }
    uint32_t pos = rd & r->mask;
    uint32_t n = r->cap - pos;
    if (n > avail) {
        n = avail;
    }
    if (n > max_bytes) {
        n = (uint32_t)max_bytes;
    }
    if (ptr) {
        *ptr = r->buf + pos;
    }
    return n;
}

void acid_rec_ring_consume(acid_rec_ring_t *r, size_t n)
{
    uint32_t rd = __atomic_load_n(&r->rd, __ATOMIC_RELAXED);
    __atomic_store_n(&r->rd, rd + (uint32_t)n, __ATOMIC_RELEASE);
}

void acid_rec_wav_header(uint8_t hdr[ACID_REC_WAV_HDR_SIZE], uint32_t sample_rate, uint32_t data_bytes)
{
    memcpy(hdr + 0, "RIFF", 4);
    wr32(hdr + 4, 36 + data_bytes);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    wr32(hdr + 16, 16);              // размер секции fmt
    wr16(hdr + 20, 1);               // PCM
    wr16(hdr + 22, 2);               // стерео
    wr32(hdr + 24, sample_rate);     // частота
    wr32(hdr + 28, sample_rate * 4); // байт/с
    wr16(hdr + 32, 4);               // block align (2 * 2)
    wr16(hdr + 34, 16);              // бит на сэмпл
    memcpy(hdr + 36, "data", 4);
    wr32(hdr + 40, data_bytes);
}

int acid_rec_filename(char *out, size_t cap, int num)
{
    if (!out || cap < 12 || num < 1 || num > 999) {
        return 0;
    }
    snprintf(out, cap, "REC_%03d.WAV", num);
    return 1;
}
