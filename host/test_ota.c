// Тесты бинарного протокола UART-OTA, CRC-32, проверки заголовка прошивки и URL-декодера.
#include "pl_ota.h"
#include "test.h"

#include <stdint.h>
#include <string.h>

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
    RUN(test_ota_frame_roundtrip_and_errors);
    RUN(test_image_check);
    RUN(test_url_decode);
    TEST_MAIN_END();
}
