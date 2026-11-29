// Политика питания при подъеме WiFi-режима (OTA/AGENT): подсветка и лимит попыток.
#include "pl_bootmode.h"
#include "test.h"

TEST(test_bootmode_try_enter)
{
    CHECK(pl_bootmode_try(0) == PL_BOOTMODE_ENTER);
    CHECK(pl_bootmode_try(1) == PL_BOOTMODE_ENTER);
    CHECK(pl_bootmode_try(PL_BOOTMODE_TRY_MAX - 1) == PL_BOOTMODE_ENTER);
}

TEST(test_bootmode_try_fallback)
{
    // Петля brownout: каждая перезагрузка снова ведет в WiFi-режим. На пределе отступаем в UI.
    CHECK(pl_bootmode_try(PL_BOOTMODE_TRY_MAX) == PL_BOOTMODE_FALLBACK);
    CHECK(pl_bootmode_try(PL_BOOTMODE_TRY_MAX + 5) == PL_BOOTMODE_FALLBACK);
    CHECK(pl_bootmode_try(-1) == PL_BOOTMODE_ENTER);
}

TEST(test_bootmode_backlight_wifi_down)
{
    // Пока WiFi поднимается, подсветка выключена: ее ток и пик WiFi на 5 В не складываются.
    CHECK(pl_bootmode_backlight(255, 0) == 0);
    CHECK(pl_bootmode_backlight(120, 0) == 0);
    CHECK(pl_bootmode_backlight(0, 0) == 0);
}

TEST(test_bootmode_backlight_wifi_up)
{
    CHECK(pl_bootmode_backlight(255, 1) == PL_BOOTMODE_BL_CAP);
    CHECK(pl_bootmode_backlight(PL_BOOTMODE_BL_CAP, 1) == PL_BOOTMODE_BL_CAP);
    CHECK(pl_bootmode_backlight(100, 1) == 100);
    CHECK(pl_bootmode_backlight(0, 1) == 0);
    CHECK(pl_bootmode_backlight(-3, 1) == 0);
}

int main(void)
{
    RUN(test_bootmode_try_enter);
    RUN(test_bootmode_try_fallback);
    RUN(test_bootmode_backlight_wifi_down);
    RUN(test_bootmode_backlight_wifi_up);
    TEST_MAIN_END();
}
