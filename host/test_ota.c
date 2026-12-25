// Тесты бинарного протокола UART-OTA, CRC-32, проверки заголовка прошивки и URL-декодера.
#include "pl_ota.h"
#include "pl_proto.h"
#include "test.h"

#include <stdint.h>
#include <string.h>

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

// Кадр с произвольными полями заголовка и верным CRC: так проверяются отказы разбора.
static size_t build_frame(uint8_t cmd, uint8_t reserved, uint32_t arg, const uint8_t *payload, uint16_t len,
                          uint8_t *out)
{
    out[0] = PL_UOTA_SYNC0;
    out[1] = PL_UOTA_SYNC1;
    out[2] = cmd;
    out[3] = reserved;
    put_u32(out + 4, arg);
    put_u16(out + 8, len);
    if (len && payload) {
        memcpy(out + PL_UOTA_HDR_LEN, payload, len);
    }
    uint32_t crc = pl_ota_crc32(0, out + 2, (PL_UOTA_HDR_LEN - 2u) + (size_t)len);
    put_u32(out + PL_UOTA_HDR_LEN + len, crc);
    return PL_UOTA_OVERHEAD + len;
}

static void feed_all(pl_ota_rx_t *r, const uint8_t *buf, size_t len, int *frames, uint8_t *cmd, uint32_t *arg,
                     uint8_t *out, uint16_t *out_len)
{
    for (size_t i = 0; i < len; i++) {
        const uint8_t *pl = NULL;
        uint8_t c = 0;
        uint32_t a = 0;
        uint16_t l = 0;
        if (pl_ota_rx_feed(r, buf[i], &c, &a, &pl, &l)) {
            (*frames)++;
            *cmd = c;
            *arg = a;
            *out_len = l;
            if (l && pl) {
                memcpy(out, pl, l);
            }
            while (pl_ota_rx_next(r, &c, &a, &pl, &l)) {
                (*frames)++;
                *cmd = c;
                *arg = a;
                *out_len = l;
                if (l && pl) {
                    memcpy(out, pl, l);
                }
            }
        }
    }
}

// После обрыва панель опрашивает синт раз в полсекунды. За минуту ни один
// HELLO не должен быть принят за OTA-кадр, продлевающий ожидание прошивки.
TEST(test_ota_ignores_panel_hello)
{
    pl_ota_rx_t rx;
    pl_ota_rx_init(&rx);
    uint8_t hello[PL_FRAME_MAX], ping[PL_UOTA_FRAME_MAX], out[PL_UOTA_CHUNK], cmd = 0;
    uint32_t arg = 0;
    uint16_t len = 0;
    int frames = 0;
    size_t n = pl_encode(PL_HELLO, NULL, 0, hello);
    CHECK(n > 0);
    for (int i = 0; i < 121; ++i)
        feed_all(&rx, hello, n, &frames, &cmd, &arg, out, &len);
    CHECK(frames == 0);
    n = build_frame(PL_UOTA_PING, 0, 0, NULL, 0, ping);
    feed_all(&rx, ping, n, &frames, &cmd, &arg, out, &len);
    CHECK(frames == 1 && cmd == PL_UOTA_PING);
}

TEST(test_crc32_ieee)
{
    static const uint8_t vec[] = "123456789";
    uint32_t crc = pl_ota_crc32(0, vec, 9);
    CHECK(crc == 0xCBF43926u);
    uint32_t part = pl_ota_crc32(0, vec, 4);
    part = pl_ota_crc32(part, vec + 4, 5);
    CHECK(part == crc);
}

TEST(test_ota_frame_roundtrip_and_errors)
{
    static uint8_t payload[PL_UOTA_CHUNK];
    static uint8_t frame[PL_UOTA_FRAME_MAX];
    static uint8_t out[PL_UOTA_CHUNK];
    static pl_ota_rx_t rx;

    for (size_t i = 0; i < sizeof payload; i++) {
        payload[i] = (uint8_t)((i * 37u) ^ 0x5Au);
    }

    const uint8_t cmds[] = {PL_UOTA_PING, PL_UOTA_BEGIN, PL_UOTA_END, PL_UOTA_ABORT, PL_UOTA_ACK, PL_UOTA_NAK};
    for (size_t i = 0; i < sizeof cmds; i++) {
        size_t n = pl_ota_encode(cmds[i], 0x12345678u + (uint32_t)i, NULL, 0, frame, sizeof frame);
        CHECK(n == 14);
        pl_ota_rx_init(&rx);
        int frames = 0;
        uint8_t c = 0;
        uint32_t a = 0;
        uint16_t l = 99;
        feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
        CHECK(frames == 1 && c == cmds[i] && a == 0x12345678u + (uint32_t)i && l == 0);
    }

    // Полный чанк DATA 2048 байт.
    size_t dn = pl_ota_encode(PL_UOTA_DATA, 0x00020000u, payload, PL_UOTA_CHUNK, frame, sizeof frame);
    CHECK(dn == PL_UOTA_FRAME_MAX);
    pl_ota_rx_init(&rx);
    int frames = 0;
    uint8_t c = 0;
    uint32_t a = 0;
    uint16_t l = 0;
    feed_all(&rx, frame, dn, &frames, &c, &a, out, &l);
    CHECK(frames == 1 && c == PL_UOTA_DATA && a == 0x00020000u && l == PL_UOTA_CHUNK);
    CHECK(memcmp(out, payload, PL_UOTA_CHUNK) == 0);

    // Отказ при нехватке места в буфере или длине > PL_UOTA_CHUNK.
    CHECK(pl_ota_encode(PL_UOTA_PING, 0, NULL, 0, frame, 13) == 0);
    CHECK(pl_ota_encode(PL_UOTA_DATA, 0, payload, PL_UOTA_CHUNK + 1, frame, sizeof frame) == 0);

    // Ошибка CRC отбрасывается.
    frame[dn - 1] ^= 0x01;
    pl_ota_rx_init(&rx);
    frames = 0;
    feed_all(&rx, frame, dn, &frames, &c, &a, out, &l);
    CHECK(frames == 0);
    frame[dn - 1] ^= 0x01;

    // Ложный sync с длиной больше PL_UOTA_CHUNK и мусор перед настоящим кадром.
    uint8_t junk[] = {0x11, 0x22, 0x55, 0xAA, PL_UOTA_DATA, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x55, 0xAA, 0x01};
    size_t pn = pl_ota_encode(PL_UOTA_PING, 42, NULL, 0, frame, sizeof frame);
    pl_ota_rx_init(&rx);
    frames = 0;
    feed_all(&rx, junk, sizeof junk, &frames, &c, &a, out, &l);
    feed_all(&rx, frame, pn, &frames, &c, &a, out, &l);
    CHECK(frames == 1 && c == PL_UOTA_PING && a == 42 && l == 0);

    // Ложный sync с валидной длиной, но битым CRC, внутри которого спрятан настоящий кадр.
    uint8_t nested[64];
    nested[0] = 0x55;
    nested[1] = 0xAA;
    nested[2] = PL_UOTA_DATA;
    nested[3] = 0;
    memset(nested + 4, 0, 4);
    nested[8] = 20;
    nested[9] = 0;
    size_t nn = pl_ota_encode(PL_UOTA_ACK, 0x1000u, NULL, 0, nested + 10, sizeof nested - 10);
    // Докинем хвост мусора, чтобы длина 20 + 14 закрыла ложный кадр, и приёмник пересинхронизировался внутрь.
    memset(nested + 10 + nn, 0x77, 16);
    pl_ota_rx_init(&rx);
    frames = 0;
    feed_all(&rx, nested, 10 + nn + 16, &frames, &c, &a, out, &l);
    CHECK(frames == 1 && c == PL_UOTA_ACK && a == 0x1000u && l == 0);
}

TEST(test_ota_rejects_malformed_headers)
{
    static uint8_t frame[64];
    static uint8_t out[8];
    static pl_ota_rx_t rx;
    uint8_t payload[3] = {0x11, 0x22, 0x33};
    int frames;
    uint8_t c = 0;
    uint32_t a = 0;
    uint16_t l = 0;

    // Неизвестная команда с верным CRC отбрасывается.
    const uint8_t bad_cmds[] = {0x00, 90};
    for (size_t i = 0; i < sizeof bad_cmds; i++) {
        size_t n = build_frame(bad_cmds[i], 0, 0x11223344u, NULL, 0, frame);
        pl_ota_rx_init(&rx);
        frames = 0;
        feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
        CHECK(frames == 0);
    }

    // Ненулевой резервный байт заголовка отбрасывается.
    size_t n = build_frame(PL_UOTA_PING, 1, 0, NULL, 0, frame);
    pl_ota_rx_init(&rx);
    frames = 0;
    feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
    CHECK(frames == 0);

    // Ненулевая длина у команд без полезной нагрузки отбрасывается.
    const uint8_t zero_cmds[] = {PL_UOTA_PING, PL_UOTA_BEGIN, PL_UOTA_END, PL_UOTA_ACK, PL_UOTA_NAK};
    for (size_t i = 0; i < sizeof zero_cmds; i++) {
        n = build_frame(zero_cmds[i], 0, 0x22u, payload, sizeof payload, frame);
        pl_ota_rx_init(&rx);
        frames = 0;
        feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
        CHECK(frames == 0);
    }

    // Нулевая длина у DATA отбрасывается.
    n = build_frame(PL_UOTA_DATA, 0, 0, NULL, 0, frame);
    pl_ota_rx_init(&rx);
    frames = 0;
    feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
    CHECK(frames == 0);
}

TEST(test_ota_recovers_from_truncated_false_sync)
{
    static uint8_t frame[32];
    static uint8_t out[8];
    static pl_ota_rx_t rx;
    // Обрезанный ложный заголовок: синхронизация и DATA с началом поля arg, без полной длины.
    const uint8_t bad[] = {PL_UOTA_SYNC0, PL_UOTA_SYNC1, PL_UOTA_DATA, 0x00, 0x01, 0x02};
    int frames = 0;
    uint8_t c = 0;
    uint32_t a = 0;
    uint16_t l = 0;

    pl_ota_rx_init(&rx);
    feed_all(&rx, bad, sizeof bad, &frames, &c, &a, out, &l);
    CHECK(frames == 0);

    // Настоящий кадр сразу следом: приёмник пересинхронизируется и выдаёт PING.
    size_t n = pl_ota_encode(PL_UOTA_PING, 99, NULL, 0, frame, sizeof frame);
    feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
    CHECK(frames == 1 && c == PL_UOTA_PING && a == 99 && l == 0);
}

TEST(test_ota_drop_byte_resyncs)
{
    static uint8_t frame[32];
    static uint8_t out[8];
    static pl_ota_rx_t rx;
    // DATA обещает 200 байт, а пришло только 4: буфер ждёт недостающие байты.
    const uint8_t stuck[] = {PL_UOTA_SYNC0, PL_UOTA_SYNC1, PL_UOTA_DATA, 0x00, 0x10, 0x20, 0x30, 0x40,
                             200, 0, 0x01, 0x02, 0x03, 0x04};
    int frames = 0;
    uint8_t c = 0;
    uint32_t a = 0;
    uint16_t l = 0;

    pl_ota_rx_init(&rx);
    feed_all(&rx, stuck, sizeof stuck, &frames, &c, &a, out, &l);
    CHECK(frames == 0);

    // Потерянный байт сбрасывается, и настоящий кадр принимается.
    pl_ota_rx_drop_byte(&rx);
    size_t n = pl_ota_encode(PL_UOTA_PING, 0x1234u, NULL, 0, frame, sizeof frame);
    feed_all(&rx, frame, n, &frames, &c, &a, out, &l);
    CHECK(frames == 1 && c == PL_UOTA_PING && a == 0x1234u && l == 0);
}

static void build_fake_image(uint8_t hdr[288], const char *proj, const char *ver)
{
    memset(hdr, 0, 288);
    hdr[0] = 0xE9;
    // esp_app_desc_t по смещению 32: magic 0xABCD5432 LE
    hdr[32] = 0x32;
    hdr[33] = 0x54;
    hdr[34] = 0xCD;
    hdr[35] = 0xAB;
    strncpy((char *)(hdr + 32 + 16), ver, 31);
    strncpy((char *)(hdr + 32 + 48), proj, 31);
}

TEST(test_image_check)
{
    uint8_t hdr[288];
    char ver[PL_VER_LEN];
    char proj[32];

    build_fake_image(hdr, "esposc", "v1.2.3-dirty");
    CHECK(pl_ota_check_image(hdr, sizeof hdr, "esposc", ver, proj) == 1);
    CHECK(strcmp(ver, "v1.2.3-dirty") == 0);
    CHECK(strcmp(proj, "esposc") == 0);
    CHECK(pl_ota_check_image(hdr, 112, "esposc", ver, proj) == 1);
    CHECK(pl_ota_check_image(hdr, sizeof hdr, NULL, ver, proj) == 1);

    // Чужое имя проекта отвергается, но имя возвращается для сообщения об ошибке.
    CHECK(pl_ota_check_image(hdr, sizeof hdr, "esposc_panel", ver, proj) == 0);
    CHECK(strcmp(proj, "esposc") == 0);

    // Длинная версия безопасно усекается до PL_VER_LEN - 1.
    build_fake_image(hdr, "esposc_panel", "012345678901234567890123456789");
    CHECK(pl_ota_check_image(hdr, sizeof hdr, "esposc_panel", ver, proj) == 1);
    CHECK(strlen(ver) == PL_VER_LEN - 1);

    // Битый заголовок и короткий буфер.
    CHECK(pl_ota_check_image(hdr, 111, "esposc_panel", ver, proj) == 0);
    hdr[0] = 0x00;
    CHECK(pl_ota_check_image(hdr, sizeof hdr, "esposc_panel", ver, proj) == 0);
    hdr[0] = 0xE9;
    hdr[32] ^= 0xFF;
    CHECK(pl_ota_check_image(hdr, sizeof hdr, "esposc_panel", ver, proj) == 0);
}

TEST(test_url_decode)
{
    char out[32];
    size_t n = pl_ota_url_decode("My+Home%20WiFi%21%2B%25", 23, out, sizeof out);
    CHECK(strcmp(out, "My Home WiFi!+%") == 0);
    CHECK(n == strlen(out));

    n = pl_ota_url_decode("bad%ZZ%2", 8, out, sizeof out);
    CHECK(strcmp(out, "bad%ZZ%2") == 0);
    CHECK(n == strlen(out));

    // Обрезка по емкости буфера с обязательным NUL.
    char tiny[5];
    n = pl_ota_url_decode("abcdef", 6, tiny, sizeof tiny);
    CHECK(n == 4 && strcmp(tiny, "abcd") == 0);
}

int main(void)
{
    RUN(test_crc32_ieee);
    RUN(test_ota_ignores_panel_hello);
    RUN(test_ota_frame_roundtrip_and_errors);
    RUN(test_ota_rejects_malformed_headers);
    RUN(test_ota_recovers_from_truncated_false_sync);
    RUN(test_ota_drop_byte_resyncs);
    RUN(test_image_check);
    RUN(test_url_decode);
    TEST_MAIN_END();
}
