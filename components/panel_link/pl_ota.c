#include "pl_ota.h"

#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

uint32_t pl_ota_crc32(uint32_t init, const uint8_t *buf, size_t len)
{
    uint32_t crc = init ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

size_t pl_ota_encode(uint8_t cmd, uint32_t arg, const void *payload, uint16_t len, uint8_t *out, size_t out_cap)
{
    if (!out || len > PL_UOTA_CHUNK) {
        return 0;
    }
    if (len > 0 && !payload) {
        return 0;
    }
    size_t total = PL_UOTA_OVERHEAD + (size_t)len;
    if (out_cap < total) {
        return 0;
    }
    out[0] = PL_UOTA_SYNC0;
    out[1] = PL_UOTA_SYNC1;
    out[2] = cmd;
    out[3] = 0;
    put_le32(out + 4, arg);
    out[8] = (uint8_t)(len & 0xFFu);
    out[9] = (uint8_t)((len >> 8) & 0xFFu);
    if (len > 0) {
        memcpy(out + PL_UOTA_HDR_LEN, payload, len);
    }
    uint32_t crc = pl_ota_crc32(0, out + 2, (PL_UOTA_HDR_LEN - 2u) + (size_t)len);
    put_le32(out + PL_UOTA_HDR_LEN + len, crc);
    return total;
}

void pl_ota_rx_init(pl_ota_rx_t *r)
{
    r->n = 0;
    r->used = 0;
}

static void drop(pl_ota_rx_t *r, size_t k)
{
    if (k == 0) {
        return;
    }
    if (k >= r->n) {
        r->n = 0;
        return;
    }
    memmove(r->buf, r->buf + k, r->n - k);
    r->n -= k;
}

void pl_ota_rx_drop_byte(pl_ota_rx_t *r)
{
    if (r && r->n > 0) {
        drop(r, 1);
    }
}

static int cmd_known(uint8_t cmd)
{
    switch (cmd) {
    case PL_UOTA_PING:
    case PL_UOTA_BEGIN:
    case PL_UOTA_DATA:
    case PL_UOTA_END:
    case PL_UOTA_ABORT:
    case PL_UOTA_ACK:
    case PL_UOTA_NAK:
        return 1;
    default:
        return 0;
    }
}

int pl_ota_rx_next(pl_ota_rx_t *r, uint8_t *cmd, uint32_t *arg, const uint8_t **payload, uint16_t *len)
{
    if (r->used) {
        drop(r, r->used);
        r->used = 0;
    }
    for (;;) {
        size_t s = 0;
        while (s < r->n && r->buf[s] != PL_UOTA_SYNC0) {
            s++;
        }
        drop(r, s);
        if (r->n < 2) {
            return 0;
        }
        if (r->buf[1] != PL_UOTA_SYNC1) {
            drop(r, 1);
            continue;
        }
        if (r->n < 4) {
            return 0;
        }
        uint8_t c = r->buf[2];
        if (r->buf[3] != 0 || !cmd_known(c)) {
            drop(r, 1); // резервный байт или команда не наши: сдвигаемся на байт
            continue;
        }
        if (r->n < PL_UOTA_HDR_LEN) {
            return 0;
        }
        uint16_t plen = le16(r->buf + 8);
        if ((c != PL_UOTA_DATA && plen != 0) ||
            (c == PL_UOTA_DATA && (plen == 0 || plen > PL_UOTA_CHUNK))) {
            drop(r, 1); // длина не сходится с командой: это не наш кадр
            continue;
        }
        size_t total = PL_UOTA_OVERHEAD + (size_t)plen;
        if (r->n < total) {
            return 0;
        }
        uint32_t want = le32(r->buf + PL_UOTA_HDR_LEN + plen);
        uint32_t got = pl_ota_crc32(0, r->buf + 2, (PL_UOTA_HDR_LEN - 2u) + (size_t)plen);
        if (want == got) {
            *cmd = c;
            *arg = le32(r->buf + 4);
            *payload = plen ? (r->buf + PL_UOTA_HDR_LEN) : NULL;
            *len = plen;
            r->used = total;
            return 1;
        }
        drop(r, 1); // битый CRC: ищем следующий sync внутри буфера
    }
}

int pl_ota_rx_feed(pl_ota_rx_t *r, uint8_t byte, uint8_t *cmd, uint32_t *arg, const uint8_t **payload, uint16_t *len)
{
    if (r->used) {
        drop(r, r->used);
        r->used = 0;
    }
    if (r->n >= sizeof r->buf) {
        drop(r, 1);
    }
    r->buf[r->n++] = byte;
    return pl_ota_rx_next(r, cmd, arg, payload, len);
}

static void copy_cstr(char *dst, size_t dst_cap, const uint8_t *src, size_t src_cap)
{
    if (!dst || dst_cap == 0) {
        return;
    }
    size_t n = 0;
    while (n + 1 < dst_cap && n < src_cap && src[n] != '\0') {
        dst[n] = (char)src[n];
        n++;
    }
    dst[n] = '\0';
}

int pl_ota_check_image(const uint8_t *hdr, size_t len, const char *expected_proj, char ver_out[PL_VER_LEN],
                       char got_proj_out[32])
{
    if (ver_out) {
        ver_out[0] = '\0';
    }
    if (got_proj_out) {
        got_proj_out[0] = '\0';
    }
    if (!hdr || len < 112u) {
        return 0;
    }
    if (hdr[0] != 0xE9u || le32(hdr + 32) != 0xABCD5432u) {
        return 0;
    }
    char proj[32];
    copy_cstr(proj, sizeof proj, hdr + 32u + 48u, 32u);
    if (got_proj_out) {
        memcpy(got_proj_out, proj, sizeof proj);
    }
    if (ver_out) {
        copy_cstr(ver_out, PL_VER_LEN, hdr + 32u + 16u, 32u);
    }
    if (expected_proj && strcmp(proj, expected_proj) != 0) {
        return 0;
    }
    return 1;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

size_t pl_ota_url_decode(const char *in, size_t in_len, char *out, size_t out_cap)
{
    if (!out || out_cap == 0) {
        return 0;
    }
    size_t j = 0;
    for (size_t i = 0; i < in_len && j + 1 < out_cap; i++) {
        char c = in[i];
        if (c == '+') {
            out[j++] = ' ';
        } else if (c == '%' && i + 2 < in_len) {
            int hi = hex_val(in[i + 1]);
            int lo = hex_val(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out[j++] = (char)((hi << 4) | lo);
                i += 2;
            } else {
                out[j++] = c;
            }
        } else {
            out[j++] = c;
        }
    }
    out[j] = '\0';
    return j;
}
