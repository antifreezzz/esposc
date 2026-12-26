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
    // V1..V4 MIX симметричны: шина голоса на BUS, TRANS, перегруз и посыл реверба.
    for (int v = 0; v < 4; v++) {
        int mpage = v == 0 ? v1 : v == 1 ? v2 : v == 2 ? v3 : v4;
        int sp = v < 2 ? PL_PAGE_SYNTH1 + v : PL_PAGE_LAYER1 + (v - 2);
        CHECK(hit(mpage, 1, 0, 0, PL_PAGE_BUS, 1 + 3 * v));
        CHECK(hit(mpage, 2, 0, 0, PL_PAGE_BUS, 2 + 3 * v));
        CHECK(hit(mpage, 3, 0, 0, PL_PAGE_BUS, 3 + 3 * v));
        CHECK(hit(mpage, 4, 0, 0, sp, 9));
        CHECK(hit(mpage, 4, 7, 0, sp, 8));
        CHECK(hit(mpage, 4, PL_TYPE_PETRI, 0, PL_SHAPE1 + v, SH_TRANS) && none(mpage, 4, PL_TYPE_OFF, 0));
        for (int k = 0; k < 3; k++) {
            CHECK(hit(mpage, 5 + k, 0, 0, sp, 13 + k));
            CHECK(hit(mpage, 5 + k, PL_TYPE_PETRI, 0, sp, 13 + k));
            CHECK(none(mpage, 5 + k, PL_TYPE_OFF, 0));
        }
        CHECK(hit(mpage, 8, 0, 0, PL_PAGE_REVERB, 1 + v));
        CHECK(hit(mpage, 8, PL_TYPE_OFF, 0, PL_PAGE_REVERB, 1 + v));
        CHECK(hit(mpage, 9, 0, 0, PL_SHAPE1 + v, SH_OCT));
        CHECK(hit(mpage, 10, 0, 0, PL_SHAPE1 + v, SH_FINE));
        CHECK(hit(mpage, 11, 0, 0, PL_SHAPE1 + v, SH_FILTER));
        for (int e = 12; e < PL_KNOBS; e++) {
            CHECK(none(mpage, e, 0, 0));
        }
    }
    CHECK(none(v1, 0, 0, 0) && none(v1, 16, 0, 0) && none(0, 1, 0, 0));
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
    static const int TYPES[4] = {0, 1, 24, PL_TYPE_OFF};
    for (int pi = 0; pi < 5; pi++) {
        int page = PAGES[pi];
        for (int ti = 0; ti < 4; ti++) {
            int t = TYPES[ti];
            for (int r = 0; r < PL_ROUTES; r++) {
                for (int enc = 1; enc < PL_KNOBS; enc++) {
                    int p, e;
                    if (pl_mix_target_route(page, enc, t, r, &p, &e)) {
                        CHECK(p >= 0 && (p < PL_PAGES || p == PL_PAGE_REVERB || pl_is_shape(p)) && e >= 1 && e < PL_KNOBS);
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
