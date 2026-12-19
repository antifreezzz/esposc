// Быстрая привязка модулятора (+MOD / мультитач): разрешение целей, назначение, отвязка и раскладка OVL_QMOD.
#include <string.h>

#include "pl_qmod.h"
#include "test.h"

static pl_model_t m;

static void setup(void)
{
    pl_model_init(&m);
    m.have = 1;
    m.mod_have = 0x0F;
    m.user_have = 0x3F;
    for (int k = 0; k < PL_MOD_PAGES; k++) {
        m.mod_knob[k][8] = 127;
        for (int i = 0; i < PL_MOD_TARGETS; i++) {
            m.mod_knob[k][9 + i] = 64;
        }
    }
    m.raw[PL_PAGE_LAYER1][1] = 0; // V3 = 303
}

TEST(test_qmod_resolve)
{
    setup();
    int tp = -1, te = -1;
    // Прямые ручки: V1 CUTOFF {6, 2}, DRUMS SN SNAP {1, 11}, V3 CUTOFF {10, 2}.
    CHECK(pl_qmod_resolve(&m, 6, 2, &tp, &te) && tp == 6 && te == 2);
    CHECK(pl_qmod_resolve(&m, 1, 11, &tp, &te) && tp == 1 && te == 11);
    CHECK(pl_qmod_resolve(&m, 10, 2, &tp, &te) && tp == 10 && te == 2);

    // Псевдонимы MIX -> штатная цель.
    CHECK(pl_qmod_resolve(&m, PL_PAGE_MIX_V1, 1, &tp, &te) && tp == PL_PAGE_BUS && te == 1);
    CHECK(pl_qmod_resolve(&m, PL_PAGE_MIX_V2, 5, &tp, &te) && tp == 7 && te == 13);
    CHECK(pl_qmod_resolve(&m, PL_PAGE_MIX_V3, 2, &tp, &te) && tp == PL_PAGE_BUS && te == 8);
    CHECK(pl_qmod_resolve(&m, PL_PAGE_MIX_DRUMS, 1, &tp, &te) && tp == 0 && te == 5);
    CHECK(pl_qmod_resolve(&m, PL_PAGE_BUS, 2, &tp, &te) && tp == PL_PAGE_BUS && te == 2);

    // Одиночный псевдоним MACRO разрешается, многоцелевой макрос отвергается.
    m.user_t[0][1][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    CHECK(pl_qmod_resolve(&m, PL_USER_FIRST, 1, &tp, &te) && tp == 6 && te == 2);
    m.user_t[0][2][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    m.user_t[0][2][1] = (pl_target_t){6 << 4 | 3, 0, 100};
    CHECK(!pl_qmod_resolve(&m, PL_USER_FIRST, 2, &tp, &te));

    // Списки, переключатели и служебные страницы модулятору недоступны.
    CHECK(!pl_qmod_resolve(&m, 6, 1, &tp, &te));               // TYPE
    CHECK(!pl_qmod_resolve(&m, 6, 7, &tp, &te));               // WAVE 303
    CHECK(!pl_qmod_resolve(&m, PL_PAGE_MIX_V1, 4, &tp, &te));  // TRANS 303
    CHECK(!pl_qmod_resolve(&m, PL_PAGE_REVERB, 1, &tp, &te));  // REVERB subpage
    CHECK(!pl_qmod_resolve(&m, PL_PAGE_PITCH, 1, &tp, &te));   // PITCH subpage
    CHECK(!pl_qmod_resolve(&m, PL_PAGE_MOD1, 2, &tp, &te));    // сам MOD
    CHECK(!pl_qmod_resolve(&m, 9, 2, &tp, &te));               // TONAL
}

TEST(test_qmod_find_assign_unlink)
{
    setup();
    int free_idx = -1;
    CHECK(pl_qmod_find(&m, 0, 6, 2, &free_idx) == -1 && free_idx == 0);
    CHECK(pl_qmod_default_mod(&m, 6, 2) == 0);

    // Назначаем M1 первым свободным слотом (0), затем сдвигаем глубину повторно без нового PL_MOD_EDIT.
    pl_mod_edit_t ed;
    int has_ed = 0, denc = -1;
    CHECK(pl_qmod_set_depth(&m, 0, 6, 2, 100, &ed, &has_ed, &denc));
    CHECK(has_ed == 1 && ed.mod == 0 && ed.idx == 0 && ed.page == 6 && ed.enc == 2);
    CHECK(denc == 9 && m.mod_knob[0][9] == 100 && m.mod_t[0][0].page == 6 && m.mod_t[0][0].enc == 2);
    CHECK(pl_qmod_find(&m, 0, 6, 2, &free_idx) == 0);

    has_ed = 1;
    CHECK(pl_qmod_set_depth(&m, 0, 6, 2, 30, &ed, &has_ed, &denc));
    CHECK(has_ed == 0 && denc == 9 && m.mod_knob[0][9] == 30);

    // Если M1 переполнен 4 другими целями, default_mod выбирает M2.
    m.mod_t[0][1] = (pl_mod_target_t){6, 3};
    m.mod_t[0][2] = (pl_mod_target_t){6, 4};
    m.mod_t[0][3] = (pl_mod_target_t){6, 5};
    CHECK(pl_qmod_default_mod(&m, 7, 2) == 1);
    CHECK(pl_qmod_default_mod(&m, 6, 3) == 0); // уже есть в M1

    // Переполнен и чужая цель не лезет.
    CHECK(pl_qmod_find(&m, 0, 7, 2, &free_idx) == -1 && free_idx == -1);
    CHECK(!pl_qmod_set_depth(&m, 0, 7, 2, 90, &ed, &has_ed, &denc));

    // Отвязка сбрасывает слот в PL_NONE и глубину в 64.
    CHECK(pl_qmod_unlink(&m, 0, 6, 3, &ed));
    CHECK(ed.mod == 0 && ed.idx == 1 && ed.page == PL_NONE && ed.enc == 0);
    CHECK(m.mod_t[0][1].page == PL_NONE && m.mod_knob[0][10] == 64);
    CHECK(!pl_qmod_unlink(&m, 0, 7, 2, &ed));
}

TEST(test_qmod_layout_and_hits)
{
    static const int PARS[3][2] = {{0, 0}, {0, 3}, {PL_MOD_SHAPE_ENV, 0}}; // FREE LFO, SYNC LFO, ENV
    for (int mode = 0; mode < 3; mode++) {
        int shape = PARS[mode][0], sync = PARS[mode][1];
        int rx[32], ry[32], rw[32], rh[32], n = 0;
        for (int id = 1; id < PL_QM_IDS; id++) {
            int max_i = id == PL_QM_MOD ? 4 : id == PL_QM_SHAPE ? 8 : id == PL_QM_QUICK ? PL_QMOD_QUICK_N : 1;
            for (int i = 0; i < max_i; i++) {
                int x, y, w, h;
                if (!pl_qmod_rect(id, i, shape, sync, &x, &y, &w, &h)) {
                    continue;
                }
                CHECK(x >= 8 && y >= 46 && x + w <= 472 && y + h <= 474 && w >= 40 && h >= 40);
                int got_i = -1;
                CHECK(pl_qmod_at(x + w / 2, y + h / 2, shape, sync, &got_i) == id && got_i == i);
                CHECK(pl_qmod_at(x, y, shape, sync, &got_i) == id && got_i == i);
                CHECK(pl_qmod_at(x + w - 1, y + h - 1, shape, sync, &got_i) == id && got_i == i);
                for (int j = 0; j < n; j++) {
                    int ov = x < rx[j] + rw[j] && rx[j] < x + w && y < ry[j] + rh[j] && ry[j] < y + h;
                    CHECK(!ov);
                }
                rx[n] = x, ry[n] = y, rw[n] = w, rh[n] = h, n++;
            }
        }
        if (mode == 1) { // у синхронизированного LFO RATE скрыт
            int x, y, w, h;
            CHECK(!pl_qmod_rect(PL_QM_PAR1, 0, shape, sync, &x, &y, &w, &h));
        }
    }

    // Ползунки: края дают 0 и 127, за краями зажато.
    int x, y, w, h;
    CHECK(pl_qmod_rect(PL_QM_DEPTH, 0, 0, 0, &x, &y, &w, &h));
    CHECK(pl_qmod_bar_val(PL_QM_DEPTH, 0, 0, x) == 0);
    CHECK(pl_qmod_bar_val(PL_QM_DEPTH, 0, 0, x + w - 1) == 127);
    CHECK(pl_qmod_bar_val(PL_QM_DEPTH, 0, 0, x - 30) == 0);
    CHECK(pl_qmod_bar_val(PL_QM_DEPTH, 0, 0, x + w + 30) == 127);
    int mid = pl_qmod_bar_val(PL_QM_DEPTH, 0, 0, x + w / 2);
    CHECK(mid >= 62 && mid <= 65);

    // Быстрые кнопки TRIG при ENV: V1..V4 NOTE -> 1..4 (NOTE1..NOTE4), барабаны -> KICK (7).
    CHECK(pl_qmod_trig_val(6, 0) == 1 && pl_qmod_trig_val(10, 0) == 3);
    CHECK(pl_qmod_trig_val(7, 0) == 2 && pl_qmod_trig_val(11, 0) == 4);
    CHECK(pl_qmod_trig_val(1, 0) == 7); // барабаны -> KICK
    CHECK(pl_qmod_sync_val(0) == 0 && pl_qmod_sync_val(1) == 1 && pl_qmod_sync_val(5) == 7);
}

int main(void)
{
    RUN(test_qmod_resolve);
    RUN(test_qmod_find_assign_unlink);
    RUN(test_qmod_layout_and_hits);
    TEST_MAIN_END();
}
