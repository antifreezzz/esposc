// Панель по инструментам: группы дока, вкладки, страница вкладки и обратно.
#include <string.h>

#include "pl_drum.h"
#include "pl_ia.h"
#include "pl_proto.h"
#include "test.h"

static int tab_named(int g, const char *name)
{
    for (int t = 0; t < pl_ia_tabs(g); t++) {
        if (!strcmp(pl_ia_tab(g, t)->name, name)) {
            return t;
        }
    }
    return -1;
}

TEST(test_groups)
{
    CHECK(PL_GROUPS == 7);
    CHECK(!strcmp(pl_ia_group_name(PL_GRP_PERF), "PERF") && !strcmp(pl_ia_group_name(PL_GRP_DRUMS), "DRUMS"));
    CHECK(!strcmp(pl_ia_group_name(PL_GRP_V1), "V1") && !strcmp(pl_ia_group_name(PL_GRP_V2), "V2"));
    CHECK(!strcmp(pl_ia_group_name(PL_GRP_V3), "V3") && !strcmp(pl_ia_group_name(PL_GRP_V4), "V4"));
    CHECK(!strcmp(pl_ia_group_name(PL_GRP_FX), "FX"));
    CHECK(pl_ia_tabs(PL_GRP_PERF) == 0 && pl_ia_tabs(PL_GRP_DRUMS) == 3 && pl_ia_tabs(PL_GRP_FX) == 6);
    CHECK(tab_named(PL_GRP_FX, "BUS") >= 0);
    for (int v = 0; v < 4; v++) {
        CHECK(pl_ia_tabs(PL_GRP_V1 + v) == 3);
    }
    CHECK(pl_ia_tab(PL_GRP_PERF, 0) == NULL && pl_ia_tab(PL_GRP_FX, 6) == NULL && pl_ia_tab(-1, 0) == NULL);
    for (int g = 0; g < PL_GROUPS; g++) {
        CHECK(pl_ia_group_on(g));
    }
}

TEST(test_tab_pages)
{
    static const int VG[4] = {PL_GRP_V1, PL_GRP_V2, PL_GRP_V3, PL_GRP_V4};
    static const int SOUND_PG[4] = {PL_PAGE_SYNTH1, PL_PAGE_SYNTH1 + 1, PL_PAGE_LAYER1, PL_PAGE_LAYER1 + 1};
    static const int MIX_PG[4] = {PL_PAGE_MIX_V1, PL_PAGE_MIX_V2, PL_PAGE_MIX_V3, PL_PAGE_MIX_V4};
    for (int v = 0; v < 4; v++) {
        const pl_tab_t *s = pl_ia_tab(VG[v], 0), *sq = pl_ia_tab(VG[v], 1), *mx = pl_ia_tab(VG[v], 2);
        CHECK(!strcmp(s->name, "SOUND") && s->kind == PL_TAB_PAGE && s->page == SOUND_PG[v]);
        CHECK(!strcmp(sq->name, "SEQ") && sq->kind == PL_TAB_SEQ && sq->page == v);
        CHECK(!strcmp(mx->name, "MIX") && mx->kind == PL_TAB_PAGE && mx->page == MIX_PG[v]);
    }
    const pl_tab_t *ds = pl_ia_tab(PL_GRP_DRUMS, 0), *dq = pl_ia_tab(PL_GRP_DRUMS, 1), *dm = pl_ia_tab(PL_GRP_DRUMS, 2);
    CHECK(!strcmp(ds->name, "SOUND") && ds->kind == PL_TAB_PAGE);
    CHECK(!strcmp(dq->name, "SEQ") && dq->kind == PL_TAB_GRIDS && dq->page == PL_PAGE_GRIDS);
    CHECK(!strcmp(dm->name, "MIX") && dm->page == PL_PAGE_MIX_DRUMS);
    CHECK(tab_named(PL_GRP_FX, "MIX") == -1); // 0 MIX убран из FX
    const pl_tab_t *t = pl_ia_tab(PL_GRP_FX, tab_named(PL_GRP_FX, "MACRO"));
    CHECK(t->kind == PL_TAB_USER && t->page == PL_USER_FIRST);
    t = pl_ia_tab(PL_GRP_FX, tab_named(PL_GRP_FX, "MOD"));
    CHECK(t->kind == PL_TAB_MOD && t->page == PL_PAGE_MOD1);
    CHECK(PL_PAGE_MIX_DRUMS == PL_USER_FIRST + PL_USER_PAGES && PL_PAGE_MIX_V1 == PL_PAGE_MIX_DRUMS + 1);
    CHECK(PL_PAGE_MIX_V3 == 30 && PL_PAGE_MIX_V4 == 31 && PL_VIEW_PAGES == 36 && PL_PAGE_BUS == 14);
}

// Модуляторы: вкладка MOD внутри FX, M1-M4 на страницы 23-26, на BSP 19-22.
TEST(test_mod_tabs)
{
    CHECK(PL_PAGE_MOD1 == 24 && PL_BSP_MOD_FIRST == 19);
    int mod_tab = tab_named(PL_GRP_FX, "MOD");
    CHECK(mod_tab >= 0);
    for (int k = 0; k < 4; k++) {
        CHECK(pl_ia_tab_bsp(PL_GRP_FX, mod_tab, k) == 19 + k);
        int g = -1, tb = -1;
        CHECK(pl_ia_find(PL_PAGE_MOD1 + k, -1, &g, &tb, NULL) && g == PL_GRP_FX && tb == mod_tab);
    }
    CHECK(!pl_ia_find(PL_PAGE_MOD1 + 4, -1, &(int){0}, &(int){0}, NULL));
}

// Любая страница синта находится ровно в одном месте: энкодер 1 BSP открывает группу и вкладку.
TEST(test_find_every_page)
{
    int seen[PL_GROUPS][8] = {{0}};
    for (int page = 0; page < PL_VIEW_PAGES; page++) {
        if (page == PL_PAGE_REVERB || page == PL_PAGE_PITCH || pl_is_shape(page)) {
            continue;
        }
        int g = -1, t = -1, drum = -1;
        CHECK(pl_ia_find(page, -1, &g, &t, &drum));
        if (page == 0) {
            CHECK(g == PL_GRP_PERF && t == 0 && drum == -1);
            continue;
        }
        if (page >= 1 && page <= 5) { // барабаны: одна вкладка SOUND, барабан выбирается страницей
            CHECK(g == PL_GRP_DRUMS && t == 0 && drum >= 0 && drum < PL_DRUMS);
            CHECK(pl_drum_page(drum) == page);
            continue;
        }
        CHECK(drum == -1);
        const pl_tab_t *tab = pl_ia_tab(g, t);
        CHECK(tab != NULL);
        if (!tab) {
            continue;
        }
        if (tab->kind == PL_TAB_USER) {
            CHECK(page >= PL_USER_FIRST && page < PL_USER_FIRST + PL_USER_PAGES);
        } else if (tab->kind == PL_TAB_MOD) {
            CHECK(page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES);
        } else {
            CHECK(tab->page == page && (tab->kind == PL_TAB_PAGE || tab->kind == PL_TAB_GRIDS));
            CHECK(!seen[g][t]++);
        }
    }
    int g, t, drum;
    CHECK(pl_ia_find(PL_PAGE_SYNTH1, -1, &g, &t, NULL) && g == PL_GRP_V1 && t == 0);
    CHECK(pl_ia_find(PL_PAGE_LAYER1, -1, &g, &t, NULL) && g == PL_GRP_V3 && t == 0);
    CHECK(pl_ia_find(PL_PAGE_LAYER1 + 1, -1, &g, &t, NULL) && g == PL_GRP_V4 && t == 0);
    CHECK(pl_ia_find(PL_PAGE_MIX_V3, -1, &g, &t, NULL) && g == PL_GRP_V3 && t == 2);
    CHECK(pl_ia_find(PL_PAGE_MIX_V4, -1, &g, &t, NULL) && g == PL_GRP_V4 && t == 2);
    CHECK(pl_ia_find(PL_PAGE_PETRI, -1, &g, &t, NULL) && g == PL_GRP_FX);
    CHECK(pl_ia_find(PL_USER_FIRST, -1, &g, &t, NULL) && g == PL_GRP_FX && pl_ia_tab(g, t)->kind == PL_TAB_USER);
    CHECK(pl_ia_find(1, -1, &g, &t, &drum) && g == PL_GRP_DRUMS && t == 0 && drum == PL_DRUM_KICK);
    CHECK(pl_ia_find(1, 10, &g, &t, &drum) && drum == PL_DRUM_SNARE);
    CHECK(pl_ia_find(3, 3, &g, &t, &drum) && drum == PL_DRUM_TOMS);
    CHECK(pl_ia_find(PL_PAGE_MIX_DRUMS, -1, &g, &t, &drum) && g == PL_GRP_DRUMS && t == 2 && drum == -1);
    CHECK(!pl_ia_find(-1, -1, &g, &t, NULL) && !pl_ia_find(99, -1, &g, &t, NULL));
}

// Номер на вкладке - как на экране BSP; у вкладок без страницы BSP его нет.
TEST(test_tab_bsp_number)
{
    CHECK(pl_ia_tab_bsp(PL_GRP_V1, 0, 0) == 6 && pl_ia_tab_bsp(PL_GRP_V2, 0, 0) == 7);
    CHECK(pl_ia_tab_bsp(PL_GRP_V3, 0, 0) == 16 && pl_ia_tab_bsp(PL_GRP_V4, 0, 0) == 17);
    CHECK(pl_ia_tab_bsp(PL_GRP_V3, 2, 0) == -1 && pl_ia_tab_bsp(PL_GRP_V4, 2, 0) == -1);
    CHECK(pl_ia_tab_bsp(PL_GRP_DRUMS, tab_named(PL_GRP_DRUMS, "SEQ"), 0) == -1);
    CHECK(pl_ia_tab_bsp(PL_GRP_DRUMS, tab_named(PL_GRP_DRUMS, "MIX"), 0) == -1);
    CHECK(pl_ia_tab_bsp(PL_GRP_V1, tab_named(PL_GRP_V1, "SEQ"), 0) == -1);
    int u = tab_named(PL_GRP_FX, "MACRO");
    for (int i = 0; i < PL_USER_PAGES; i++) {
        int g, t, page = PL_USER_FIRST + i;
        CHECK(pl_ia_find(page, -1, &g, &t, NULL) && g == PL_GRP_FX && t == u);
        CHECK(pl_ia_tab_bsp(g, t, pl_ia_subpage(page)) == 10 + i);
    }
    for (int i = 0; i < PL_MOD_PAGES; i++) CHECK(pl_ia_subpage(PL_PAGE_MOD1 + i) == i);
    CHECK(pl_ia_tab_bsp(PL_GRP_FX, tab_named(PL_GRP_FX, "PETRI"), 0) == 18);
}

// Полосы: вкладки и док под палец, без дыр внутри полосы вкладок, действие справа не задето.
TEST(test_strips)
{
    for (int g = 0; g < PL_GROUPS; g++) {
        int n = pl_ia_tabs(g), w = pl_ia_tabs_width(g);
        CHECK(w <= 480);
        for (int t = 0; t < n; t++) {
            int x0, x1;
            pl_ia_tab_rect(g, t, &x0, &x1);
            CHECK(x1 - x0 >= 60 && x1 <= w);
            CHECK(pl_ia_tab_at(g, x0) == t && pl_ia_tab_at(g, x1 - 1) == t);
        }
        CHECK(pl_ia_tab_at(g, -1) == -1 && pl_ia_tab_at(g, w) == -1 && pl_ia_tab_at(g, 479) == (w == 480 && n ? n - 1 : -1));
    }
    CHECK(pl_ia_tabs_width(PL_GRP_DRUMS) == 240); // SOUND, SEQ, MIX: справа +MOD
    for (int v = 0; v < 4; v++) {
        CHECK(pl_ia_tabs_width(PL_GRP_V1 + v) <= 256); // справа до 3 кнопок действия
    }
    CHECK(pl_ia_tabs_width(PL_GRP_FX) <= 360); // справа XY и EDIT
    for (int g = 0; g < PL_GROUPS; g++) {
        int x0, x1;
        pl_ia_dock_rect(g, &x0, &x1);
        CHECK(x0 == g * 480 / 7 && x1 == (g + 1) * 480 / 7);
        CHECK(x1 - x0 >= 68 && x1 - x0 <= 69 && pl_ia_dock_at(x0) == g && pl_ia_dock_at(x1 - 1) == g);
    }
    CHECK(pl_ia_dock_at(-1) == -1 && pl_ia_dock_at(480) == -1);
    CHECK(PL_IA_TOP_H + PL_IA_TABS_H + PL_IA_DOCK_H + 5 * PL_IA_ROW_H <= 480);
}

int main(void)
{
    RUN(test_groups);
    RUN(test_tab_pages);
    RUN(test_mod_tabs);
    RUN(test_find_every_page);
    RUN(test_tab_bsp_number);
    RUN(test_strips);
    TEST_MAIN_END();
}
