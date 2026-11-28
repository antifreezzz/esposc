// Вкладка MIX инструмента: слоты встроенной страницы ведут на ручки штатных страниц.
#include "pl_mix.h"
#include "pl_proto.h"
#include "test.h"

static int hit(int page, int enc, int type, int route, int tp, int te)
{
    int p = -1, e = -1;
    return pl_mix_target_route(page, enc, type, route, &p, &e) && p == tp && e == te;
}

static int none(int page, int enc, int type, int route)
{
    int p, e;
    return !pl_mix_target_route(page, enc, type, route, &p, &e);
}

TEST(test_synth_mix)
{
    int v1 = PL_PAGE_MIX_V1, v2 = PL_PAGE_MIX_V2, v3 = PL_PAGE_MIX_V3, v4 = PL_PAGE_MIX_V4;
    CHECK(pl_mix_is(PL_PAGE_MIX_DRUMS) && pl_mix_is(v1) && pl_mix_is(v2) && pl_mix_is(v3) && pl_mix_is(v4));
    CHECK(!pl_mix_is(0) && !pl_mix_is(PL_USER_FIRST) && !pl_mix_is(PL_PAGE_MOD1));
    CHECK(!pl_mix_is(PL_PAGE_REVERB) && !pl_mix_is(PL_PAGE_PITCH) && !pl_mix_is(PL_VIEW_PAGES));
    // V1 / V2 MIX: громкость, панорама, дилэй, TRANS, перегруз.
    CHECK(hit(v1, 1, 0, 0, 0, 3) && hit(v2, 1, 0, 0, 0, 4));
    CHECK(hit(v1, 2, 0, 0, 0, 13) && hit(v2, 2, 0, 0, 0, 14));
    CHECK(hit(v1, 3, 0, 0, 8, 3) && hit(v2, 3, 0, 0, 8, 4));
    CHECK(hit(v1, 4, 0, 0, PL_PAGE_SYNTH1, 9) && hit(v1, 4, 7, 0, PL_PAGE_SYNTH1, 8) && none(v1, 4, PL_TYPE_PETRI, 0));
    CHECK(hit(v2, 4, 24, 0, PL_PAGE_SYNTH1 + 1, 8));
    for (int k = 0; k < 3; k++) {
        CHECK(hit(v1, 5 + k, 0, 0, PL_PAGE_SYNTH1, 13 + k) && hit(v2, 5 + k, PL_TYPE_PETRI, 0, PL_PAGE_SYNTH1 + 1, 13 + k));
    }
    for (int e = 8; e < PL_KNOBS; e++) {
        CHECK(none(v1, e, 0, 0) && none(v2, e, 0, 0));
    }
    CHECK(none(v1, 0, 0, 0) && none(v1, 16, 0, 0) && none(0, 1, 0, 0));

    // V3 / V4 MIX: своя громкость FX 13-14, шина панорамы и дилэя по маршруту, TRANS и DRIVE при активном типе.
    CHECK(hit(v3, 1, 0, 0, 8, 12) && hit(v4, 1, 0, 0, 8, 13));
    CHECK(hit(v3, 2, 0, 0, 0, 13) && hit(v3, 3, 0, 0, 8, 3)); // LYR V1 -> шина V1
    CHECK(hit(v3, 2, 0, 1, 0, 14) && hit(v3, 3, 0, 1, 8, 4)); // LYR V2 -> шина V2
    CHECK(hit(v3, 2, 0, 3, 0, 14) && hit(v3, 3, 0, 3, 8, 4)); // DUO V2 -> шина V2
    CHECK(hit(v3, 2, 0, 4, 0, 13) && hit(v3, 3, 0, 4, 8, 3)); // OWN TRACK V3 -> шина V1
    CHECK(hit(v4, 2, 0, 0, 0, 13) && hit(v4, 3, 0, 0, 8, 3)); // V4 в LYR V1 -> шина V1
    CHECK(hit(v4, 2, 0, 1, 0, 14) && hit(v4, 3, 0, 1, 8, 4)); // V4 в LYR V2 -> шина V2
    CHECK(hit(v4, 2, 0, 4, 0, 14) && hit(v4, 3, 0, 4, 8, 4)); // OWN TRACK V4 -> шина V2
    CHECK(hit(v3, 4, 0, 0, PL_PAGE_LAYER1, 9) && hit(v4, 4, 11, 0, PL_PAGE_LAYER1 + 1, 8));
    CHECK(none(v3, 4, PL_LAYER_OFF, 0) && none(v3, 5, PL_LAYER_OFF, 0) && none(v3, 6, PL_LAYER_OFF, 0) && none(v3, 7, PL_LAYER_OFF, 0));
    for (int k = 0; k < 3; k++) {
        CHECK(hit(v3, 5 + k, 0, 0, PL_PAGE_LAYER1, 13 + k) && hit(v4, 5 + k, 7, 1, PL_PAGE_LAYER1 + 1, 13 + k));
    }
    for (int e = 8; e < PL_KNOBS; e++) {
        CHECK(none(v3, e, 0, 0) && none(v4, e, 0, 0));
    }
}

TEST(test_drums_mix)
{
    int d = PL_PAGE_MIX_DRUMS;
    static const uint8_t T[][3] = {{1, 0, 5},  {2, 0, 6},  {3, 0, 7},   {4, 0, 8},   {5, 2, 1},  {6, 2, 5},  {7, 2, 9},
                                   {8, 3, 11}, {9, 4, 11}, {10, 5, 11}, {11, 1, 13}, {12, 1, 14}, {13, 1, 15}, {14, 8, 5}};
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
        CHECK(hit(d, T[i][0], 0, 0, T[i][1], T[i][2]));
    }
    CHECK(none(d, 15, 0, 0));
}

// Цель - настоящая ручка штатной страницы, не тип синта.
TEST(test_targets_valid)
{
    static const int PAGES[5] = {PL_PAGE_MIX_DRUMS, PL_PAGE_MIX_V1, PL_PAGE_MIX_V2, PL_PAGE_MIX_V3, PL_PAGE_MIX_V4};
    static const int TYPES[4] = {0, 1, 24, PL_LAYER_OFF};
    for (int pi = 0; pi < 5; pi++) {
        int page = PAGES[pi];
        for (int ti = 0; ti < 4; ti++) {
            int t = (page <= PL_PAGE_MIX_V2 && TYPES[ti] == PL_LAYER_OFF) ? PL_TYPE_PETRI : TYPES[ti];
            for (int r = 0; r < PL_ROUTES; r++) {
                for (int enc = 1; enc < PL_KNOBS; enc++) {
                    int p, e;
                    if (pl_mix_target_route(page, enc, t, r, &p, &e)) {
                        CHECK(p >= 0 && p < PL_PAGES && e >= 1 && e < PL_KNOBS);
                        int synth = p == PL_PAGE_SYNTH1 || p == PL_PAGE_SYNTH1 + 1 || p == PL_PAGE_LAYER1 || p == PL_PAGE_LAYER1 + 1;
                        CHECK(!(synth && e == 1)); // тип синта псевдонимом не крутим
                    }
                }
            }
        }
    }
}

int main(void)
{
    RUN(test_synth_mix);
    RUN(test_drums_mix);
    RUN(test_targets_valid);
    TEST_MAIN_END();
}
