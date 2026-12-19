// Сцены: снимок, вызов сразу и переходом по тактам, лимит ручек на кусок, blob.
#include <stdlib.h>
#include <string.h>

#include "acid.h"
#include "acid_link.h"
#include "acid_scene.h"
#include "test.h"

static acid_synth_t s;
static acid_link_t l;
static acid_custom_t c;
static acid_scene_t sc;

static void reset(void)
{
    acid_synth_init(&s, 48000.0f);
    acid_link_init(&l);
    acid_custom_init(&c);
    acid_link_use_custom(&l, &c);
    acid_scene_init(&sc);
}

static void midi(int type)
{
    acid_midi_event_t e = {.type = (uint8_t)type};
    acid_synth_midi(&s, &e);
}

static int step(void)
{
    return acid_scene_step(&sc, &l, &s);
}

// Тик клока и шаг сцены после него (кусков между тиками в тесте по одному).
static void tick(int n)
{
    for (int i = 0; i < n; i++) {
        midi(ACID_MIDI_CLOCK);
        step();
    }
}

static void run_to_end(void)
{
    for (int i = 0; i < 10000 && sc.state != 0; i++) {
        step();
    }
}

// Кусков снятия «откуда» в начале перехода, до первой ручки.
#define PREP ((ACID_PAGES * (ACID_KNOBS - 1) + ACID_SCENE_SCAN_PER_CHUNK - 1) / ACID_SCENE_SCAN_PER_CHUNK)

static int knob(int page, int enc) { return acid_synth_knob(&s, page, enc); }
static void set(int page, int enc, int v) { acid_synth_set_knob(&s, page, enc, v); }

TEST(test_store_recall_instant_no_clock)
{
    reset();
    set(6, 2, 20);
    acid_scene_store(&sc, 0, &s, &c);
    CHECK(sc.used == 1 && sc.save == 1);
    set(6, 2, 90);
    CHECK(acid_scene_recall(&sc, 0, 4) == 1);
    run_to_end();
    CHECK(knob(6, 2) == 20);
    CHECK(sc.state == 0 && sc.cur == 0);
    CHECK(l.held[6][2] == 1); // как правка с панели: BSP подхватывает
}

TEST(test_per_chunk_limit)
{
    reset();
    acid_scene_store(&sc, 1, &s, &c);
    for (int p = 0; p <= 2; p++) {
        for (int e = 1; e < ACID_KNOBS; e++) {
            set(p, e, knob(p, e) == 3 ? 4 : 3);
        }
    }
    acid_scene_recall(&sc, 1, 0);
    for (int i = 0; i < PREP; i++) {
        step();
    }
    static acid_synth_t before;
    before = s;
    step();
    int changed = 0;
    for (int p = 0; p < ACID_PAGES; p++) {
        for (int e = 1; e < ACID_KNOBS; e++) {
            changed += acid_synth_knob(&s, p, e) != acid_synth_knob(&before, p, e);
        }
    }
    CHECK(changed > 0 && changed <= ACID_SCENE_PER_CHUNK);
    run_to_end();
    for (int e = 1; e < ACID_KNOBS; e++) {
        CHECK(knob(0, e) == sc.knob[1][0][e]);
    }
}

TEST(test_scan_limit)
{
    reset();
    set(9, 15, 70); // последняя штатная позиция обхода (дальше слои)
    acid_scene_store(&sc, 0, &s, &c);
    set(9, 15, 60);
    acid_scene_recall(&sc, 0, 0);
    for (int i = 0; i < PREP; i++) {
        step();
    }
    CHECK(knob(9, 15) == 60); // снятие «откуда» ручек не ставит
    step();
    CHECK(knob(9, 15) == 60); // за кусок просмотрено не больше ACID_SCENE_SCAN_PER_CHUNK позиций
    int steps = 1;
    while (knob(9, 15) != 70 && steps < 10) {
        step();
        steps++;
    }
    CHECK(steps == (9 * (ACID_KNOBS - 1) + 14) / ACID_SCENE_SCAN_PER_CHUNK + 1);
}

TEST(test_waits_for_bar)
{
    reset();
    set(0, 1, 30);
    acid_scene_store(&sc, 0, &s, &c);
    set(0, 1, 80);
    midi(ACID_MIDI_START);
    tick(10);
    acid_scene_recall(&sc, 0, 0);
    int at = -1;
    for (int t = 11; t <= 120 && at < 0; t++) {
        tick(1);
        if (knob(0, 1) == 30) {
            at = t;
        }
    }
    // Первый тик после Start - доля 1, оборот такта на 97-м; снятие «откуда» раскладывается на 3 куска,
    // первая ручка - в четвёртом (по куску на тик в тесте).
    CHECK(at == 97 + PREP);
}

TEST(test_morph_linear)
{
    reset();
    set(0, 1, 96);
    acid_scene_store(&sc, 0, &s, &c);
    set(0, 1, 0);
    midi(ACID_MIDI_START);
    tick(1);
    acid_scene_recall(&sc, 0, 1);
    tick(95); // до оборота такта
    CHECK(knob(0, 1) == 0);
    tick(1 + 48);
    CHECK(knob(0, 1) >= 43 && knob(0, 1) <= 50); // обход сканирует 50 позиций за тик
    tick(60);
    CHECK(knob(0, 1) == 96);
    CHECK(sc.state == 0);
}

TEST(test_list_jumps_at_start)
{
    reset();
    set(8, 6, 4); // дилэй 3/8
    acid_scene_store(&sc, 0, &s, &c);
    set(8, 6, 0);
    midi(ACID_MIDI_START);
    tick(1);
    acid_scene_recall(&sc, 0, 4);
    tick(96);
    tick(PREP + 2); // снятие, потом обход за блок: 3 куска
    CHECK(knob(8, 6) == 4);
}

TEST(test_type_first)
{
    reset();
    set(7, 1, 21); // синт 2 - modal
    set(7, 3, 99);
    acid_scene_store(&sc, 0, &s, &c);
    set(7, 3, 5); // память типа 21 теперь 5
    set(7, 1, 11);
    acid_scene_recall(&sc, 0, 0);
    run_to_end();
    CHECK(s.voice[1].sel_type == 21);
    CHECK(knob(7, 3) == 99);
}

TEST(test_recall_during_morph_starts_from_current)
{
    reset();
    set(0, 1, 0);
    acid_scene_store(&sc, 1, &s, &c);
    set(0, 1, 100);
    acid_scene_store(&sc, 0, &s, &c);
    set(0, 1, 0);
    midi(ACID_MIDI_START);
    tick(1);
    acid_scene_recall(&sc, 0, 2);
    tick(96 + 96); // половина перехода на 2 такта
    int mid = knob(0, 1);
    CHECK_NEAR(mid, 50, 3);
    acid_scene_recall(&sc, 1, 2);
    tick(95); // ждём черту такта: первый переход стоит
    CHECK(knob(0, 1) == mid);
    tick(1); // черта: второй переход от текущего значения
    CHECK(abs(knob(0, 1) - mid) <= 2);
}

TEST(test_empty_slot_ignored)
{
    reset();
    CHECK(acid_scene_recall(&sc, 3, 0) == 0);
    CHECK(acid_scene_recall(&sc, 8, 0) == 0);
    CHECK(sc.state == 0);
}

TEST(test_snap_rate)
{
    reset();
    set(0, 1, 127);
    acid_scene_store(&sc, 0, &s, &c);
    set(0, 1, 0);
    midi(ACID_MIDI_START);
    tick(1);
    acid_scene_recall(&sc, 0, 2);
    tick(95);
    int at[64], n = 0, steps = 0, r = 0;
    while (sc.state != 0 && steps < 1000) {
        midi(ACID_MIDI_CLOCK);
        steps++;
        r = step();
        if (r && n < 64) {
            at[n++] = steps;
        }
    }
    CHECK(sc.state == 0);
    CHECK(r == 1); // в конце снимок
    CHECK(n >= 2);
    for (int i = 1; i < n - 1; i++) {
        CHECK(at[i] - at[i - 1] >= ACID_SCENE_SNAP_EVERY); // промежуточные не чаще раза в 150 кусков
    }
    CHECK(at[0] >= ACID_SCENE_SNAP_EVERY);
}

TEST(test_user_values_restored)
{
    reset();
    acid_custom_edit(&c, 0, 2, 0, 0, 1, 0, 50); // макро на мастер
    c.val[0][2] = 77;
    acid_scene_store(&sc, 0, &s, &c);
    c.val[0][2] = 10;
    int master = knob(0, 1);
    acid_scene_recall(&sc, 0, 0);
    run_to_end();
    CHECK(c.val[0][2] == 77);
    CHECK(knob(0, 1) == master); // макро цели не двигает: мастер уже из сцены
    CHECK(l.custom_due == 0x3F);
}

TEST(test_blob_roundtrip_and_reject)
{
    static uint8_t blob[ACID_SCENE_BLOB];
    reset();
    set(0, 1, 33);
    acid_scene_store(&sc, 5, &s, &c);
    CHECK(acid_scene_export(&sc, blob, sizeof blob) == ACID_SCENE_BLOB);
    CHECK(acid_scene_export(&sc, blob, sizeof blob - 1) == 0);
    static acid_scene_t d;
    acid_scene_init(&d);
    CHECK(acid_scene_import(&d, blob, sizeof blob) == 1);
    CHECK(d.used == (1 << 5) && d.knob[5][0][1] == 33);
    acid_scene_init(&d);
    CHECK(acid_scene_import(&d, blob, sizeof blob - 1) == 0);
    blob[1] ^= 1;
    CHECK(acid_scene_import(&d, blob, sizeof blob) == 0);
    blob[1] ^= 1;
    blob[sizeof blob - 1] = 200; // значение вне хода
    CHECK(acid_scene_import(&d, blob, sizeof blob) == 0);
    CHECK(d.used == 0);
}

TEST(test_recall_holds_user_slots)
{
    reset();
    acid_custom_edit(&c, 0, 2, 0, 0, 1, 0, 50); // макро
    acid_custom_edit(&c, 0, 3, 0, 6, 2, 0, 127); // псевдоним
    acid_scene_store(&sc, 0, &s, &c);
    acid_scene_recall(&sc, 0, 0);
    run_to_end();
    CHECK(l.held[ACID_USER_FIRST][2] == 1 && l.held[ACID_USER_FIRST][3] == 1); // BSP подхватывает и свои слоты
    CHECK(l.held[10][4] == 0); // пустой слот не держим
}

// Старые blob сцен отвергаются чисто: версии 1..5 и чужие размеры.
TEST(test_scene_old_blobs_rejected)
{
    static uint8_t old[4 + 1 + 8 * 10 * 16 + 8 * 6 * 16];
    static uint8_t blob[ACID_SCENE_BLOB];
    memset(old, 0, sizeof old);
    reset();
    set(6, 2, 77);
    acid_scene_store(&sc, 0, &s, &c);
    CHECK(acid_scene_export(&sc, blob, sizeof blob) == ACID_SCENE_BLOB);
    CHECK(memcmp(blob, "SCN\x06", 4) == 0);
    memcpy(old, "SCN\x01", 4);
    old[4] = 1;
    acid_scene_t d;
    acid_scene_init(&d);
    CHECK(acid_scene_import(&d, old, sizeof old) == 0);
    for (int ver = 1; ver <= 5; ver++) {
        blob[3] = (uint8_t)ver;
        CHECK(acid_scene_import(&d, blob, sizeof blob) == 0);
    }
    blob[3] = 6;
    CHECK(acid_scene_import(&d, blob, sizeof blob) == 1);
    CHECK(d.knob[0][6][2] == 77);
    CHECK(acid_scene_import(&d, blob, sizeof blob - 1) == 0);
    blob[3] = 0;
    CHECK(acid_scene_import(&d, blob, sizeof blob) == 0);
}

TEST(test_scene_skips_grids_actions)
{
    reset();
    set(ACID_PAGE_GRIDS, DRM_ON, 1);
    set(ACID_PAGE_GRIDS, DRM_X, 30);
    acid_scene_store(&sc, 0, &s, &c);
    set(ACID_PAGE_GRIDS, DRM_ON, 0);
    set(ACID_PAGE_GRIDS, DRM_X, 90);
    CHECK(acid_scene_recall(&sc, 0, 0) == 1);
    run_to_end();
    CHECK(knob(ACID_PAGE_GRIDS, DRM_X) == 30);
    CHECK(knob(ACID_PAGE_GRIDS, DRM_ON) == 0); // вкл - действие, не звук: сцена его не трогает
    CHECK(sc.knob[0][ACID_PAGE_GRIDS][DRM_FILL_NOW] == 0xFF);
}

// Сцена до этапа Grids (12 страниц): старая запись отвергается, текущая - нет.
TEST(test_scene_v2_import)
{
    static uint8_t old[4 + 1 + 8 * 12 * 16 + 8 * 6 * 16];
    memset(old, 0, sizeof old);
    memcpy(old, "SCN\x02", 4);
    old[4] = 1;
    reset();
    acid_scene_t d;
    acid_scene_init(&d);
    CHECK(acid_scene_import(&d, old, sizeof old) == 0);
}

TEST(test_custom_targets_grids)
{
    reset();
    CHECK(acid_custom_edit(&c, 0, 1, 0, ACID_PAGE_GRIDS, DRM_FILL_NOW, 0, 127) == 1);
}

TEST(test_scene_layer_type_jumps)
{
    reset();
    set(ACID_PAGE_LAYER1, 1, 21); // слой синта 1 - modal
    set(ACID_PAGE_LAYER1, 3, 99);
    acid_scene_store(&sc, 0, &s, &c);
    set(ACID_PAGE_LAYER1, 3, 5);
    set(ACID_PAGE_LAYER1, 1, ACID_TYPE_OFF);
    acid_scene_recall(&sc, 0, 4);
    int mid = 0; // переход по тактам: тип прыгает, а не перебирает модели по пути
    for (int i = 0; i < 4 * ACID_SCENE_BAR * 4; i++) {
        if (i % 4 == 0) {
            midi(ACID_MIDI_CLOCK);
        }
        step();
        int t = s.voice[2].sel_type;
        mid |= t != ACID_TYPE_OFF && t != 21;
    }
    run_to_end();
    CHECK(!mid);
    CHECK(s.voice[2].sel_type == 21);
    CHECK(knob(ACID_PAGE_LAYER1, 3) == 99);
}

// Сцена помнит рисунок и свинг Grids; это списки - при переходе по тактам прыгают, а не перебирают рисунки.
TEST(test_scene_grids_pattern)
{
    reset();
    set(ACID_PAGE_GRIDS, DRM_SRC, 7);
    set(ACID_PAGE_GRIDS, DRM_SWING, 2);
    acid_scene_store(&sc, 0, &s, &c);
    set(ACID_PAGE_GRIDS, DRM_SRC, 1);
    set(ACID_PAGE_GRIDS, DRM_SWING, 0);
    CHECK(acid_scene_recall(&sc, 0, 4) == 1);
    run_to_end();
    CHECK(knob(ACID_PAGE_GRIDS, DRM_SRC) == 7 && knob(ACID_PAGE_GRIDS, DRM_SWING) == 2);
    CHECK(sc.jump[ACID_PAGE_GRIDS][DRM_SRC] == 1 && sc.jump[ACID_PAGE_GRIDS][DRM_SWING] == 1);
}

int main(void)
{
    RUN(test_scene_grids_pattern);
    RUN(test_scene_layer_type_jumps);
    RUN(test_scene_old_blobs_rejected);
    RUN(test_scene_skips_grids_actions);
    RUN(test_scene_v2_import);
    RUN(test_custom_targets_grids);
    RUN(test_store_recall_instant_no_clock);
    RUN(test_per_chunk_limit);
    RUN(test_scan_limit);
    RUN(test_waits_for_bar);
    RUN(test_morph_linear);
    RUN(test_list_jumps_at_start);
    RUN(test_type_first);
    RUN(test_recall_during_morph_starts_from_current);
    RUN(test_empty_slot_ignored);
    RUN(test_snap_rate);
    RUN(test_user_values_restored);
    RUN(test_blob_roundtrip_and_reject);
    RUN(test_recall_holds_user_slots);
    TEST_MAIN_END();
}
