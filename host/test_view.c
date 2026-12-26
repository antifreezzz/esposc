// Вид ячейки сетки для любой страницы 0..15: штатные - как подписи, свои - псевдоним и макро.
#include <string.h>

#include "pl_view.h"
#include "pl_nav.h"
#include "pl_ia.h"
#include "test.h"

static pl_model_t m;
static pl_cell_t c;

static void setup(void)
{
    pl_model_init(&m);
    m.have = 1;
    m.user_have = 0x3F;
}

TEST(test_standard_cell)
{
    setup();
    m.raw[8][6] = 3;
    m.held[8][6] = 1;
    pl_view_cell(&m, 8, 6, &c);
    CHECK(strcmp(c.label, "DLY TIME") == 0);
    CHECK(c.v == 3 && c.lo == 0 && c.hi == 4 && strcmp(c.text, "1/4") == 0);
    CHECK(c.held == 1 && c.color == pl_knob_color(8, 6, m.raw[8]));
    CHECK(c.src == NULL); // штатная страница: источник - она сама
    pl_view_cell(&m, 0, 15, &c);
    CHECK(c.label == NULL);
    CHECK(c.skip == -1);
    pl_view_cell(&m, PL_PAGE_LAYER1, 1, &c);
    CHECK(c.skip == -1); // в списке типов 0..29 пропусков нет
    pl_view_cell(&m, 8, 6, &c);
    CHECK(c.skip == -1);
}

TEST(test_reverb_cell)
{
    setup();
    m.reverb[1] = 33;
    m.reverb_held[1] = 1;
    pl_view_cell(&m, PL_PAGE_REVERB, 1, &c);
    CHECK(strcmp(c.label, "RVB V1") == 0);
    CHECK(c.v == 33 && c.lo == 0 && c.hi == 127 && strcmp(c.text, "33") == 0);
    CHECK(c.held == 1 && c.eff == -1 && c.color == pl_knob_color(PL_PAGE_REVERB, 1, m.reverb));
    pl_view_cell(&m, PL_PAGE_REVERB, 4, &c);
    CHECK(strcmp(c.label, "RVB V4") == 0);
    pl_view_cell(&m, PL_PAGE_REVERB, 7, &c);
    CHECK(strcmp(c.label, "DAMP") == 0);
    pl_view_cell(&m, PL_PAGE_REVERB, 9, &c);
    CHECK(c.label == NULL);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_REVERB), "REVERB") == 0);
    CHECK(pl_view_page_color(PL_PAGE_REVERB) == pl_page_color(8));
    CHECK(pl_page_bsp(PL_PAGE_REVERB) == -1);
}

// Вкладка MIX инструмента: ячейка показывает цель (подпись, значение, подхват), под именем - страница-источник.
TEST(test_mix_cell_shows_target)
{
    setup();
    m.raw[PL_PAGE_BUS][1] = 97; // громкость V1 в шине BUS
    m.held[PL_PAGE_BUS][1] = 1;
    pl_view_cell(&m, PL_PAGE_MIX_SYN1, 1, &c);
    pl_cell_t t;
    pl_view_cell(&m, PL_PAGE_BUS, 1, &t);
    CHECK(c.label && strcmp(c.label, t.label) == 0 && c.v == 97 && c.held == 1 && c.color == t.color);
    CHECK(c.src && strcmp(c.src, pl_page_name(PL_PAGE_BUS)) == 0 && c.src_color == pl_page_color(PL_PAGE_BUS));
    int tp, te;
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_SYN1, 1, &tp, &te) && tp == PL_PAGE_BUS && te == 1);
    CHECK(!pl_view_mix(&m, 0, 3, &tp, &te) && !pl_view_mix(&m, PL_USER_FIRST, 1, &tp, &te));
    // TRANS по типу синта: 303 - E10, Plaits - E9, у чашки SHAPE
    m.raw[PL_PAGE_SYNTH1][1] = 0;
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_V1, 4, &tp, &te) && tp == PL_PAGE_SYNTH1 && te == 9);
    m.raw[PL_PAGE_SYNTH1][1] = 4;
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_V1, 4, &tp, &te) && te == 8);
    m.raw[PL_PAGE_SYNTH1][1] = PL_TYPE_PETRI;
    pl_view_cell(&m, PL_PAGE_MIX_V1, 4, &c);
    CHECK(c.label && pl_view_mix(&m, PL_PAGE_MIX_V1, 4, &tp, &te));
    CHECK(tp == PL_SHAPE1 && te == SH_TRANS && c.v == 64);
    // V4 MIX симметричен: OFF скрывает TRANS и перегруз, при активном типе - своя шина BUS V4.
    m.raw[PL_PAGE_LAYER1 + 1][1] = PL_TYPE_OFF;
    pl_view_cell(&m, PL_PAGE_MIX_V4, 4, &c);
    CHECK(c.label == NULL);
    m.raw[PL_PAGE_LAYER1 + 1][1] = 0;
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_V4, 2, &tp, &te) && tp == PL_PAGE_BUS && te == 11);
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_V4, 4, &tp, &te) && tp == PL_PAGE_LAYER1 + 1 && te == 9);
    CHECK(pl_view_mix(&m, PL_PAGE_MIX_V4, 8, &tp, &te) && tp == PL_PAGE_REVERB && te == 4);
    pl_view_cell(&m, PL_PAGE_MIX_V1, 12, &c);
    CHECK(c.label == NULL); // пустой слот
    pl_view_cell(&m, PL_PAGE_MIX_DRUMS, 5, &c); // крэш: громкость
    pl_view_cell(&m, 2, 1, &t);
    CHECK(c.label && strcmp(c.label, t.label) == 0 && strcmp(c.src, pl_page_name(2)) == 0);
}

TEST(test_mix_page_name_and_color)
{
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MIX_DRUMS), "DRUMS MIX") == 0);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MIX_V1), "V1 MIX") == 0);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MIX_V2), "V2 MIX") == 0);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MIX_V3), "V3 MIX") == 0);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MIX_V4), "V4 MIX") == 0);
    CHECK(pl_view_page_color(PL_PAGE_MIX_DRUMS) == pl_page_color(1));
    CHECK(pl_view_page_color(PL_PAGE_MIX_V1) == pl_page_color(PL_PAGE_SYNTH1));
    CHECK(pl_view_page_color(PL_PAGE_MIX_V2) == pl_page_color(PL_PAGE_SYNTH1 + 1));
    CHECK(pl_view_page_color(PL_PAGE_MIX_V3) == pl_page_color(PL_PAGE_LAYER1));
    CHECK(pl_view_page_color(PL_PAGE_MIX_V4) == pl_page_color(PL_PAGE_LAYER1 + 1));
}

TEST(test_alias_cell_shows_target)
{
    setup();
    m.raw[6][2] = 88;
    m.user_t[0][4][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    m.user_val[0][4] = 88;
    m.user_held[0][4] = 1;
    pl_view_cell(&m, PL_USER_FIRST, 4, &c);
    CHECK(strcmp(c.label, "CUTOFF") == 0);
    CHECK(c.v == 88 && c.lo == 0 && c.hi == 127 && strcmp(c.text, "88") == 0);
    CHECK(c.held == 1 && c.color == pl_knob_color(6, 2, m.raw[6]));
    m.raw[6][2] = 20; // цель двинули на родной странице: псевдоним за ней
    pl_view_cell(&m, PL_USER_FIRST, 4, &c);
    CHECK(c.v == 20);
}

TEST(test_macro_cell_own_value)
{
    setup();
    m.raw[6][2] = 88;
    m.user_t[1][2][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    m.user_t[1][2][1] = (pl_target_t){8 << 4 | 3, 0, 60};
    m.user_val[1][2] = 40;
    pl_view_cell(&m, PL_USER_FIRST + 1, 2, &c);
    CHECK(strcmp(c.label, "CUTOFF +1") == 0);
    CHECK(c.v == 40 && c.lo == 0 && c.hi == 127 && strcmp(c.text, "40") == 0 && c.bipolar == 0);
    pl_view_cell(&m, PL_USER_FIRST + 1, 3, &c);
    CHECK(c.label == NULL);
}

TEST(test_user_cell_without_frame_empty)
{
    setup();
    m.user_have = 0;
    m.user_t[0][1][0] = (pl_target_t){0 << 4 | 1, 0, 127};
    pl_view_cell(&m, PL_USER_FIRST, 1, &c);
    CHECK(c.label == NULL);
}

TEST(test_user_cell_source)
{
    setup();
    m.user_t[0][4][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    pl_view_cell(&m, PL_USER_FIRST, 4, &c);
    CHECK(c.src && strcmp(c.src, "V1") == 0 && c.src_color == pl_page_color(6));
    m.user_t[0][4][1] = (pl_target_t){6 << 4 | 3, 0, 60}; // макро на одной странице
    pl_view_cell(&m, PL_USER_FIRST, 4, &c);
    CHECK(c.src && strcmp(c.src, "V1") == 0 && c.src_color == pl_page_color(6));
    m.user_t[0][4][2] = (pl_target_t){8 << 4 | 3, 0, 60};
    pl_view_cell(&m, PL_USER_FIRST, 4, &c);
    CHECK(c.src && strcmp(c.src, "2 PAGES") == 0);
}

TEST(test_target_lookup)
{
    setup();
    m.user_t[1][2][0] = (pl_target_t){6 << 4 | 2, 0, 127};
    m.user_t[1][2][1] = (pl_target_t){8 << 4 | 3, 0, 60};
    int e = -1;
    CHECK(pl_view_target(&m, PL_USER_FIRST + 1, 2, 0, &e) == 6 && e == 2);
    CHECK(pl_view_target(&m, PL_USER_FIRST + 1, 2, 1, &e) == 8 && e == 3);
    CHECK(pl_view_target(&m, PL_USER_FIRST + 1, 2, 2, &e) == -1);
    CHECK(pl_view_target(&m, PL_USER_FIRST + 1, 2, 4, &e) == -1);
    CHECK(pl_view_target(&m, 6, 2, 0, &e) == -1); // штатная страница целей не имеет
    m.user_have = 0;
    CHECK(pl_view_target(&m, PL_USER_FIRST + 1, 2, 0, &e) == -1);
}

TEST(test_page_names_and_colors)
{
    CHECK(strcmp(pl_view_page_name(9), "TONAL") == 0);
    CHECK(strcmp(pl_view_page_name(10), "V3") == 0);
    CHECK(strcmp(pl_view_page_name(11), "V4") == 0);
    CHECK(pl_view_page_color(10) == pl_page_color(6) && pl_view_page_color(11) == pl_page_color(7));
    CHECK(strcmp(pl_view_page_name(PL_USER_FIRST), "MACRO") == 0);
    CHECK(strcmp(pl_view_page_name(PL_USER_FIRST + 5), "USER 6") == 0);
    CHECK(strcmp(pl_view_page_name(PL_PAGE_MOD1), "MOD 1") == 0); // за вкладками MIX - модуляторы
    CHECK(strcmp(pl_view_page_name(PL_PAGE_PITCH), "PITCH") == 0);
    CHECK(pl_view_page_name(PL_VIEW_PAGES) == NULL); // за последней страницей ничего нет
    CHECK(pl_view_page_color(3) == pl_page_color(3));
    CHECK(pl_view_page_color(12) != 0);
}

TEST(test_page_bsp_numbers)
{
    CHECK(pl_page_bsp(0) == 0 && pl_page_bsp(9) == 9);
    CHECK(pl_page_bsp(10) == 16 && pl_page_bsp(11) == 17);
    CHECK(pl_page_bsp(PL_USER_FIRST) == 10 && pl_page_bsp(PL_USER_FIRST + 5) == 15);
}

// Статус в шапке: без связи, дрон, live, в демо - имя песни.
TEST(test_status_text)
{
    static pl_model_t sm;
    pl_model_init(&sm);
    CHECK(strcmp(pl_view_status(&sm, 0), "NO LINK") == 0);
    sm.mode = 1;
    CHECK(strcmp(pl_view_status(&sm, 1), "LIVE") == 0);
    sm.demo = PL_DEMO_DRONE;
    CHECK(strcmp(pl_view_status(&sm, 1), "DRONE") == 0);
    sm.mode = 0;
    CHECK(strcmp(pl_view_status(&sm, 1), "DRONE") == 0);
    sm.demo = PL_DEMO_METAL;
    CHECK(strcmp(pl_view_status(&sm, 1), "METAL") == 0);
    sm.demo = PL_DEMO_ACID;
    CHECK(strcmp(pl_view_status(&sm, 1), "ACID") == 0);
    sm.demo = 9; // чужой номер от синта новее панели
    CHECK(strcmp(pl_view_status(&sm, 1), "DEMO") == 0);
}

TEST(test_status_seq)
{
    pl_model_t sm;
    pl_model_init(&sm);
    sm.have = 1;
    sm.demo = PL_DEMO_SEQ;
    CHECK(strcmp(pl_view_status(&sm, 1), "SEQ") == 0);
}

TEST(test_pitch_cell)
{
    setup();
    m.pitch[3] = 4;
    m.pitch_held[3] = 1;
    pl_view_cell(&m, PL_PAGE_PITCH, 3, &c);
    CHECK(strcmp(c.label, "TUNING") == 0 && strcmp(c.text, "RAST") == 0);
    CHECK(c.v == 4 && c.lo == 0 && c.hi == 5 && c.held == 1);
    pl_view_cell(&m, PL_PAGE_PITCH, 4, &c);
    CHECK(strcmp(c.label, "V1/3 GAT") == 0);
    pl_view_cell(&m, PL_PAGE_PITCH, 6, &c);
    CHECK(c.label == NULL);
    CHECK(pl_view_page_color(PL_PAGE_PITCH) == pl_page_color(6));
    CHECK(pl_page_bsp(PL_PAGE_PITCH) == -1);
}

TEST(test_voice_actions)
{
    setup();
    const char *actions[4];
    for (int v = 0; v < 4; v++) {
        int g = PL_GRP_V1 + v;
        int page = pl_ia_tab(g, 0)->page;
        m.raw[page][1] = 0;
        CHECK(pl_view_voice_actions(&m, page, actions) == 4);
        for (int draw = 0; draw < 2; draw++) {
            m.raw[page][1] = draw ? PL_TYPE_DRAW : PL_TYPE_PETRI;
            int n = pl_view_voice_actions(&m, page, actions);
            CHECK(n == 4);
            CHECK(!strcmp(actions[0], "SHAPE") && !strcmp(actions[1], draw ? "DRAW" : "DISH"));
            CHECK(!strcmp(actions[2], "PATCH") && !strcmp(actions[3], "+MOD"));
            for (int i = 0; i < n; i++) {
                int x0, x1;
                pl_nav_act_rect(g, n, i, &x0, &x1);
                int x = (x0 + x1) / 2;
                CHECK(x1 - x0 >= 44 && pl_nav_act_tap(g, n, x, 55, x, 55) == i);
            }
        }
        CHECK(pl_view_voice_actions(&m, pl_ia_tab(g, 2)->page, actions) == 3);
    }
}

int main(void)
{
    RUN(test_voice_actions);
    RUN(test_page_bsp_numbers);
    RUN(test_standard_cell);
    RUN(test_reverb_cell);
    RUN(test_alias_cell_shows_target);
    RUN(test_macro_cell_own_value);
    RUN(test_user_cell_without_frame_empty);
    RUN(test_user_cell_source);
    RUN(test_target_lookup);
    RUN(test_page_names_and_colors);
    RUN(test_status_text);
    RUN(test_status_seq);
    RUN(test_mix_cell_shows_target);
    RUN(test_mix_page_name_and_color);
    RUN(test_pitch_cell);
    TEST_MAIN_END();
}
