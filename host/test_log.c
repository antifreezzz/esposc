// Кадр PL_LOG: текст лога кусками фиксированной длины.
#include "pl_log.h"
#include "pl_proto.h"
#include "test.h"

#include <string.h>

TEST(test_log_empty)
{
    uint8_t payload[PL_LOG_CHUNK];
    char out[PL_LOG_CHUNK + 1];
    memset(payload, 0xAA, sizeof payload);
    size_t n = pl_log_pack("", 0, payload);
    CHECK(n == 0);
    CHECK(payload[0] == 0);
    CHECK(payload[1] == 0); // хвост обнулен, а не остался от прошлого кадра
    size_t got = pl_log_unpack(payload, sizeof payload, out, sizeof out);
    CHECK(got == 0);
    CHECK(out[0] == '\0');
}

TEST(test_log_roundtrip)
{
    uint8_t payload[PL_LOG_CHUNK];
    char out[PL_LOG_CHUNK + 1];
    const char *line = "ok, render worst 1520 mean 900 us of 2000\n";
    size_t len = strlen(line);
    size_t n = pl_log_pack(line, len, payload);
    CHECK(n == len);
    CHECK(payload[0] == (uint8_t)len);
    CHECK(memcmp(payload + 1, line, len) == 0);
    for (size_t i = 1 + len; i < sizeof payload; i++) {
        CHECK(payload[i] == 0);
    }
    size_t got = pl_log_unpack(payload, sizeof payload, out, sizeof out);
    CHECK(got == len);
    CHECK(memcmp(out, line, len) == 0);
    CHECK(out[len] == '\0');
}

TEST(test_log_long_line_chunks)
{
    char text[300];
    for (size_t i = 0; i < sizeof text; i++) {
        text[i] = (char)('A' + i % 26);
    }
    uint8_t payload[PL_LOG_CHUNK];
    char out[PL_LOG_CHUNK + 1];
    size_t off = 0;
    int chunks = 0;
    while (off < sizeof text) {
        size_t n = pl_log_pack(text + off, sizeof text - off, payload);
        CHECK(n > 0 && n <= PL_LOG_TEXT_MAX);
        size_t got = pl_log_unpack(payload, sizeof payload, out, sizeof out);
        CHECK(got == n);
        CHECK(memcmp(out, text + off, n) == 0);
        off += n;
        chunks++;
    }
    CHECK(off == sizeof text);
    CHECK(chunks == 3); // 127 + 127 + 46
}

TEST(test_log_small_buffer)
{
    uint8_t payload[PL_LOG_CHUNK];
    char out[8];
    const char *line = "0123456789abcdef";
    size_t n = pl_log_pack(line, strlen(line), payload);
    CHECK(n == strlen(line));
    size_t got = pl_log_unpack(payload, sizeof payload, out, sizeof out);
    CHECK(got == strlen(line));
    CHECK(strcmp(out, "0123456") == 0); // обрезано, но закрыто нулем
}

TEST(test_log_frame_payload)
{
    uint8_t payload[PL_LOG_CHUNK];
    uint8_t frame[PL_FRAME_MAX];
    const char *line = "guard 0, peak 0, transitions 0\n";
    size_t n = pl_log_pack(line, strlen(line), payload);
    CHECK(n == strlen(line));

    size_t fn = pl_encode(PL_LOG, payload, sizeof payload, frame);
    CHECK(fn == sizeof payload + 4);
    CHECK(PL_LOG_CHUNK <= PL_PAYLOAD_MAX);

    pl_rx_t rx;
    pl_rx_init(&rx);
    uint8_t type = 0;
    const uint8_t *p = NULL;
    size_t len = 0;
    int got = 0;
    for (size_t i = 0; i < fn; i++) {
        if (pl_rx_feed(&rx, frame[i], &type, &p, &len)) {
            got = 1;
            break;
        }
    }
    CHECK(got == 1);
    CHECK(type == PL_LOG);
    CHECK(len == PL_LOG_CHUNK);
    char out[PL_LOG_CHUNK + 1];
    size_t tn = pl_log_unpack(p, len, out, sizeof out);
    CHECK(tn == strlen(line));
    CHECK(memcmp(out, line, tn) == 0);

    // Кадр с чужой длиной не наш: приемник не должен его принимать за лог.
    fn = pl_encode(PL_LOG, payload, PL_LOG_CHUNK - 1, frame);
    CHECK(fn > 0);
    pl_rx_init(&rx);
    got = 0;
    for (size_t i = 0; i < fn; i++) {
        if (pl_rx_feed(&rx, frame[i], &type, &p, &len)) {
            got = 1;
        }
    }
    CHECK(got == 0);
}

int main(void)
{
    RUN(test_log_empty);
    RUN(test_log_roundtrip);
    RUN(test_log_long_line_chunks);
    RUN(test_log_small_buffer);
    RUN(test_log_frame_payload);
    TEST_MAIN_END();
}
