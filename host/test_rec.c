// Кольцевой буфер записи WAV, заголовок RIFF/WAVE и имена файлов 8.3.
#include "acid_rec.h"
#include "pl_model.h"
#include "pl_proto.h"
#include "test.h"

#include <stdint.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

TEST(test_ring_init_and_wrap)
{
    uint8_t mem[64];
    acid_rec_ring_t r;
    // Не степень двойки или слишком мало - отказ.
    CHECK(!acid_rec_ring_init(&r, mem, 48));
    CHECK(!acid_rec_ring_init(&r, mem, 8));
    CHECK(!acid_rec_ring_init(&r, NULL, 64));
    CHECK(acid_rec_ring_init(&r, mem, sizeof mem));
    CHECK(acid_rec_ring_used(&r) == 0);
    CHECK(acid_rec_ring_free(&r) == 64);

    // Пишем 10 кадров (40 байт), читаем 6 кадров (24 байта), пишем ещё 12 кадров (48 байт) с переходом через край.
    int16_t a[20];
    for (int i = 0; i < 20; i++) {
        a[i] = (int16_t)(100 + i);
    }
    CHECK(acid_rec_ring_push(&r, a, 10));
    CHECK(acid_rec_ring_used(&r) == 40);
    CHECK(acid_rec_ring_free(&r) == 24);

    const uint8_t *p = NULL;
    size_t n = acid_rec_ring_peek(&r, &p, 24);
    CHECK(n == 24);
    CHECK(memcmp(p, a, 24) == 0);
    acid_rec_ring_consume(&r, n);
    CHECK(acid_rec_ring_used(&r) == 16);

    int16_t b[24];
    for (int i = 0; i < 24; i++) {
        b[i] = (int16_t)(200 + i);
    }
    CHECK(acid_rec_ring_push(&r, b, 12)); // 16 + 48 = 64 байта (полный)
    CHECK(acid_rec_ring_used(&r) == 64);
    CHECK(acid_rec_ring_free(&r) == 0);

    // Ещё один кадр не влезает: drops растёт, данные не портятся.
    int16_t extra[2] = {999, -999};
    CHECK(!acid_rec_ring_push(&r, extra, 1));
    CHECK(r.drops == 1);

    // Считываем все 64 байта двумя кусками (до края буфера и с начала).
    uint8_t out[64];
    size_t got = 0;
    while (got < sizeof out) {
        n = acid_rec_ring_peek(&r, &p, sizeof out - got);
        CHECK(n > 0);
        memcpy(out + got, p, n);
        acid_rec_ring_consume(&r, n);
        got += n;
    }
    CHECK(acid_rec_ring_used(&r) == 0);
    CHECK(acid_rec_ring_peek(&r, &p, 64) == 0);
    // Первые 16 байт - хвост a[12..19], остальные 48 - b[0..23].
    CHECK(memcmp(out, a + 12, 16) == 0);
    CHECK(memcmp(out + 16, b, 48) == 0);

    acid_rec_ring_reset(&r);
    CHECK(acid_rec_ring_used(&r) == 0 && r.drops == 0);
}

TEST(test_wav_header)
{
    uint8_t h[ACID_REC_WAV_HDR_SIZE];
    acid_rec_wav_header(h, 48000, 192000);
    CHECK(memcmp(h + 0, "RIFF", 4) == 0);
    CHECK(rd32(h + 4) == 36 + 192000);
    CHECK(memcmp(h + 8, "WAVE", 4) == 0);
    CHECK(memcmp(h + 12, "fmt ", 4) == 0);
    CHECK(rd32(h + 16) == 16);
    CHECK(rd16(h + 20) == 1);      // PCM
    CHECK(rd16(h + 22) == 2);      // стерео
    CHECK(rd32(h + 24) == 48000);  // частота
    CHECK(rd32(h + 28) == 192000); // байт/с
    CHECK(rd16(h + 32) == 4);      // block align
    CHECK(rd16(h + 34) == 16);     // бит
    CHECK(memcmp(h + 36, "data", 4) == 0);
    CHECK(rd32(h + 40) == 192000);
}

TEST(test_filename)
{
    char name[16];
    CHECK(!acid_rec_filename(name, sizeof name, 0));
    CHECK(!acid_rec_filename(name, sizeof name, 1000));
    CHECK(!acid_rec_filename(name, 8, 1));
    CHECK(acid_rec_filename(name, sizeof name, 1));
    CHECK(strcmp(name, "REC_001.WAV") == 0);
    CHECK(acid_rec_filename(name, sizeof name, 42));
    CHECK(strcmp(name, "REC_042.WAV") == 0);
    CHECK(acid_rec_filename(name, sizeof name, 999));
    CHECK(strcmp(name, "REC_999.WAV") == 0);
}

TEST(test_rec_proto_and_model)
{
    pl_rec_state_t st = {.state = PL_REC_ACTIVE, .err = PL_REC_ERR_DROP, .sec = 125, .free_mb = 4096, .file_num = 7};
    uint8_t wire[PL_FRAME_MAX];
    size_t n = pl_encode(PL_REC_STATE, &st, sizeof st, wire);
    CHECK(n == sizeof st + 4);

    pl_rx_t rx;
    pl_rx_init(&rx);
    uint8_t type = 0;
    const uint8_t *pay = NULL;
    size_t len = 0;
    int got = 0;
    for (size_t i = 0; i < n; i++) {
        if (pl_rx_feed(&rx, wire[i], &type, &pay, &len)) {
            got = 1;
        }
    }
    CHECK(got && type == PL_REC_STATE && len == sizeof st);

    pl_model_t m;
    pl_model_init(&m);
    CHECK(m.rec.state == PL_REC_NO_USB);
    pl_model_apply(&m, type, pay, len, 100);
    CHECK(m.rec.state == PL_REC_ACTIVE);
    CHECK(m.rec.err == PL_REC_ERR_DROP);
    CHECK(m.rec.sec == 125);
    CHECK(m.rec.free_mb == 4096);
    CHECK(m.rec.file_num == 7);

    uint8_t cmd = PL_REC_CMD_TOGGLE;
    n = pl_encode(PL_REC_CTL, &cmd, 1, wire);
    CHECK(n == 5);
    pl_rx_init(&rx);
    got = 0;
    for (size_t i = 0; i < n; i++) {
        if (pl_rx_feed(&rx, wire[i], &type, &pay, &len)) {
            got = 1;
        }
    }
    CHECK(got && type == PL_REC_CTL && len == 1 && pay[0] == PL_REC_CMD_TOGGLE);
}

int main(void)
{
    RUN(test_ring_init_and_wrap);
    RUN(test_wav_header);
    RUN(test_filename);
    RUN(test_rec_proto_and_model);
    TEST_MAIN_END();
}
