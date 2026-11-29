// Оверлей проектов: жест плитки (тап - загрузка, удержание 0.6 с - запись) и диалог подтверждения.
#include <string.h>

#include "pl_gesture.h"
#include "pl_preset_ui.h"
#include "test.h"

TEST(test_hold_release)
{
    CHECK(!pl_preset_hold(PL_PRESS_TAP, 0));
    CHECK(!pl_preset_hold(PL_PRESS_TAP, 30));
    CHECK(!pl_preset_hold(PL_PRESS_RELEASE, PL_PRESET_HOLD_MS - 1));
    CHECK(pl_preset_hold(PL_PRESS_RELEASE, PL_PRESET_HOLD_MS));
    CHECK(pl_preset_hold(PL_PRESS_RELEASE, 4000));
    // Мазок не запись, даже если палец провёл по экрану долго.
    CHECK(!pl_preset_hold(PL_PRESS_END, PL_PRESET_HOLD_MS));
    CHECK(!pl_preset_hold(PL_PRESS_END, 4000));
}

TEST(test_tile_action)
{
    // Тап
    CHECK(pl_proj_tile_action(0, 0, 0, 0) == PL_PROJ_ACT_NONE);                // пустой
    CHECK(pl_proj_tile_action(0, 1, 1, 0) == PL_PROJ_ACT_NONE);                // текущий
    CHECK(pl_proj_tile_action(0, 1, 1, 1) == PL_PROJ_ACT_NONE);                // текущий грязный
    CHECK(pl_proj_tile_action(0, 1, 0, 0) == PL_PROJ_ACT_ASK_LOAD);            // чужой чистый
    CHECK(pl_proj_tile_action(0, 1, 0, 1) == PL_PROJ_ACT_ASK_SAVE_FIRST);      // чужой, есть правки
    // Удержание
    CHECK(pl_proj_tile_action(1, 0, 0, 0) == PL_PROJ_ACT_SAVE);                // пустой
    CHECK(pl_proj_tile_action(1, 1, 1, 0) == PL_PROJ_ACT_SAVE);                // текущий
    CHECK(pl_proj_tile_action(1, 1, 1, 1) == PL_PROJ_ACT_SAVE);                // текущий грязный
    CHECK(pl_proj_tile_action(1, 1, 0, 0) == PL_PROJ_ACT_ASK_OVERWRITE);       // чужой занят
    CHECK(pl_proj_tile_action(1, 1, 0, 1) == PL_PROJ_ACT_ASK_OVERWRITE);       // чужие правки не теряются
}

TEST(test_dlg_buttons)
{
    CHECK(pl_proj_dlg_count(PL_PROJ_DLG_NONE) == 0);
    CHECK(pl_proj_dlg_count(PL_PROJ_DLG_LOAD) == 2);
    CHECK(pl_proj_dlg_count(PL_PROJ_DLG_OVERWRITE) == 2);
    CHECK(pl_proj_dlg_count(PL_PROJ_DLG_SAVE_FIRST) == 3);

    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_LOAD, 0), "LOAD"));
    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_LOAD, 1), "CANCEL"));
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_LOAD, 0) == PL_PROJ_ANS_LOAD);
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_LOAD, 1) == PL_PROJ_ANS_CANCEL);

    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_OVERWRITE, 0), "OVERWRITE"));
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_OVERWRITE, 0) == PL_PROJ_ANS_OVERWRITE);

    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_SAVE_FIRST, 0), "SAVE"));
    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_SAVE_FIRST, 1), "DISCARD"));
    CHECK(!strcmp(pl_proj_dlg_btn(PL_PROJ_DLG_SAVE_FIRST, 2), "CANCEL"));
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_SAVE_FIRST, 0) == PL_PROJ_ANS_SAVE);
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_SAVE_FIRST, 1) == PL_PROJ_ANS_DISCARD);
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_SAVE_FIRST, 2) == PL_PROJ_ANS_CANCEL);

    // Нет такой кнопки: пустая подпись и NONE.
    CHECK(pl_proj_dlg_ans(PL_PROJ_DLG_LOAD, 2) == PL_PROJ_ANS_NONE);
    CHECK(pl_proj_dlg_btn(PL_PROJ_DLG_LOAD, 2)[0] == '\0');
}

TEST(test_dlg_layout)
{
    int cx, cy, cw, ch;
    pl_proj_dlg_rect(&cx, &cy, &cw, &ch);
    // Карточка на экране 480x480, ниже шапки, кнопки внутри.
    CHECK(cx > 0 && cy > 40 && cx + cw < 480 && cy + ch < 480);
    CHECK(cw > 200 && ch > 120);

    for (int dlg = PL_PROJ_DLG_LOAD; dlg <= PL_PROJ_DLG_SAVE_FIRST; dlg++) {
        int n = pl_proj_dlg_count(dlg);
        int px[3], py[3], pw[3], ph[3];
        for (int i = 0; i < n; i++) {
            pl_proj_dlg_btn_rect(dlg, i, &px[i], &py[i], &pw[i], &ph[i]);
            CHECK(pw[i] > 60 && ph[i] > 30);
            CHECK(px[i] >= cx && py[i] >= cy && px[i] + pw[i] <= cx + cw && py[i] + ph[i] <= cy + ch);
            // Центр кнопки попадает в неё саму и только в неё.
            int hit = pl_proj_dlg_at(dlg, px[i] + pw[i] / 2, py[i] + ph[i] / 2);
            CHECK(hit == i);
            // Границы включены.
            CHECK(pl_proj_dlg_at(dlg, px[i], py[i]) == i);
            CHECK(pl_proj_dlg_at(dlg, px[i] + pw[i] - 1, py[i] + ph[i] - 1) == i);
        }
        for (int i = 0; i < n; i++) {
            for (int j = i + 1; j < n; j++) {
                int overlap = px[i] < px[j] + pw[j] && px[j] < px[i] + pw[i] &&
                              py[i] < py[j] + ph[j] && py[j] < py[i] + ph[i];
                CHECK(!overlap);
            }
        }
    }
}

TEST(test_dlg_hit_outside)
{
    int cx, cy, cw, ch;
    pl_proj_dlg_rect(&cx, &cy, &cw, &ch);
    CHECK(pl_proj_dlg_at(PL_PROJ_DLG_LOAD, 1, 1) == -1);
    CHECK(pl_proj_dlg_at(PL_PROJ_DLG_LOAD, 479, 479) == -1);
    CHECK(pl_proj_dlg_at(PL_PROJ_DLG_NONE, cx + cw / 2, cy + ch / 2) == -1);
    // Верх карточки - заголовок, не кнопка.
    CHECK(pl_proj_dlg_at(PL_PROJ_DLG_LOAD, cx + cw / 2, cy + 20) == -2);
    // Кнопки внизу: между ними зазор карточки.
    int ax, ay, aw, ah, bx, by, bw, bh;
    pl_proj_dlg_btn_rect(PL_PROJ_DLG_SAVE_FIRST, 0, &ax, &ay, &aw, &ah);
    pl_proj_dlg_btn_rect(PL_PROJ_DLG_SAVE_FIRST, 1, &bx, &by, &bw, &bh);
    CHECK(pl_proj_dlg_at(PL_PROJ_DLG_SAVE_FIRST, ax + aw + 2, ay + ah / 2) == -2);
}

int main(void)
{
    RUN(test_hold_release);
    RUN(test_tile_action);
    RUN(test_dlg_buttons);
    RUN(test_dlg_layout);
    RUN(test_dlg_hit_outside);
    TEST_MAIN_END();
}
