// Кольцо логов: проверка вытеснения, перехода через край и частичного чтения.
#include "pl_logbuf.h"
#include "test.h"

#include <string.h>

TEST(test_logbuf_roundtrip)
{
    uint8_t mem[8];
    pl_logbuf_t b;
    pl_logbuf_init(&b, mem, sizeof mem);
    CHECK(pl_logbuf_used(&b) == 0);
    CHECK(pl_logbuf_write(&b, "abcdef", 6) == 6);
    CHECK(pl_logbuf_used(&b) == 6);
    char out[16];
    CHECK(pl_logbuf_read(&b, out, 3) == 3);
    CHECK(memcmp(out, "abc", 3) == 0);
    CHECK(pl_logbuf_used(&b) == 3);
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 3);
    CHECK(memcmp(out, "def", 3) == 0);
    CHECK(pl_logbuf_used(&b) == 0);
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 0);
}

TEST(test_logbuf_overwrite_oldest)
{
    uint8_t mem[8];
    pl_logbuf_t b;
    pl_logbuf_init(&b, mem, sizeof mem);
    pl_logbuf_write(&b, "abcdef", 6);
    pl_logbuf_write(&b, "ghij", 4);
    CHECK(pl_logbuf_used(&b) == 8);
    CHECK(pl_logbuf_dropped(&b) == 2);
    char out[16];
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 8);
    CHECK(memcmp(out, "cdefghij", 8) == 0);
}

TEST(test_logbuf_wrap)
{
    uint8_t mem[8];
    pl_logbuf_t b;
    pl_logbuf_init(&b, mem, sizeof mem);
    pl_logbuf_write(&b, "abcdef", 6);
    char out[16];
    CHECK(pl_logbuf_read(&b, out, 4) == 4);
    CHECK(memcmp(out, "abcd", 4) == 0);
    CHECK(pl_logbuf_write(&b, "ghijkl", 6) == 6);
    CHECK(pl_logbuf_used(&b) == 8);
    CHECK(pl_logbuf_dropped(&b) == 0);
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 8);
    CHECK(memcmp(out, "efghijkl", 8) == 0);
}

TEST(test_logbuf_longer_than_ring)
{
    uint8_t mem[8];
    pl_logbuf_t b;
    pl_logbuf_init(&b, mem, sizeof mem);
    CHECK(pl_logbuf_write(&b, "0123456789", 10) == 8);
    CHECK(pl_logbuf_used(&b) == 8);
    CHECK(pl_logbuf_dropped(&b) == 2);
    char out[16];
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 8);
    CHECK(memcmp(out, "23456789", 8) == 0);
}

TEST(test_logbuf_empty)
{
    uint8_t mem[4];
    pl_logbuf_t b;
    pl_logbuf_init(&b, mem, sizeof mem);
    char out[4];
    CHECK(pl_logbuf_write(&b, "x", 0) == 0);
    CHECK(pl_logbuf_write(&b, NULL, 3) == 0);
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 0);
    pl_logbuf_init(&b, NULL, 0);
    CHECK(pl_logbuf_write(&b, "x", 1) == 0);
    CHECK(pl_logbuf_read(&b, out, sizeof out) == 0);
}

int main(void)
{
    RUN(test_logbuf_roundtrip);
    RUN(test_logbuf_overwrite_oldest);
    RUN(test_logbuf_wrap);
    RUN(test_logbuf_longer_than_ring);
    RUN(test_logbuf_empty);
    TEST_MAIN_END();
}
