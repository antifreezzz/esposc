// Геометрия и попадания экрана настроек OVL_SYS: не вылезает, не пересекается, яркость.
#include "pl_ia.h"
#include "pl_sys_ui.h"
#include "test.h"

TEST(test_sys_ui_layout_and_hits)
{
    int rx[10], ry[10], rw[10], rh[10];
    for (int i = 0; i < 10; i++) {
        CHECK(pl_sys_ui_rect(i, &rx[i], &ry[i], &rw[i], &rh[i]) == 1);
        CHECK(rx[i] >= 0 && ry[i] >= PL_IA_TOP_H);
        CHECK(rx[i] + rw[i] <= 480 && ry[i] + rh[i] <= 480);
        CHECK(rw[i] >= 44 && rh[i] >= 44);
    }
    CHECK(pl_sys_ui_rect(-1, &rx[0], &ry[0], &rw[0], &rh[0]) == 0);
    CHECK(pl_sys_ui_rect(10, &rx[0], &ry[0], &rw[0], &rh[0]) == 0);

    // Ни одна пара прямоугольников не пересекается.
    for (int i = 0; i < 10; i++) {
        for (int j = i + 1; j < 10; j++) {
            int ox = rx[i] < rx[j] + rw[j] && rx[j] < rx[i] + rw[i];
            int oy = ry[i] < ry[j] + rh[j] && ry[j] < ry[i] + rh[i];
            CHECK(!(ox && oy));
        }
    }

    // Неинтерактивные карточки не возвращаются из hit-теста.
    CHECK(pl_sys_ui_at(rx[PL_SYS_INFO_CARD] + 20, ry[PL_SYS_INFO_CARD] + 20) == PL_SYS_NONE);
    CHECK(pl_sys_ui_at(rx[PL_SYS_WIFI_NET] + 20, ry[PL_SYS_WIFI_NET] + 20) == PL_SYS_NONE);

    // Интерактивные элементы попадаются своим центром.
    const int interactive[] = {PL_SYS_BL, PL_SYS_WIFI_AUTO, PL_SYS_WIFI_AP, PL_SYS_WIFI_FORGET, PL_SYS_OTA_ENTER,
                               PL_SYS_AGENT, PL_SYS_SEQ_E3, PL_SYS_CONSOLE};
    for (size_t k = 0; k < sizeof interactive / sizeof interactive[0]; k++) {
        int id = interactive[k];
        CHECK(pl_sys_ui_at(rx[id] + rw[id] / 2, ry[id] + rh[id] / 2) == id);
    }

    // Поля и шапка вне элементов.
    CHECK(pl_sys_ui_at(2, 200) == PL_SYS_NONE);
    CHECK(pl_sys_ui_at(240, 20) == PL_SYS_NONE);
}

TEST(test_sys_ui_backlight_mapping)
{
    CHECK(pl_sys_bl_from_x(0) == 40);
    CHECK(pl_sys_bl_from_x(28) == 40);
    CHECK(pl_sys_bl_from_x(452) == 255);
    CHECK(pl_sys_bl_from_x(479) == 255);
    int mid = pl_sys_bl_from_x((28 + 452) / 2);
    CHECK(mid >= 145 && mid <= 150);

    CHECK(pl_sys_bl_pct(0) == 15);
    CHECK(pl_sys_bl_pct(40) == 15);
    CHECK(pl_sys_bl_pct(255) == 100);
    CHECK(pl_sys_bl_pct(300) == 100);
    int mid_pct = pl_sys_bl_pct(mid);
    CHECK(mid_pct >= 56 && mid_pct <= 59);
}

int main(void)
{
    RUN(test_sys_ui_layout_and_hits);
    RUN(test_sys_ui_backlight_mapping);
    TEST_MAIN_END();
}
