// Формы MOD1..4: пресеты панели и синта совпадают, значение и правки в границах.
#include "acid_draw.h"
#include "pl_wave.h"
#include "test.h"

#include <string.h>

TEST(test_presets_match_synth)
{
    acid_draw_t d;
    acid_draw_init(&d);
    for (int s = 0; s < PL_WAVE_SLOTS; s++) {
        uint8_t pt[PL_WAVE_POINTS];
        pl_wave_preset(pt, s);
        for (int i = 0; i < PL_WAVE_POINTS; i++) {
            CHECK(pt[i] == d.pt[s][i]);
        }
    }
    uint8_t all[PL_WAVE_SLOTS][PL_WAVE_POINTS];
    pl_wave_init(all);
    CHECK(memcmp(all, d.pt, sizeof d.pt) == 0);
}

TEST(test_value_and_edits)
{
    uint8_t pt[PL_WAVE_POINTS];
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        pt[i] = 128;
    }
    pt[0] = 228;
    pt[64] = 28;
    CHECK_NEAR(pl_wave_value(pt, 0.0f), 100.0f / 127.0f, 1e-5f);
    CHECK_NEAR(pl_wave_value(pt, 0.5f), -100.0f / 127.0f, 1e-5f);

    pl_wave_clear(pt);
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        CHECK(pt[i] == 128);
    }
    pt[0] = 255;
    pl_wave_smooth(pt);
    CHECK(pt[0] < 255 && pt[1] > 128);
    pt[0] = 160;
    pt[64] = 96;
    pl_wave_normalize(pt);
    CHECK(pt[0] > 240 && pt[64] < 16);
}

int main(void)
{
    RUN(test_presets_match_synth);
    RUN(test_value_and_edits);
    TEST_MAIN_END();
}
