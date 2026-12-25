// Модель экрана панели: снимок, события ручек, всплывашка, запрос снимка.
#include "pl_model.h"
#include "test.h"

#include <string.h>

static pl_model_t m;

static void knob(int page, int enc, int value, int src, int pos, int held, uint32_t ms)
{
    pl_knob_t k = {(uint8_t)page, (uint8_t)enc, (uint8_t)value, (uint8_t)src, (uint8_t)pos, (uint8_t)held};
    pl_model_apply(&m, PL_KNOB, (const uint8_t *)&k, sizeof k, ms);
}

TEST(test_wave_frame)
{
    pl_model_init(&m);
    static pl_wave_frame_t f;
    memset(&f, 0, sizeof f);
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        f.pt[i] = (uint8_t)(i ^ 0x55);
    }
    f.slot = 2;
    f.used = 1;
    pl_model_apply(&m, PL_WAVE, (const uint8_t *)&f, sizeof f, 10);
    CHECK(m.mod_draw_have == (1 << 2) && m.mod_draw_used == 1);
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        CHECK(m.mod_draw[2][i] == (uint8_t)(i ^ 0x55));
    }
    f.slot = PL_WAVE_SLOTS;
    pl_model_apply(&m, PL_WAVE, (const uint8_t *)&f, sizeof f, 11);
    CHECK(m.mod_draw_have == (1 << 2));
    f.slot = 0;
    f.used = 2;
    pl_model_apply(&m, PL_WAVE, (const uint8_t *)&f, sizeof f, 12);
    CHECK(!(m.mod_draw_have & 1));
    f.used = 0;
    pl_model_apply(&m, PL_WAVE, (const uint8_t *)&f, sizeof f - 1, 13);
    CHECK(!(m.mod_draw_have & 1));
}

TEST(test_model_snapshot_replaces_all)
{
    pl_model_init(&m);
    CHECK(!m.have);
    knob(6, 2, 99, 0, 99, 0, 10);
    static pl_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.mode = 1;
    s.bsp_page = 3;
    for (int p = 0; p < PL_PAGES; p++) {
        for (int e = 0; e < PL_KNOBS; e++) {
            s.raw[p][e] = (uint8_t)(p * 10 + e);
        }
    }
    s.demo = 1;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 20);
    static pl_snapshot2_t s2; // позиции энкодеров и подхват - вторым кадром
    memset(&s2, 0, sizeof s2);
    s2.bsp_pos[2] = 55;
    s2.held[(6 * 16 + 2) / 8] = (uint8_t)(1 << ((6 * 16 + 2) % 8));
    for (int e = 1; e <= PL_REVERB_KNOBS; e++) {
        s2.reverb[e - 1] = (uint8_t)(20 + e);
    }
    pl_model_apply(&m, PL_SNAPSHOT2, (const uint8_t *)&s2, sizeof s2, 20);
    CHECK(m.have && m.mode == 1 && m.bsp_page == 3);
    CHECK(m.demo == 1);
    CHECK(m.raw[6][2] == 62 && m.raw[9][15] == 105);
    for (int e = 1; e <= PL_REVERB_KNOBS; e++) {
        CHECK(m.reverb[e] == 20 + e);
    }
    CHECK(m.bsp_pos[2] == 55);
    CHECK(m.held[6][2] == 1 && m.held[6][3] == 0);
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s - 1, 30); // короткий - мусор
    CHECK(m.last_rx_ms == 20);
}

TEST(test_knob_updates_value)
{
    pl_model_init(&m);
    knob(8, 6, 3, 0, 3, 0, 100);
    CHECK(m.raw[8][6] == 3 && m.bsp_pos[6] == 3 && m.held[8][6] == 0);
    knob(8, 6, 30, 2, 87, 1, 110);
    CHECK(m.raw[8][6] == 30 && m.bsp_pos[6] == 87 && m.held[8][6] == 1);
    CHECK(m.last_rx_ms == 110);
}

TEST(test_toast_only_from_bsp)
{
    pl_model_init(&m);
    knob(0, 2, 50, 1, 0xFF, 0, 1000); // демо
    knob(0, 3, 50, 2, 0xFF, 0, 1000); // панель
    CHECK(m.toast_until_ms == 0);
    knob(6, 2, 93, 0, 93, 0, 2000);
    CHECK(m.toast_page == 6 && m.toast_enc == 2 && m.toast_until_ms == 3500);
    knob(0, 0, 4, 0, 0xFF, 0, 2100); // смена страницы BSP не всплывает
    CHECK(m.toast_page == 6);
}

TEST(test_page_event)
{
    pl_model_init(&m);
    knob(0, 0, 4, 0, 0xFF, 0, 5);
    CHECK(m.bsp_page == 4);
    CHECK(m.raw[0][0] == 0);
}

// Вкладка MIX открыта у синта (эхо страницы): событие BSP приходит с целью, а позиция - энкодера слота.
TEST(test_mix_bsp_pos_goes_to_slot)
{
    pl_model_init(&m);
    knob(PL_PAGE_MIX_DRUMS, 0, PL_PAGE_MIX_DRUMS, 2, 0xFF, 0, 5);
    knob(0, 6, 55, 0, 55, 0, 10); // E2 вкладки DRUMS MIX - бочка, MIX E6
    CHECK(m.raw[0][6] == 55 && m.bsp_pos[2] == 55 && m.bsp_pos[6] == 0xFF);
    knob(0, 6, 60, 2, 0xFF, 1, 20); // эхо правки с панели - позиция самой цели
    CHECK(m.raw[0][6] == 60 && m.bsp_pos[2] == 55 && m.bsp_pos[6] == 0xFF);
    knob(0, 0, 0, 0, 0xFF, 0, 30); // энкодер 1 BSP закрыл MIX
    knob(0, 6, 70, 0, 70, 0, 40);
    CHECK(m.bsp_pos[6] == 70 && m.bsp_pos[2] == 55);
}

TEST(test_need_hello)
{
    pl_model_init(&m);
    CHECK(pl_model_need_hello(&m, 0));
    pl_model_hello_sent(&m, 0);
    CHECK(!pl_model_need_hello(&m, 100)); // ответ ещё может прийти
    CHECK(pl_model_need_hello(&m, 600));
    static pl_snapshot_t s;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 1000);
    CHECK(!pl_model_need_hello(&m, 2500));
    CHECK(pl_model_need_hello(&m, 3100)); // 2 с тишины
}

TEST(test_local_set)
{
    pl_model_init(&m);
    CHECK(pl_model_local_set(&m, 6, 3, 30) == 0); // снимка нет: значение с нуля сбросило бы ручку синта
    CHECK(m.raw[6][3] == 0 && m.held[6][3] == 0);
    static pl_snapshot_t s;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 0);
    CHECK(pl_model_local_set(&m, 6, 3, 30) == 1);
    CHECK(m.raw[6][3] == 30 && m.held[6][3] == 1);
    CHECK(pl_model_local_set(&m, 6, 0, 30) == 0); // энкодер 1 - страница, не ручка
}

TEST(test_reverb_local_set)
{
    pl_model_init(&m);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 2, 40) == 0);
    knob(PL_PAGE_REVERB, 2, 33, 2, 0xFF, 1, 10);
    CHECK(m.reverb[2] == 33 && m.reverb_held[2] == 1);
    CHECK(m.raw[8][2] == 0 && m.mod_knob[0][2] == 0);
    static pl_snapshot_t s;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 20);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 2, 40) == 1);
    CHECK(m.reverb[2] == 40 && m.reverb_held[2] == 1);
    CHECK(m.raw[8][2] == 0 && m.mod_knob[0][2] == 0);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 0, 40) == 0);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 7, 40) == 1 && m.reverb[7] == 40);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 8, 41) == 1 && m.reverb[8] == 41);
    CHECK(pl_model_local_set(&m, PL_PAGE_REVERB, 9, 42) == 0);
}

TEST(test_toast_skips_empty_knob)
{
    pl_model_init(&m);
    knob(0, 15, 40, 0, 40, 0, 1000); // энкодер 16 на MIX пустой
    CHECK(m.toast_until_ms == 0);
    CHECK(m.raw[0][15] == 40 && m.bsp_pos[15] == 40); // положение BSP помним: нужно подхвату на других страницах
    knob(6, 11, 40, 0, 40, 0, 1000); // у 303 энкодер 12 пустой
    CHECK(m.toast_until_ms == 0);
}

TEST(test_page_choice_beats_bsp)
{
    pl_model_init(&m);
    knob(0, 0, 3, 0, 0xFF, 0, 5); // листали на BSP, пока палец на экране
    CHECK(m.goto_page == 3);
    pl_model_page_sent(&m, 10); // потом тап выбрал страницу: он новее
    CHECK(m.goto_page == -1);
}

TEST(test_follow_bsp_page)
{
    pl_model_init(&m);
    CHECK(m.goto_page == -1);
    knob(0, 0, 7, 1, 0xFF, 0, 5); // демо листает - экран не трогаем
    CHECK(m.goto_page == -1);
    knob(0, 0, 7, 2, 0xFF, 0, 5); // эхо своей страницы
    CHECK(m.goto_page == -1);
    knob(0, 0, 3, 0, 0xFF, 0, 6); // BSP
    CHECK(m.goto_page == 3);
}

static void live_snapshot(int bsp_page, uint32_t ms)
{
    static pl_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.mode = 1;
    s.bsp_page = (uint8_t)bsp_page;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, ms);
}

TEST(test_page_resend)
{
    pl_model_init(&m);
    CHECK(!pl_model_page_resend(&m, 6, 0)); // нет связи
    live_snapshot(5, 0);
    CHECK(pl_model_page_resend(&m, 5, 100) == 0); // синт уже там
    CHECK(pl_model_page_resend(&m, 6, 100) == 1); // экран на 6, синт на 5
    pl_model_page_sent(&m, 100);
    CHECK(pl_model_page_resend(&m, 6, 200) == 0); // ответ ещё в пути
    CHECK(pl_model_page_resend(&m, 6, 450) == 1); // кадр потерялся - ещё раз
    knob(0, 0, 3, 0, 0xFF, 0, 460);               // BSP листает: экран идёт за ним, не перебиваем
    CHECK(pl_model_page_resend(&m, 6, 900) == 0);
    m.goto_page = -1;
    static pl_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.bsp_page = 2; // демо
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 1000);
    CHECK(pl_model_page_resend(&m, 6, 2000) == 0); // в демо страницу экрана синт не берёт
}

TEST(test_link_lost)
{
    pl_model_init(&m);
    CHECK(!pl_model_linked(&m, 0));
    live_snapshot(6, 1000);
    CHECK(pl_model_linked(&m, 5000));
    CHECK(!pl_model_linked(&m, 8000)); // 7 с тишины при HELLO раз в 2 с - синта нет
    CHECK(m.raw[6][0] == 0 && m.have); // значения не стираем
    live_snapshot(6, 9000);
    CHECK(pl_model_linked(&m, 9000));
    // Отрисовка панели берёт время с прошлого шага (лок LVGL занят перерисовкой), а кадр уже пришёл позже:
    // время рисунка раньше последнего кадра - связь есть, не "NO LINK" от беззнакового переполнения.
    CHECK(pl_model_linked(&m, 8930));
}

static void linked(void)
{
    static pl_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.mode = 1;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 1);
}

static void custom(int up, int enc, int page, int tenc, int lo, int hi, int val)
{
    static pl_custom_t c;
    memset(&c, PL_NONE, sizeof c);
    memset(c.val, 0, sizeof c.val);
    memset(c.held, 0, sizeof c.held);
    c.up = (uint8_t)up;
    c.t[enc - 1][0] = (pl_target_t){(uint8_t)(page << 4 | tenc), (uint8_t)lo, (uint8_t)hi};
    c.val[enc - 1] = (uint8_t)val;
    c.held[(enc - 1) / 8] = (uint8_t)(1 << ((enc - 1) % 8));
    pl_model_apply(&m, PL_CUSTOM, (const uint8_t *)&c, sizeof c, 5);
}

TEST(test_custom_frame_applied)
{
    pl_model_init(&m);
    linked();
    custom(2, 3, 6, 2, 10, 90, 44);
    CHECK(m.user_have == (1 << 2));
    CHECK(m.user_t[2][3][0].pe == (6 << 4 | 2) && m.user_t[2][3][0].lo == 10 && m.user_t[2][3][0].hi == 90);
    CHECK(m.user_t[2][3][1].pe == PL_NONE);
    CHECK(m.user_val[2][3] == 44 && m.user_held[2][3] == 1 && m.user_held[2][4] == 0);
    CHECK(m.last_rx_ms == 5);
}

TEST(test_custom_wrong_len_skipped)
{
    pl_model_init(&m);
    static pl_custom_t c;
    memset(&c, 0, sizeof c);
    c.up = 9; // нет такой страницы
    pl_model_apply(&m, PL_CUSTOM, (const uint8_t *)&c, sizeof c, 5);
    CHECK(m.user_have == 0);
    c.up = 0;
    pl_model_apply(&m, PL_CUSTOM, (const uint8_t *)&c, sizeof c - 1, 6);
    CHECK(m.user_have == 0 && m.last_rx_ms == 5); // короткий кадр не считается
}

TEST(test_user_knob_and_page_change)
{
    pl_model_init(&m);
    linked();
    custom(0, 2, 6, 2, 0, 50, 0);
    knob(PL_USER_FIRST, 2, 70, 0, 70, 0, 100);
    CHECK(m.user_val[0][2] == 70 && m.user_held[0][2] == 0 && m.bsp_pos[2] == 70);
    CHECK(m.toast_page == PL_USER_FIRST && m.toast_enc == 2 && m.toast_until_ms == 100 + PL_TOAST_MS);
    knob(PL_USER_FIRST, 0, PL_USER_FIRST + 2, 0, 0, 0, 110); // BSP открыл свою страницу 3
    CHECK(m.bsp_page == PL_USER_FIRST + 2 && m.goto_page == PL_USER_FIRST + 2);
    knob(PL_USER_FIRST + PL_USER_PAGES, 2, 1, 0, 0, 0, 120); // нет такой страницы
    CHECK(m.user_val[0][2] == 70);
    m.toast_until_ms = 0;
    knob(PL_USER_FIRST, 5, 9, 0, 9, 0, 130); // пустой слот не всплывает
    CHECK(m.user_val[0][5] == 9 && m.toast_until_ms == 0);
}

TEST(test_local_set_user_needs_frame)
{
    pl_model_init(&m);
    linked();
    CHECK(pl_model_local_set(&m, PL_USER_FIRST + 1, 2, 40) == 0); // определений ещё нет
    custom(1, 2, 0, 1, 0, 127, 0);
    CHECK(pl_model_local_set(&m, PL_USER_FIRST + 1, 2, 40) == 1);
    CHECK(m.user_val[1][2] == 40 && m.user_held[1][2] == 1);
    CHECK(pl_model_local_set(&m, PL_USER_FIRST + PL_USER_PAGES, 2, 40) == 0);
}

TEST(test_local_set_alias_moves_target)
{
    pl_model_init(&m);
    linked();
    custom(1, 2, 6, 3, 0, 127, 0); // псевдоним на синт 1, энкодер 4
    CHECK(pl_model_local_set(&m, PL_USER_FIRST + 1, 2, 40) == 1);
    CHECK(m.raw[6][3] == 40); // экран показывает цель сразу, без ответа синта
    custom(1, 2, 6, 3, 10, 50, 0); // макро
    m.raw[6][3] = 7;
    CHECK(pl_model_local_set(&m, PL_USER_FIRST + 1, 2, 90) == 1);
    CHECK(m.raw[6][3] == 7 && m.user_val[1][2] == 90); // цели макро двигает синт
}

TEST(test_scene_state_applied)
{
    pl_model_init(&m);
    pl_scene_state_t st = {0x05, 2, 2};
    pl_model_apply(&m, PL_SCENE_STATE, (const uint8_t *)&st, sizeof st, 7);
    CHECK(m.scene.used == 0x05 && m.scene.cur == 2 && m.scene.state == 2);
    CHECK(m.last_rx_ms == 7);
}

TEST(test_load_frame_stored)
{
    pl_model_init(&m);
    CHECK(!m.have_load);
    pl_load_t l = {75, 90, 50, 95, 2, 1};
    pl_model_apply(&m, PL_LOAD, (const uint8_t *)&l, sizeof l, 1234);
    CHECK(m.have_load);
    CHECK(m.load_ms == 1234);
    CHECK(m.last_rx_ms == 1234);
    CHECK(memcmp(&m.load, &l, sizeof l) == 0);
    CHECK(m.load_drops == 2);
    l.underruns = 0;
    pl_model_apply(&m, PL_LOAD, (const uint8_t *)&l, sizeof l, 1734);
    CHECK(m.load_drops == 2 && !m.load.underruns);
}

TEST(test_load_wrong_len_ignored)
{
    pl_model_init(&m);
    uint8_t b[5] = {1, 2, 3, 4, 5};
    pl_model_apply(&m, PL_LOAD, b, sizeof b, 50);
    CHECK(!m.have_load);
}

TEST(test_grids_step_frame)
{
    pl_model_init(&m);
    CHECK(m.grids_step == -1);
    uint8_t b = 21;
    pl_model_apply(&m, PL_GRIDS_STEP, &b, 1, 500);
    CHECK(m.grids_step == 21 && m.last_rx_ms == 500);
    b = 0xFF;
    pl_model_apply(&m, PL_GRIDS_STEP, &b, 1, 510);
    CHECK(m.grids_step == -1);
}

TEST(test_seq_dump_pos_and_local_edits)
{
    pl_model_t m;
    pl_model_init(&m);
    CHECK(pl_model_seq_step(&m, 1, 2, 3, 5) == 0); // дампа ещё нет
    static pl_seq_meta_t meta;
    memset(&meta, 0, sizeof meta);
    meta.synth = 1;
    meta.bpm = 133;
    pl_model_apply(&m, PL_SEQ_META, (const uint8_t *)&meta, sizeof meta, 10);
    CHECK(m.seq_have == 2);
    CHECK(m.seq[1].bpm == 133);
    static pl_seq_chunk_t chunk;
    memset(&chunk, 0, sizeof chunk);
    chunk.synth = 1;
    chunk.pat = 2;
    chunk.offset = 0;
    chunk.steps[3] = PL_SEQ_REST;
    pl_model_apply(&m, PL_SEQ_PAT_CHUNK, (const uint8_t *)&chunk, sizeof chunk, 11);
    CHECK(m.seq[1].pat[2][3] == PL_SEQ_REST);
    CHECK(pl_model_seq_step(&m, 1, 2, 3, 5 | PL_SEQ_ACC) == 1);
    CHECK(m.seq[1].pat[2][3] == (5 | PL_SEQ_ACC));
    CHECK(pl_model_seq_step(&m, 0, 2, 3, 5) == 0); // синт 0 без дампа
    CHECK(pl_model_seq_oct(&m, 1, 2, -1) == 1 && m.seq[1].oct[2] == 1); // как в кадре: oct + 2
    CHECK(pl_model_seq_scale(&m, 1, 2, 8) == 1 && m.seq[1].scale[2] == 8);
    CHECK(pl_model_seq_scale(&m, 1, 2, PL_SEQ_SCALES) == 0 && m.seq[1].scale[2] == 8);
    uint8_t cells[8] = {0, 0, 0, 1, PL_SEQ_EMPTY, PL_SEQ_EMPTY, PL_SEQ_EMPTY, PL_SEQ_EMPTY};
    CHECK(pl_model_seq_row(&m, 1, 0, cells, 3) == 1 && m.seq[1].cell[0][3] == 1 && m.seq[1].rep[0] == 3);
    CHECK(pl_model_seq_ctrl(&m, 1, 1, 4) == 1 && m.seq[1].run == 1 && m.seq[1].edit == 4);
    CHECK(pl_model_seq_ctrl(&m, 1, 0, 4) == 1 && m.seq[1].run == 0);
    CHECK(pl_model_seq_ctrl(&m, 1, PL_SEQ_KEEP, 6) == 1 && m.seq[1].run == 0 && m.seq[1].edit == 6); // такт без ▶/■
    CHECK(pl_model_seq_ctrl(&m, 1, 1, 4) == 1);
    CHECK(pl_model_seq_bpm(&m, 150) == 1 && m.seq[0].bpm == 150 && m.seq[1].bpm == 150);
    m.seq[1].len[2] = 16;
    m.seq[1].pat[2][0] = 7;
    CHECK(pl_model_seq_dup(&m, 1, 2) == 1);
    CHECK(m.seq[1].len[2] == 32 && m.seq[1].pat[2][16] == 7);
    pl_seq_pos_t p = {1, 4, 7, 0, 3, 2, 0, 99};
    pl_model_apply(&m, PL_SEQ_POS, (const uint8_t *)&p, sizeof p, 20);
    CHECK(m.seq_pos[1].step == 7 && m.seq_pos[1].bpm == 99);
    CHECK(m.seq[1].run == 0); // синт остановил (Stop BSP): экран видит
    pl_model_apply(&m, PL_SEQ_META, (const uint8_t *)&meta, sizeof meta - 1, 30); // чужая длина - мимо
}

// Свои рисунки Grids: кадр с синта кладётся в модель, правки панели - сразу в свою копию.
TEST(test_grids_patterns)
{
    static pl_model_t g;
    pl_model_init(&g);
    CHECK(g.gpat_have == 0);
    CHECK(pl_model_grids_cell(&g, 0, 0, 0, 255) == 0); // рисунок ещё не пришёл
    pl_grids_pat_frame_t fr;
    memset(&fr, 0, sizeof fr);
    fr.slot = 2;
    fr.pat.grid = PL_GRIDS_12T;
    fr.pat.lv[40] = 176;
    pl_model_apply(&g, PL_GRIDS_PAT, (const uint8_t *)&fr, sizeof fr, 0);
    CHECK(g.gpat_have == 4 && g.gpat[2].grid == PL_GRIDS_12T && g.gpat[2].lv[40] == 176);
    CHECK(pl_model_grids_cell(&g, 2, 1, 9, 124) == 1 && g.gpat[2].lv[41] == 124);
    CHECK(pl_model_grids_cell(&g, 1, 1, 9, 124) == 0);
    fr.slot = PL_GRIDS_USER; // вне списка
    pl_model_apply(&g, PL_GRIDS_PAT, (const uint8_t *)&fr, sizeof fr, 0);
    CHECK(g.gpat_have == 4);
    fr.slot = 0;
    fr.pat.grid = 7; // битая сетка
    pl_model_apply(&g, PL_GRIDS_PAT, (const uint8_t *)&fr, sizeof fr, 0);
    CHECK(g.gpat_have == 4);
    pl_grids_pat_t p = g.gpat[2];
    p.lv[0] = 255;
    CHECK(pl_model_grids_pat(&g, 2, &p) == 1 && g.gpat[2].lv[0] == 255);
    CHECK(pl_model_grids_pat(&g, 3, &p) == 0);
}

static void mod_frame(int k, int knob_base, int page, int enc, int held_enc)
{
    pl_mod_t f;
    memset(&f, 0, sizeof f);
    f.mod = (uint8_t)k;
    for (int e = 0; e < PL_KNOBS; e++) {
        f.knob[e] = (uint8_t)(knob_base + e);
    }
    for (int i = 0; i < PL_MOD_TARGETS; i++) {
        f.t[i] = (pl_mod_target_t){PL_NONE, 0};
    }
    f.t[1] = (pl_mod_target_t){(uint8_t)page, (uint8_t)enc};
    if (held_enc > 0) {
        f.held[(held_enc - 1) / 8] = (uint8_t)(1 << ((held_enc - 1) % 8));
    }
    pl_model_apply(&m, PL_MOD, (const uint8_t *)&f, sizeof f, 50);
}

TEST(test_mod_frame_applied)
{
    pl_model_init(&m);
    CHECK(m.mod_have == 0 && m.mod_t[0][0].page == PL_NONE && m.mod_t[3][3].page == PL_NONE);
    mod_frame(2, 10, 8, 3, 9);
    CHECK(m.mod_have == 1 << 2);
    CHECK(m.mod_knob[2][0] == 10 && m.mod_knob[2][15] == 25 && m.mod_knob[0][5] == 0);
    CHECK(m.mod_t[2][0].page == PL_NONE && m.mod_t[2][1].page == 8 && m.mod_t[2][1].enc == 3);
    CHECK(m.mod_held[2][9] == 1 && m.mod_held[2][8] == 0 && m.mod_held[2][10] == 0 && m.mod_held[1][9] == 0);
    CHECK(m.last_rx_ms == 50);
    mod_frame(2, 20, PL_NONE, 0, 0); // новый кадр заменяет целиком, подхват снят
    CHECK(m.mod_knob[2][1] == 21 && m.mod_t[2][1].page == PL_NONE && m.mod_held[2][9] == 0);
    mod_frame(0, 0, 0, 2, 0);
    CHECK(m.mod_have == 5);
}

TEST(test_mod_frame_wrong_skipped)
{
    pl_model_init(&m);
    pl_mod_t f;
    memset(&f, 0, sizeof f);
    f.mod = PL_MOD_PAGES; // нет такого модулятора
    pl_model_apply(&m, PL_MOD, (const uint8_t *)&f, sizeof f, 5);
    CHECK(m.mod_have == 0 && m.last_rx_ms == 0);
    f.mod = 1;
    pl_model_apply(&m, PL_MOD, (const uint8_t *)&f, sizeof f - 1, 6); // короткий - мусор
    CHECK(m.mod_have == 0 && m.last_rx_ms == 0);
}

TEST(test_mod_pos_applied)
{
    pl_model_init(&m);
    int8_t pos[PL_MOD_POS_LEN] = {-127, 0, 55, 127, 0, 64, -56, -1}; // выходы и позиции (байты 0, 64, 200, 255)
    pl_model_apply(&m, PL_MOD_POS, (const uint8_t *)pos, sizeof pos, 77);
    CHECK(m.mod_out[0] == -127 && m.mod_out[1] == 0 && m.mod_out[2] == 55 && m.mod_out[3] == 127);
    CHECK(m.mod_phase[0] == 0 && m.mod_phase[1] == 64 && m.mod_phase[2] == 200 && m.mod_phase[3] == 255);
    CHECK(m.last_rx_ms == 77 && m.mod_pos_ms == 77);
    pos[0] = 9;
    pl_model_apply(&m, PL_MOD_POS, (const uint8_t *)pos, 3, 88); // длина не та
    pl_model_apply(&m, PL_MOD_POS, (const uint8_t *)pos, PL_MOD_PAGES, 88); // кадр прежней прошивки синта
    CHECK(m.mod_out[0] == -127 && m.last_rx_ms == 77);
}

// Ручки страницы модулятора ходят обычным PL_KNOB со страницей 23..26.
TEST(test_mod_knob_events)
{
    pl_model_init(&m);
    linked();
    knob(PL_PAGE_MOD1 + 1, 5, 99, 0, 99, 0, 100); // BSP
    CHECK(m.mod_knob[1][5] == 99 && m.bsp_pos[5] == 99 && m.mod_held[1][5] == 0);
    CHECK(m.toast_page == PL_PAGE_MOD1 + 1 && m.toast_enc == 5 && m.toast_until_ms == 100 + PL_TOAST_MS);
    knob(PL_PAGE_MOD1 + 1, 5, 20, 2, 99, 1, 110); // с панели: ждёт подхвата
    CHECK(m.mod_knob[1][5] == 20 && m.mod_held[1][5] == 1 && m.toast_until_ms == 100 + PL_TOAST_MS);
    CHECK(m.raw[0][5] == 0 && m.mod_knob[0][5] == 0 && m.mod_knob[2][5] == 0); // чужие страницы не тронуты
    m.toast_until_ms = 0;
    knob(PL_PAGE_MOD1, 14, 7, 0, 7, 0, 120); // пустой энкодер не всплывает
    CHECK(m.mod_knob[0][14] == 7 && m.toast_until_ms == 0);
    knob(PL_PAGE_MOD1 + PL_MOD_PAGES, 5, 1, 0, 1, 0, 130); // нет такой страницы
    knob(PL_PAGE_MIX_DRUMS, 5, 1, 0, 1, 0, 130);
    CHECK(m.raw[0][5] == 0 && m.mod_knob[3][5] == 0);
    // Смена страницы BSP на модулятор: экран идёт за ним, своё эхо и демо - нет.
    knob(PL_PAGE_MOD1 + 2, 0, PL_PAGE_MOD1 + 2, 2, 0xFF, 0, 140);
    CHECK(m.bsp_page == PL_PAGE_MOD1 + 2 && m.goto_page == -1);
    knob(PL_PAGE_MOD1 + 2, 0, PL_PAGE_MOD1 + 2, 0, 0xFF, 0, 150);
    CHECK(m.bsp_page == PL_PAGE_MOD1 + 2 && m.goto_page == PL_PAGE_MOD1 + 2);
}

TEST(test_mod_local_set)
{
    pl_model_init(&m);
    CHECK(!pl_model_local_set(&m, PL_PAGE_MOD1, 5, 50)); // снимка нет
    linked();
    CHECK(!pl_model_local_set(&m, PL_PAGE_MOD1, 5, 50)); // кадра модулятора нет: значения не настоящие
    mod_frame(0, 0, PL_NONE, 0, 0);
    CHECK(pl_model_local_set(&m, PL_PAGE_MOD1, 5, 50));
    CHECK(m.mod_knob[0][5] == 50 && m.mod_held[0][5] == 1);
    CHECK(!pl_model_local_set(&m, PL_PAGE_MOD1 + 1, 5, 50)); // этот кадр не приходил
    CHECK(!pl_model_local_set(&m, PL_PAGE_MOD1, 0, 50) && !pl_model_local_set(&m, PL_PAGE_MOD1, 16, 50));
    CHECK(!pl_model_local_set(&m, PL_PAGE_PITCH + 1, 5, 50));
}

TEST(test_pitch_local_set)
{
    pl_model_init(&m);
    CHECK(pl_model_local_set(&m, PL_PAGE_PITCH, 1, 2) == 0); // снимка нет
    knob(PL_PAGE_PITCH, 3, 2, 2, 0xFF, 1, 10);
    CHECK(m.pitch[3] == 2 && m.pitch_held[3] == 1 && m.reverb[3] == 0);
    static pl_snapshot_t s;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 20);
    static pl_snapshot2_t s2;
    s2.pitch[0] = 2;
    s2.pitch[2] = 4;
    pl_model_apply(&m, PL_SNAPSHOT2, (const uint8_t *)&s2, sizeof s2, 20);
    CHECK(m.pitch[1] == 2 && m.pitch[3] == 4);
    CHECK(pl_model_raw(&m, PL_PAGE_PITCH) == m.pitch);
    CHECK(pl_model_local_set(&m, PL_PAGE_PITCH, 2, 1) == 1);
    CHECK(m.pitch[2] == 1 && m.pitch_held[2] == 1);
    CHECK(pl_model_local_set(&m, PL_PAGE_PITCH, 0, 1) == 0 && pl_model_local_set(&m, PL_PAGE_PITCH, 6, 1) == 0);
}

TEST(test_model_voice_route)
{
    pl_model_t m;
    pl_model_init(&m);
    CHECK(m.route[0].mode == PL_ROUTE_OWN && m.route[0].target == 0);
    CHECK(m.route[1].mode == PL_ROUTE_OWN && m.route[1].target == 1);
    CHECK(m.route[2].mode == PL_ROUTE_LAYER && m.route[2].target == 0);
    CHECK(m.route[3].mode == PL_ROUTE_LAYER && m.route[3].target == 1);

    // Уход OWN-голоса переводит его ведомых в OWN.
    CHECK(pl_model_voice_route(&m, 0, PL_ROUTE_LAYER, 1) == 1);
    CHECK(m.route[0].mode == PL_ROUTE_LAYER && m.route[0].target == 1);
    CHECK(m.route[2].mode == PL_ROUTE_OWN && m.route[2].target == 2);
    CHECK(m.route[3].mode == PL_ROUTE_LAYER && m.route[3].target == 1);

    // Цепочка и цикл запрещены: цель обязана быть в OWN и не равна себе.
    CHECK(pl_model_voice_route(&m, 0, PL_ROUTE_LAYER, 0) == 0);
    CHECK(pl_model_voice_route(&m, 3, PL_ROUTE_LAYER, 0) == 0);
    CHECK(pl_model_voice_route(&m, 1, PL_ROUTE_LAYER, 1) == 0);
    CHECK(m.route[3].mode == PL_ROUTE_LAYER && m.route[3].target == 1);
    // Цикл V1 -> V2 -> V1 запрещён: после V1 в LAYER на V2 цель V2 больше не OWN.
    CHECK(pl_model_voice_route(&m, 1, PL_ROUTE_LAYER, 0) == 0);
    CHECK(m.route[1].mode == PL_ROUTE_OWN && m.route[1].target == 1);

    // POLY хранится как (mode, target); уход голоса из OWN сбрасывает зависимых.
    CHECK(pl_model_voice_route(&m, 1, PL_ROUTE_POLY, 2) == 1);
    CHECK(m.route[1].mode == PL_ROUTE_POLY && m.route[1].target == 2);
    CHECK(m.route[3].mode == PL_ROUTE_OWN && m.route[3].target == 3);
    CHECK(pl_model_voice_route(&m, 0, PL_ROUTE_OWN, 2) == 1); // у OWN target нормализуется
    CHECK(m.route[0].mode == PL_ROUTE_OWN && m.route[0].target == 0);
    CHECK(pl_model_voice_route(&m, 2, PL_ROUTE_POLY, 0) == 1);
    CHECK(m.route[2].mode == PL_ROUTE_POLY && m.route[2].target == 0);
    CHECK(pl_model_voice_route(&m, 4, PL_ROUTE_OWN, 0) == 0);
    CHECK(pl_model_voice_route(&m, 0, PL_ROUTES, 0) == 0);
    CHECK(pl_model_voice_route(&m, 1, PL_ROUTE_OWN, 4) == 0);

    // Кадр PL_VOICE_ROUTE применяется и не даёт собрать цепочку.
    pl_model_init(&m);
    uint8_t payload[3] = {3, PL_ROUTE_DUO, 0};
    pl_model_apply(&m, PL_VOICE_ROUTE, payload, 3, 100);
    CHECK(m.route[3].mode == PL_ROUTE_DUO && m.route[3].target == 0);
    uint8_t bad[3] = {2, PL_ROUTE_LAYER, 3}; // V3 -> V4, а V4 теперь не OWN
    pl_model_apply(&m, PL_VOICE_ROUTE, bad, 3, 110);
    CHECK(m.route[2].mode == PL_ROUTE_LAYER && m.route[2].target == 0);
}

TEST(test_model_seq_lock)
{
    pl_model_init(&m);
    static pl_snapshot_t s;
    pl_model_apply(&m, PL_SNAPSHOT, (const uint8_t *)&s, sizeof s, 0);

    // Первый лок (enc 2) на шаг 5
    uint8_t payload[5] = {0, 0, 5, 2, 77};
    pl_model_apply(&m, PL_SEQ_LOCK, payload, 5, 10);
    CHECK(m.seq_has_lock[0][0][5] == 1);
    CHECK(m.seq_lock_mask[0][0][5] == (1u << 2));

    // Повторное обновление того же энкодера не дублирует счётчик
    uint8_t payload_upd[5] = {0, 0, 5, 2, 85};
    pl_model_apply(&m, PL_SEQ_LOCK, payload_upd, 5, 15);
    CHECK(m.seq_has_lock[0][0][5] == 1);
    CHECK(m.seq_lock_mask[0][0][5] == (1u << 2));

    // Второй лок (enc 4) на шаг 5
    uint8_t payload2[5] = {0, 0, 5, 4, 100};
    pl_model_apply(&m, PL_SEQ_LOCK, payload2, 5, 20);
    CHECK(m.seq_has_lock[0][0][5] == 2);
    CHECK(m.seq_lock_mask[0][0][5] == ((1u << 2) | (1u << 4)));

    // Удаление первого лока: маркер остаётся (счётчик 1)
    uint8_t payload_rem[5] = {0, 0, 5, 2, 0xFF};
    pl_model_apply(&m, PL_SEQ_LOCK, payload_rem, 5, 30);
    CHECK(m.seq_has_lock[0][0][5] == 1);
    CHECK(m.seq_lock_mask[0][0][5] == (1u << 4));

    // Удаление второго лока: маркер сброшен
    uint8_t payload2_rem[5] = {0, 0, 5, 4, 0xFF};
    pl_model_apply(&m, PL_SEQ_LOCK, payload2_rem, 5, 40);
    CHECK(m.seq_has_lock[0][0][5] == 0);
    CHECK(m.seq_lock_mask[0][0][5] == 0);

    // Лишнее удаление не вызывает underflow
    pl_model_apply(&m, PL_SEQ_LOCK, payload2_rem, 5, 50);
    CHECK(m.seq_has_lock[0][0][5] == 0);
    CHECK(m.seq_lock_mask[0][0][5] == 0);
}

TEST(test_model_seq_chunk_resets_locks)
{
    pl_model_init(&m);
    uint8_t p[5] = {0, 0, 4, 2, 77};
    pl_model_apply(&m, PL_SEQ_LOCK, p, 5, 10);
    CHECK(m.seq_has_lock[0][0][4] == 1);

    pl_seq_chunk_t chunk = {.synth = 0, .pat = 0, .offset = 0};
    memset(chunk.steps, 1, sizeof chunk.steps);
    pl_model_apply(&m, PL_SEQ_PAT_CHUNK, (const uint8_t *)&chunk, sizeof chunk, 20);
    CHECK(m.seq_has_lock[0][0][4] == 0);
    CHECK(m.seq_lock_mask[0][0][4] == 0);
}

TEST(test_panel_locks_copy_and_capacity)
{
    pl_model_init(&m); m.seq_have = 15;
    m.seq[0].len[0] = 16;
    CHECK(pl_model_seq_lock(&m, 0, 0, 255, 2, 90));
    CHECK(pl_model_seq_lock_value(&m, 0, 0, 255, 2) == 90);
    CHECK(pl_model_seq_copy_steps(&m, 0, 0, 240, 0, 16));
    CHECK(pl_model_seq_lock_value(&m, 0, 0, 15, 2) == 90);
    CHECK(pl_model_seq_dup(&m, 0, 0));
    CHECK(pl_model_seq_lock_value(&m, 0, 0, 31, 2) == 90);
    for (int enc = 3; enc < 6; enc++) CHECK(pl_model_seq_lock(&m, 0, 0, 255, enc, 80));
    CHECK(!pl_model_seq_lock(&m, 0, 0, 255, 6, 80));
}

TEST(test_scene_data_applied)
{
    pl_model_init(&m);
    linked();
    static pl_scene_data_t sd;
    memset(&sd, 0xFF, sizeof sd);
    sd.idx = 2;
    sd.used = 1;
    sd.knob[6][0] = 5;  // page 6, enc 1 (stored at enc - 1)
    sd.knob[8][4] = 88; // page 8, enc 5
    sd.user0[3] = 77;   // USER 1 enc 4
    pl_model_apply(&m, PL_SCENE_DATA, (const uint8_t *)&sd, sizeof sd, 120);
    CHECK((m.scene.used & (1u << 2)) != 0);
    CHECK((m.scene_data_have & (1u << 2)) != 0);
    CHECK(m.scene_knob[2][6][0] == 5 && m.scene_knob[2][8][4] == 88);
    CHECK(m.scene_user0[2][3] == 77);
    CHECK(m.last_rx_ms == 120);

    pl_model_apply(&m, PL_SCENE_DATA, (const uint8_t *)&sd, sizeof sd - 1, 130);
    CHECK(m.last_rx_ms == 120);

    pl_scene_state_t st = {0x00, PL_NONE, 0};
    pl_model_apply(&m, PL_SCENE_STATE, (const uint8_t *)&st, sizeof st, 140);
    CHECK(m.scene.used == 0 && m.scene_data_have == 0);
}

TEST(test_dseq_frame_applied_and_local)
{
    pl_model_t m;
    pl_model_init(&m);
    CHECK(m.dseq.len[0] == 16 && m.dseq.rep[0] == 1 && m.dseq.cell[0][0] == PL_SEQ_EMPTY);
    CHECK(!m.dseq_have);
    CHECK(pl_model_dseq_step(&m, 0, 0, 0, 2) == 0); // метаданных ещё нет

    static pl_dseq_meta_t meta;
    memset(&meta, 0, sizeof meta);
    meta.len[0] = 24;
    meta.div[0] = PL_DSEQ_DIV_8T;
    meta.swing[0] = 2;
    for (int p = 1; p < PL_DSEQ_PATS; p++) meta.len[p] = 16;
    meta.cell[1][0] = 3;
    meta.rep[1] = 4;
    meta.run = 1;
    meta.edit = 5;
    pl_model_apply(&m, PL_DSEQ_META, (const uint8_t *)&meta, sizeof meta, 10);
    CHECK(m.dseq_have && m.last_rx_ms == 10);
    CHECK(m.dseq.len[0] == 24 && m.dseq.div[0] == PL_DSEQ_DIV_8T && m.dseq.swing[0] == 2);
    CHECK(m.dseq.cell[1][0] == 3 && m.dseq.rep[1] == 4);
    CHECK(m.dseq.run == 1 && m.dseq.edit == 5);

    static pl_dseq_pat_drum_t f;
    memset(&f, 0, sizeof f);
    f.pat = 0;
    f.drum = 1;
    f.steps[5] = pl_dseq_make_step(PL_DSEQ_ACCENT, 2, 1);
    pl_model_apply(&m, PL_DSEQ_PAT_DRUM, (const uint8_t *)&f, sizeof f, 11);
    CHECK(m.dseq.pat[0][1][5] == pl_dseq_make_step(PL_DSEQ_ACCENT, 2, 1));
    f.pat = PL_DSEQ_PATS;
    pl_model_apply(&m, PL_DSEQ_PAT_DRUM, (const uint8_t *)&f, sizeof f, 12);
    CHECK(m.last_rx_ms == 11);

    static pl_dseq_pos_t pos = {2, 7, 1, 3, 0, 1};
    pl_model_apply(&m, PL_DSEQ_POS, (const uint8_t *)&pos, sizeof pos, 13);
    CHECK(m.dseq_pos.pat == 2 && m.dseq_pos.step == 7 && m.dseq_pos.cell == 3 && m.dseq.run == 1);

    CHECK(pl_model_dseq_step(&m, 0, 2, 3, pl_dseq_make_step(PL_DSEQ_HIT, 0, 0)) == 1);
    CHECK(m.dseq.pat[0][2][3] == pl_dseq_make_step(PL_DSEQ_HIT, 0, 0));
    CHECK(pl_model_dseq_step(&m, PL_DSEQ_PATS, 0, 0, 2) == 0);
    CHECK(pl_model_dseq_step(&m, 0, PL_DSEQ_DRUMS, 0, 2) == 0);
    uint8_t steps[PL_DSEQ_STEPS];
    memset(steps, 0, sizeof steps);
    steps[0] = 3;
    CHECK(pl_model_dseq_pat_drum(&m, 2, 4, steps) == 1 && m.dseq.pat[2][4][0] == 3);
    CHECK(pl_model_dseq_pat_drum(&m, 2, PL_DSEQ_DRUMS, steps) == 0);
    CHECK(pl_model_dseq_cfg(&m, 2, 12, PL_DSEQ_DIV_16, 1) == 1);
    CHECK(m.dseq.len[2] == 12 && m.dseq.swing[2] == 1);
    CHECK(pl_model_dseq_cfg(&m, 2, 0, 0, 0) == 0 && pl_model_dseq_cfg(&m, 2, 33, 0, 0) == 0);
    CHECK(pl_model_dseq_ctrl(&m, 0, 4) == 1 && m.dseq.run == 0 && m.dseq.edit == 4);
    CHECK(pl_model_dseq_ctrl(&m, PL_SEQ_KEEP, 6) == 1 && m.dseq.run == 0 && m.dseq.edit == 6);
    uint8_t cells[PL_DSEQ_CELLS] = {1, PL_SEQ_EMPTY, PL_SEQ_EMPTY, PL_SEQ_EMPTY,
                                    PL_SEQ_EMPTY, PL_SEQ_EMPTY, PL_SEQ_EMPTY, PL_SEQ_EMPTY};
    CHECK(pl_model_dseq_row(&m, 0, cells, 2) == 1 && m.dseq.cell[0][0] == 1 && m.dseq.rep[0] == 2);
    CHECK(pl_model_dseq_row(&m, PL_DSEQ_ROWS, cells, 1) == 0 && pl_model_dseq_row(&m, 0, cells, 0) == 0);
}

TEST(test_sys_info_applied)
{
    pl_model_init(&m);
    CHECK(!m.have_sys_info);
    pl_sys_info_t info;
    memset(&info, 'A', sizeof info);
    info.slot = 0;
    info.pending = 1;
    // Проверка принудительного NUL в конце строки версии без нуль-терминатора.
    pl_model_apply(&m, PL_SYS_INFO, (const uint8_t *)&info, sizeof info, 500);
    CHECK(m.have_sys_info == 1);
    CHECK(m.sys_info.slot == 0 && m.sys_info.pending == 1);
    CHECK(m.sys_info.ver[PL_VER_LEN - 1] == '\0');
    CHECK(m.last_rx_ms == 500);

    memset(&info, 0, sizeof info);
    info.slot = 1;
    info.pending = 0;
    memcpy(info.ver, "9abeec7", 8);
    pl_model_apply(&m, PL_SYS_INFO, (const uint8_t *)&info, sizeof info, 600);
    CHECK(strcmp(m.sys_info.ver, "9abeec7") == 0);
    CHECK(m.sys_info.slot == 1 && m.sys_info.pending == 0);
}

int main(void)
{
    RUN(test_sys_info_applied);
    RUN(test_dseq_frame_applied_and_local);
    RUN(test_scene_data_applied);
    RUN(test_panel_locks_copy_and_capacity);
    RUN(test_mod_frame_applied);
    RUN(test_mod_frame_wrong_skipped);
    RUN(test_mod_pos_applied);
    RUN(test_mod_knob_events);
    RUN(test_mod_local_set);
    RUN(test_grids_patterns);
    RUN(test_load_frame_stored);
    RUN(test_grids_step_frame);
    RUN(test_load_wrong_len_ignored);
    RUN(test_wave_frame);
    RUN(test_model_snapshot_replaces_all);
    RUN(test_knob_updates_value);
    RUN(test_toast_only_from_bsp);
    RUN(test_page_event);
    RUN(test_mix_bsp_pos_goes_to_slot);
    RUN(test_need_hello);
    RUN(test_local_set);
    RUN(test_reverb_local_set);
    RUN(test_toast_skips_empty_knob);
    RUN(test_page_choice_beats_bsp);
    RUN(test_follow_bsp_page);
    RUN(test_page_resend);
    RUN(test_link_lost);
    RUN(test_custom_frame_applied);
    RUN(test_custom_wrong_len_skipped);
    RUN(test_user_knob_and_page_change);
    RUN(test_local_set_user_needs_frame);
    RUN(test_local_set_alias_moves_target);
    RUN(test_scene_state_applied);
    RUN(test_seq_dump_pos_and_local_edits);
    RUN(test_pitch_local_set);
    RUN(test_model_voice_route);
    RUN(test_model_seq_lock);
    RUN(test_model_seq_chunk_resets_locks);
    TEST_MAIN_END();
}


