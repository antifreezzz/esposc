// Свои формы модуляторов: пресеты, правка, сглаживание, нормализация, blob.
#include "acid_draw.h"
#include "acid_draw_page.h"
#include "test.h"

#include <string.h>

static acid_draw_t d;

TEST(test_init_presets)
{
    acid_draw_init(&d);
    CHECK(!d.used && !acid_draw_take_save(&d));
    for (int s = 0; s < ACID_DRAW_SLOTS; s++) {
        for (int i = 0; i < ACID_DRAW_POINTS; i++) {
            CHECK(d.pt[s][i] >= 0 && d.pt[s][i] <= 255);
        }
    }
    for (int s = 0; s < 2; s++) { // SIN и TRI начинаются и кончаются нулём
        CHECK(d.pt[s][0] == 128 && d.pt[s][32] == 228 && d.pt[s][64] == 128 && d.pt[s][96] == 28);
    }
    CHECK(d.pt[2][0] == 228 && d.pt[2][64] == 128 && d.pt[2][127] == 28); // SAW вниз
    CHECK(d.pt[3][0] == 228 && d.pt[3][63] == 228 && d.pt[3][64] == 28 && d.pt[3][127] == 28); // SQR
}

TEST(test_value)
{
    acid_draw_init(&d);
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        d.pt[0][i] = 128;
    }
    d.pt[0][0] = 228;
    d.pt[0][64] = 28;
    d.pt[0][96] = 28;
    CHECK_NEAR(acid_draw_value(&d, 0, 0.0f), 100.0f / 127.0f, 1e-5f);
    CHECK_NEAR(acid_draw_value(&d, 0, 0.5f), -100.0f / 127.0f, 1e-5f);
    CHECK_NEAR(acid_draw_value(&d, 0, 0.25f), 0.0f, 1e-5f);
    CHECK_NEAR(acid_draw_value(&d, 0, 1.0f), 100.0f / 127.0f, 1e-5f); // оборот
    CHECK_NEAR(acid_draw_value(&d, 0, -0.25f), -100.0f / 127.0f, 1e-5f);
    CHECK(acid_draw_value(&d, -1, 0.0f) == 0.0f);
    CHECK(acid_draw_value(&d, ACID_DRAW_SLOTS, 0.0f) == 0.0f);
}

TEST(test_put_and_set)
{
    acid_draw_init(&d);
    CHECK(!acid_draw_put(&d, -1, 0, 200));
    CHECK(!acid_draw_put(&d, 0, -1, 200));
    CHECK(!acid_draw_put(&d, 0, ACID_DRAW_POINTS, 200));
    CHECK(acid_draw_put(&d, 0, 5, 999));
    CHECK(d.pt[0][5] == 255 && d.used && acid_draw_take_save(&d));
    CHECK(acid_draw_put(&d, 0, 5, 255) && !acid_draw_take_save(&d)); // то же значение - писать нечего

    uint8_t pts[ACID_DRAW_POINTS];
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        pts[i] = (uint8_t)(i * 2);
    }
    acid_draw_init(&d);
    CHECK(acid_draw_set(&d, 0, pts, 0));
    CHECK(!d.used && acid_draw_take_save(&d)); // синхронизация без правки не включает user-банк
    CHECK(acid_draw_set(&d, 0, pts, 0) && !acid_draw_take_save(&d));
    CHECK(acid_draw_set(&d, 0, pts, 1));
    CHECK(d.used);
}

TEST(test_clear_preset_smooth_normalize)
{
    acid_draw_init(&d);
    acid_draw_clear(&d, 0);
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        CHECK(d.pt[0][i] == 128);
    }
    acid_draw_preset(&d, 0, ACID_DRAW_SIN);
    CHECK(d.pt[0][32] == 228);
    acid_draw_preset(&d, 1, ACID_DRAW_TRI);
    CHECK(d.pt[1][96] == 28);
    CHECK(!acid_draw_preset(&d, 0, ACID_DRAW_PRESETS));
    CHECK(!acid_draw_preset(&d, ACID_DRAW_SLOTS, 0));

    acid_draw_clear(&d, 0);
    d.pt[0][0] = 255;
    acid_draw_smooth(&d, 0);
    CHECK(d.pt[0][0] < 255 && d.pt[0][0] > 128);
    CHECK(d.pt[0][1] > 128 && d.pt[0][ACID_DRAW_POINTS - 1] > 128);

    acid_draw_clear(&d, 0);
    d.pt[0][0] = 160;
    d.pt[0][64] = 96;
    acid_draw_normalize(&d, 0);
    int lo = 255, hi = 0;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        lo = d.pt[0][i] < lo ? d.pt[0][i] : lo;
        hi = d.pt[0][i] > hi ? d.pt[0][i] : hi;
    }
    CHECK(lo <= 10 && hi >= 245);
    CHECK(d.pt[0][0] > d.pt[0][64]);
}

TEST(test_blob)
{
    acid_draw_init(&d);
    acid_draw_preset(&d, 0, ACID_DRAW_SAW);
    acid_draw_put(&d, 1, 3, 200);
    uint8_t buf[ACID_DRAW_BLOB + 8];
    CHECK(acid_draw_export(&d, buf, sizeof buf) == ACID_DRAW_BLOB);
    CHECK(buf[0] == 'D' && buf[1] == 'W' && buf[2] == '1' && buf[3] == 1);
    CHECK(acid_draw_export(&d, buf, ACID_DRAW_BLOB - 1) == 0);

    acid_draw_t e;
    acid_draw_init(&e);
    CHECK(acid_draw_import(&e, buf, ACID_DRAW_BLOB));
    CHECK(e.used && memcmp(e.pt, d.pt, sizeof d.pt) == 0);
    CHECK(!acid_draw_import(&e, buf, ACID_DRAW_BLOB - 1));
    uint8_t bad[ACID_DRAW_BLOB];
    memcpy(bad, buf, sizeof bad);
    bad[0] = 'X';
    CHECK(!acid_draw_import(&e, bad, sizeof bad));
    bad[0] = 'D';
    bad[4] = 2; // used только 0/1
    CHECK(!acid_draw_import(&e, bad, sizeof bad));
}

TEST(test_wavetable_page)
{
    acid_draw_init(&d);
    _Alignas(4) static uint8_t page[ACID_DRAW_PAGE_SIZE];
    acid_draw_page_build(&d, page);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            int k = (y < 4 ? 0 : 8) + (x < 7 ? x : 6);
            CHECK(page[y * 8 + x] == 192 + k);
        }
    }
    const int16_t *tab = (const int16_t *)(page + 64);
    for (int k = 0; k < ACID_DRAW_PAGE_WAVES; k++) {
        int nz = 0;
        for (int i = 0; i < 128; i++) {
            CHECK(tab[k * 132 + i] >= -32768 && tab[k * 132 + i] <= 32767);
            nz += tab[k * 132 + i] != 0;
        }
        CHECK(nz > 32);
        for (int i = 0; i < 4; i++) {
            CHECK(tab[k * 132 + 128 + i] == tab[k * 132 + i]);
        }
    }
    // Тишина даёт тишину, а не мусор.
    acid_draw_clear(&d, 0);
    for (int s = 1; s < ACID_DRAW_SLOTS; s++) {
        acid_draw_clear(&d, s);
    }
    acid_draw_page_build(&d, page);
    for (int i = 0; i < 15 * 132; i++) {
        CHECK(tab[i] == 0);
    }
}

int main(void)
{
    RUN(test_init_presets);
    RUN(test_value);
    RUN(test_put_and_set);
    RUN(test_clear_preset_smooth_normalize);
    RUN(test_blob);
    RUN(test_wavetable_page);
    TEST_MAIN_END();
}
