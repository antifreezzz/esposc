// Полоса барабанов: таблица барабан -> ручки, покрытие подписей страниц 1..5 и выбор по энкодеру BSP.
#include <string.h>

#include "pl_drum.h"
#include "pl_ia.h"
#include "pl_labels.h"
#include "pl_proto.h"
#include "test.h"

TEST(test_drum_names_and_pages)
{
    static const char *const NAME[PL_DRUMS] = {"KICK", "SNARE", "CLAP", "HATS", "CYM", "TOMS", "RIM", "BELL"};
    static const int PAGE[PL_DRUMS] = {1, 1, 1, 1, 2, 3, 4, 5};
    CHECK(PL_DRUMS == 8);
    for (int d = 0; d < PL_DRUMS; d++) {
        CHECK(pl_drum_name(d) && strcmp(pl_drum_name(d), NAME[d]) == 0);
        CHECK(pl_drum_page(d) == PAGE[d]);
        CHECK(pl_drum_count(d) > 0 && pl_drum_count(d) <= 15);
    }
    CHECK(pl_drum_name(-1) == NULL && pl_drum_name(PL_DRUMS) == NULL);
    CHECK(pl_drum_page(-1) == -1 && pl_drum_page(PL_DRUMS) == -1);
    CHECK(pl_drum_count(-1) == 0 && pl_drum_count(PL_DRUMS) == 0);
}

TEST(test_knobs_in_range)
{
    uint8_t raw[16] = {0};
    for (int d = 0; d < PL_DRUMS; d++) {
        int n = pl_drum_count(d);
        for (int s = 0; s < n; s++) {
            int page = -1, enc = -1;
            CHECK(pl_drum_knob(d, s, &page, &enc));
            CHECK(page == pl_drum_page(d));
            CHECK(enc >= 1 && enc <= 15);
            CHECK(pl_knob_label(page, enc, raw) != NULL); // пустые подписи пропущены
        }
        int page = -1, enc = -1;
        CHECK(!pl_drum_knob(d, -1, &page, &enc));
        CHECK(!pl_drum_knob(d, n, &page, &enc));
        CHECK(!pl_drum_knob(d, 100, &page, &enc));
    }
    CHECK(!pl_drum_knob(-1, 0, NULL, NULL) && !pl_drum_knob(PL_DRUMS, 0, NULL, NULL));
}

TEST(test_every_label_has_one_drum)
{
    uint8_t raw[16] = {0};
    int owner[6][16] = {{0}};
    for (int d = 0; d < PL_DRUMS; d++) {
        for (int s = 0; s < pl_drum_count(d); s++) {
            int page, enc;
            CHECK(pl_drum_knob(d, s, &page, &enc));
            CHECK(page >= 1 && page <= 5 && enc >= 1 && enc <= 15);
            owner[page][enc]++;
        }
    }
    for (int page = 1; page <= 5; page++) {
        for (int enc = 1; enc <= 15; enc++) {
            int label = pl_knob_label(page, enc, raw) != NULL;
            if (owner[page][enc] != label) {
                printf("  page %d enc %d: owner %d, label %d\n", page, enc, owner[page][enc], label);
            }
            CHECK(owner[page][enc] == label); // ни лишних, ни потерянных ручек
        }
    }
}

TEST(test_find_by_encoder)
{
    CHECK(pl_drum_find(1, 1) == PL_DRUM_KICK);
    CHECK(pl_drum_find(1, 4) == PL_DRUM_KICK);
    CHECK(pl_drum_find(1, 5) == PL_DRUM_HATS && pl_drum_find(1, 13) == PL_DRUM_HATS);
    CHECK(pl_drum_find(1, 8) == PL_DRUM_CLAP && pl_drum_find(1, 14) == PL_DRUM_CLAP);
    CHECK(pl_drum_find(1, 10) == PL_DRUM_SNARE && pl_drum_find(1, 15) == PL_DRUM_SNARE);
    CHECK(pl_drum_find(1, 0) == PL_DRUM_KICK && pl_drum_find(1, -1) == PL_DRUM_KICK); // без энкодера - первый
    CHECK(pl_drum_find(2, 1) == PL_DRUM_CYM && pl_drum_find(3, 1) == PL_DRUM_TOMS);
    CHECK(pl_drum_find(4, 1) == PL_DRUM_RIM && pl_drum_find(5, 1) == PL_DRUM_BELL);
    CHECK(pl_drum_find(0, 1) == -1 && pl_drum_find(6, 1) == -1 && pl_drum_find(PL_PAGE_MIX_DRUMS, 1) == -1);
}

// pl_ia_find для страниц 1..5 отдаёт группу DRUMS, вкладку SOUND и барабан под энкодер.
TEST(test_ia_find_drums)
{
    int g = -1, t = -1, d = -1;
    CHECK(pl_ia_find(1, 10, &g, &t, &d) && g == PL_GRP_DRUMS && t == 0 && d == PL_DRUM_SNARE);
    CHECK(pl_ia_find(1, -1, &g, &t, &d) && d == PL_DRUM_KICK);
    for (int page = 1; page <= 5; page++) {
        CHECK(pl_ia_find(page, -1, &g, &t, &d) && g == PL_GRP_DRUMS && t == 0 && pl_drum_page(d) == page);
    }
    CHECK(pl_ia_find(PL_PAGE_MIX_DRUMS, -1, &g, &t, &d) && g == PL_GRP_DRUMS && t == 2 && d == -1);
}

TEST(test_drum_page_slots)
{
    CHECK(PL_DRUM_CARDS == 12);
    CHECK(pl_drum_page_count(PL_DRUM_KICK, 0) == 4 && pl_drum_page_count(PL_DRUM_KICK, 1) == 0);
    CHECK(pl_drum_page_count(PL_DRUM_CYM, 0) == 10 && pl_drum_page_count(PL_DRUM_CYM, 1) == 0);
    CHECK(pl_drum_page_count(PL_DRUM_TOMS, 0) == 12 && pl_drum_page_count(PL_DRUM_TOMS, 1) == 3 &&
          pl_drum_page_count(PL_DRUM_TOMS, 2) == 0);
    CHECK(pl_drum_page_count(PL_DRUM_RIM, 0) == 12 && pl_drum_page_count(PL_DRUM_RIM, 1) == 1 &&
          pl_drum_page_count(PL_DRUM_RIM, 2) == 0);
    CHECK(pl_drum_page_count(PL_DRUM_BELL, 0) == 12 && pl_drum_page_count(PL_DRUM_BELL, 1) == 1 &&
          pl_drum_page_count(PL_DRUM_BELL, 2) == 0);
    CHECK(pl_drum_page_count(-1, 0) == 0 && pl_drum_page_count(PL_DRUMS, 0) == 0);
    CHECK(pl_drum_page_count(PL_DRUM_KICK, -1) == 0 && pl_drum_page_count(PL_DRUM_TOMS, -1) == 0);

    for (int d = 0; d < PL_DRUMS; d++) {
        for (int pg = 0; pg <= 1; pg++) {
            int n = pl_drum_page_count(d, pg);
            for (int slot = 0; slot < n; slot++) {
                int p0 = -1, e0 = -1, p1 = -2, e1 = -2;
                CHECK(pl_drum_page_knob(d, pg, slot, &p0, &e0));
                CHECK(pl_drum_knob(d, pg * PL_DRUM_CARDS + slot, &p1, &e1));
                CHECK(p0 == p1 && e0 == e1);
            }
            for (int slot = n; slot < 15; slot++) {
                int p = -1, e = -1;
                CHECK(!pl_drum_page_knob(d, pg, slot, &p, &e));
            }
            CHECK(!pl_drum_page_knob(d, pg, -1, NULL, NULL));
        }
    }

    int page = -1, enc = -1;
    CHECK(!pl_drum_page_knob(PL_DRUM_TOMS, 0, 12, &page, &enc));
    for (int slot = 0; slot < 3; slot++) {
        CHECK(pl_drum_page_knob(PL_DRUM_TOMS, 1, slot, &page, &enc));
        CHECK(page == 3 && enc == 13 + slot);
    }
    CHECK(!pl_drum_page_knob(PL_DRUM_TOMS, 1, 3, &page, &enc));
    CHECK(!pl_drum_page_knob(PL_DRUM_TOMS, -1, 0, &page, &enc));
}

int main(void)
{
    RUN(test_drum_names_and_pages);
    RUN(test_knobs_in_range);
    RUN(test_every_label_has_one_drum);
    RUN(test_find_by_encoder);
    RUN(test_ia_find_drums);
    RUN(test_drum_page_slots);
    TEST_MAIN_END();
}
