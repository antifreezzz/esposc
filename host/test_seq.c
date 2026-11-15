// Встроенный секвенсер: ход по песне, ноты, гейт, акцент, слайд.
#include <string.h>

#include "acid_seq.h"
#include "test.h"

static acid_seq_t q;
static acid_tonal_t tonal;

// События одного тика (не больше 8) и общий журнал.
static acid_seq_ev_t ev[8];
static int nev;

static void setup(void)
{
    acid_seq_init(&q);
    acid_tonal_init(&tonal);
}

static int tick(int beat_step)
{
    nev = acid_seq_clock(&q, beat_step, &tonal, ev);
    return nev;
}

// Такт pat: шаг 0 - ступень deg, остальные - пауза.
static void one_note(int synth, int pat, int deg)
{
    acid_seq_set_step(&q, synth, pat, 0, (uint8_t)deg);
}

static void run(int synth)
{
    acid_seq_ev_t off[2];
    acid_seq_run(&q, synth, 1, 0, off);
}

static void row(int synth, int r, const char *cells, int rep)
{
    uint8_t c[ACID_SEQ_CELLS];
    memset(c, ACID_SEQ_EMPTY, sizeof c);
    for (int i = 0; cells[i]; i++) {
        c[i] = (uint8_t)(cells[i] - 'A');
    }
    acid_seq_set_row(&q, synth, r, c, rep);
}

// Играющий такт каждого из bars тактов (по note on на шаге 0).
static void bars_played(int bars, int *out)
{
    for (int b = 0; b < bars; b++) {
        out[b] = -1;
        for (int t = 0; t < 6 * 16; t++) {
            tick(-1);
            for (int i = 0; i < nev; i++) {
                if (ev[i].on && t == 0) {
                    out[b] = ev[i].note - 36;
                }
            }
        }
    }
}

TEST(test_song_walk)
{
    setup();
    one_note(0, 0, 0);
    one_note(0, 1, 1);
    one_note(0, 2, 2);
    row(0, 0, "AAAB", 3);
    row(0, 1, "AAAC", 1);
    run(0);
    int got[17];
    bars_played(17, got);
    static const int want[17] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 2, 0};
    for (int i = 0; i < 17; i++) {
        CHECK(got[i] == want[i]);
    }
}

TEST(test_empty_song_plays_edit)
{
    setup();
    one_note(0, 3, 5);
    acid_seq_set_edit(&q, 0, 3);
    run(0);
    CHECK(tick(-1) == 1);
    CHECK(ev[0].on && ev[0].note == 41);
}

TEST(test_empty_row_skipped)
{
    setup();
    one_note(0, 0, 0);
    one_note(0, 2, 2);
    row(0, 0, "A", 1);
    row(0, 2, "C", 1);
    run(0);
    int got[3];
    bars_played(3, got);
    CHECK(got[0] == 0 && got[1] == 2 && got[2] == 0);
}

TEST(test_gate_and_rest)
{
    setup();
    one_note(0, 0, 0);
    run(0);
    CHECK(tick(-1) == 1);
    CHECK(ev[0].on && ev[0].note == 36 && ev[0].vel == 90 && ev[0].synth == 0);
    for (int t = 1; t < 5; t++) {
        CHECK(tick(-1) == 0);
    }
    CHECK(tick(-1) == 1); // тик 5: гейт, нота звучит почти весь шаг
    CHECK(!ev[0].on && ev[0].note == 36);
    for (int t = 6; t < 12; t++) {
        CHECK(tick(-1) == 0); // шаг 1 - пауза
    }
}

TEST(test_accent)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_ACC);
    run(0);
    tick(-1);
    CHECK(nev == 1 && ev[0].vel == 110);
}

TEST(test_slide)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 4);
    run(0);
    tick(-1);
    for (int t = 1; t < 6; t++) {
        CHECK(tick(-1) == 0); // со слайдом гейта нет
    }
    CHECK(tick(-1) == 2);
    CHECK(ev[0].on && ev[0].note == 40); // новая раньше: глайд
    CHECK(!ev[1].on && ev[1].note == 36);
}

TEST(test_off_matches_on_after_tonal_change)
{
    setup();
    one_note(0, 0, 0);
    run(0);
    tick(-1);
    acid_tonal_set(&tonal, 7, 5); // тоника F
    for (int t = 1; t <= 5; t++) {
        tick(-1);
    }
    CHECK(nev == 1 && !ev[0].on && ev[0].note == 36);
}

TEST(test_waits_bar)
{
    setup();
    one_note(0, 0, 0);
    acid_seq_ev_t off[2];
    acid_seq_run(&q, 0, 1, 1, off);
    CHECK(tick(5) == 0);
    CHECK(tick(-1) == 0);
    CHECK(tick(0) == 1 && ev[0].on);
}

TEST(test_stop_releases)
{
    setup();
    one_note(0, 0, 0);
    run(0);
    tick(-1);
    acid_seq_ev_t off[2];
    CHECK(acid_seq_run(&q, 0, 0, 0, off) == 1);
    CHECK(!off[0].on && off[0].note == 36);
    CHECK(acid_seq_run(&q, 0, 0, 0, off) == 0);
    CHECK(tick(-1) == 0);
}

TEST(test_edit_playing_row)
{
    setup();
    one_note(0, 0, 0);
    one_note(0, 1, 1);
    row(0, 0, "AAABBBBB", 1);
    run(0);
    int got[3];
    bars_played(3, got);
    row(0, 0, "B", 1); // сократили посреди хода: ячейка 3 пропала
    bars_played(3, got);
    CHECK(got[0] == 1 && got[1] == 1 && got[2] == 1);
    CHECK(q.t[0].c < ACID_SEQ_CELLS && q.t[0].row < ACID_SEQ_ROWS);
}

TEST(test_oct_and_synth2)
{
    setup();
    one_note(0, 0, 0);
    acid_seq_set_oct(&q, 0, 0, 1);
    one_note(1, 0, 0);
    run(0);
    run(1);
    CHECK(tick(-1) == 2);
    CHECK(ev[0].synth == 0 && ev[0].note == 48);
    CHECK(ev[1].synth == 1 && ev[1].note == 48);
    acid_seq_set_oct(&q, 0, 0, 3); // вне диапазона - игнор
    CHECK(q.t[0].oct[0] == 1);
}

TEST(test_tie_same_note)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 0);
    run(0);
    tick(-1);
    for (int t = 1; t < 6; t++) {
        tick(-1);
    }
    CHECK(tick(-1) == 0); // та же нота со слайдом - тянется
    for (int t = 1; t < 5; t++) {
        tick(-1);
    }
    CHECK(tick(-1) == 1 && !ev[0].on);
}

TEST(test_rewind_no_slide_artifact)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 15, 2 | ACID_SEQ_SLIDE);
    run(0);
    tick(-1);
    acid_seq_rewind(&q);
    CHECK(tick(-1) == 2); // звучащая гасится раньше новой: без глайда
    CHECK(!ev[0].on && ev[0].note == 36);
    CHECK(ev[1].on && ev[1].note == 36);
}

TEST(test_blob_roundtrip)
{
    setup();
    acid_seq_set_step(&q, 1, 7, 15, 3 | ACID_SEQ_ACC);
    acid_seq_set_oct(&q, 0, 2, -2);
    acid_seq_set_scale(&q, 1, 6, 8);
    row(1, 4, "HAB", 16);
    acid_seq_set_edit(&q, 1, 5);
    acid_seq_set_bpm(&q, 140);
    run(1);
    static uint8_t blob[ACID_SEQ_BLOB];
    CHECK(acid_seq_export(&q, blob, sizeof blob) == ACID_SEQ_BLOB);
    acid_seq_t q2;
    acid_seq_init(&q2);
    CHECK(acid_seq_import(&q2, blob, ACID_SEQ_BLOB) == 1);
    CHECK(q2.bpm == 140);
    for (int s = 0; s < ACID_SEQ_SYNTHS; s++) {
        CHECK(memcmp(q2.t[s].pat, q.t[s].pat, sizeof q.t[s].pat) == 0);
        CHECK(memcmp(q2.t[s].oct, q.t[s].oct, sizeof q.t[s].oct) == 0);
        CHECK(memcmp(q2.t[s].scale, q.t[s].scale, sizeof q.t[s].scale) == 0);
        CHECK(memcmp(q2.t[s].cell, q.t[s].cell, sizeof q.t[s].cell) == 0);
        CHECK(memcmp(q2.t[s].rep, q.t[s].rep, sizeof q.t[s].rep) == 0);
        CHECK(q2.t[s].run == q.t[s].run && q2.t[s].edit == q.t[s].edit);
    }
    CHECK(q2.t[1].sounding == -1);
}

TEST(test_step_octave_up)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 2 | ACID_SEQ_UP);
    CHECK(q.t[0].pat[0][0] == (2 | ACID_SEQ_UP));
    run(0);
    CHECK(tick(-1) == 1 && ev[0].note == 38 + 12);
}

TEST(test_pattern_scale)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 2);
    acid_seq_set_step(&q, 0, 1, 0, 2);
    acid_seq_set_scale(&q, 0, 0, 1 + 2); // такт A - минор
    CHECK(q.t[0].scale[0] == 3);
    acid_seq_set_scale(&q, 0, 0, ACID_SEQ_SCALES); // вне - игнор
    CHECK(q.t[0].scale[0] == 3);
    acid_tonal_set(&tonal, 6, 1); // страница 9: мажор
    row(0, 0, "AB", 1);
    run(0);
    int got[2];
    bars_played(2, got);
    CHECK(got[0] == 3); // A: свой минор
    CHECK(got[1] == 4); // B: лад страницы 9 (TONAL - умолчание)
}

TEST(test_blob_v1_imports)
{
    // Blob первой версии (без ладов): такты на месте, лад - TONAL.
    static uint8_t v1[4 + 2 * (128 + 8 + 64 + 8 + 2) + 1];
    memset(v1, 0, sizeof v1);
    memcpy(v1, (const uint8_t[]){'S', 'Q', '1', 1}, 4);
    for (int s = 0; s < 2; s++) {
        uint8_t *t = v1 + 4 + s * (128 + 8 + 64 + 8 + 2);
        memset(t, ACID_SEQ_REST, 128);
        memset(t + 136, ACID_SEQ_EMPTY, 64);
        memset(t + 200, 1, 8);
    }
    v1[4 + 5] = 7; // синт 1, такт A, шаг 5
    v1[sizeof v1 - 1] = 133;
    acid_seq_t q2;
    acid_seq_init(&q2);
    q2.t[0].scale[0] = 4;
    CHECK(acid_seq_import(&q2, v1, sizeof v1) == 1);
    CHECK(q2.t[0].pat[0][5] == 7 && q2.bpm == 133);
    CHECK(q2.t[0].scale[0] == 0);
}

TEST(test_blob_rejects_foreign)
{
    setup();
    static uint8_t blob[ACID_SEQ_BLOB];
    acid_seq_export(&q, blob, sizeof blob);
    blob[0] ^= 1;
    acid_seq_t q2;
    acid_seq_init(&q2);
    q2.bpm = 77;
    CHECK(acid_seq_import(&q2, blob, ACID_SEQ_BLOB) == 0);
    CHECK(q2.bpm == 77);
    blob[0] ^= 1;
    CHECK(acid_seq_import(&q2, blob, ACID_SEQ_BLOB - 1) == 0);
    CHECK(acid_seq_export(&q, blob, ACID_SEQ_BLOB - 1) == 0);
}

TEST(test_clk_rate)
{
    acid_seq_clk_t c;
    acid_seq_clk_init(&c);
    int n = 0;
    for (int i = 0; i < 48000 / 32; i++) {
        n += acid_seq_clk_run(&c, 120, 32, 48000);
    }
    CHECK(n == 48); // 120 BPM: 2 доли в секунду по 24 тика
    acid_seq_clk_init(&c);
    n = 0;
    for (int i = 0; i < 48000 * 10 / 32; i++) {
        n += acid_seq_clk_run(&c, 137, 32, 48000);
    }
    CHECK(n == 548); // остаток копится, без дрейфа
}

TEST(test_clk_ext_mutes)
{
    acid_seq_clk_t c;
    acid_seq_clk_init(&c);
    acid_seq_clk_ext(&c, 48000);
    int n = 0;
    for (int i = 0; i < 24000 / 32; i++) {
        n += acid_seq_clk_run(&c, 120, 32, 48000);
    }
    CHECK(n == 0);
    for (int i = 0; i < 24000 / 32; i++) {
        n += acid_seq_clk_run(&c, 120, 32, 48000);
    }
    CHECK(n == 24); // 0.5 с при 120 BPM
}

// Журнал шага: по 6 тиков строка из знаков '+' (on), '-' (off), '.' (тишина), '*' (off и on на одном тике).
static const char *step_log(void)
{
    static char log[7];
    for (int t = 0; t < 6; t++) {
        tick(-1);
        int on = 0, off = 0;
        for (int i = 0; i < nev; i++) {
            on += ev[i].on, off += !ev[i].on;
        }
        log[t] = on && off ? '*' : on ? '+' : off ? '-' : '.';
    }
    return log;
}

TEST(test_retrig_x2_x3)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 2 | ACID_SEQ_RTG);                  // x2
    acid_seq_set_step(&q, 0, 0, 1, 2 | ACID_SEQ_RTG | ACID_SEQ_SLIDE); // x3: слайд с ретриггером не слайд
    acid_seq_set_step(&q, 0, 0, 2, 4);
    CHECK(q.t[0].pat[0][0] == (2 | ACID_SEQ_RTG));
    CHECK(acid_seq_hits(2) == 1 && acid_seq_hits(2 | ACID_SEQ_SLIDE) == 1);
    CHECK(acid_seq_hits(2 | ACID_SEQ_RTG) == 2 && acid_seq_hits(2 | ACID_SEQ_RTG | ACID_SEQ_SLIDE) == 3);
    run(0);
    CHECK(strcmp(step_log(), "+.-+.-") == 0);
    CHECK(strcmp(step_log(), "+-+-+-") == 0);
    CHECK(strcmp(step_log(), "+....-") == 0); // после x3 нота не тянется: слайда не было
}

TEST(test_retrig_keeps_note_and_accent)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 3 | ACID_SEQ_RTG | ACID_SEQ_ACC | ACID_SEQ_UP);
    run(0);
    int ons = 0;
    for (int t = 0; t < 6; t++) {
        tick(-1);
        for (int i = 0; i < nev; i++) {
            CHECK(ev[i].note == 36 + 12 + 3);
            if (ev[i].on) {
                ons++;
                CHECK(ev[i].vel == 110); // акцент на каждом ударе
            }
        }
    }
    CHECK(ons == 2);
}

TEST(test_retrig_after_slide_same_note)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 0 | ACID_SEQ_RTG);
    run(0);
    CHECK(strcmp(step_log(), "+.....") == 0);
    tick(-1); // та же нота со слайдом в шаг с ретриггером: не тянется, бьёт заново
    CHECK(nev == 2 && !ev[0].on && ev[1].on && ev[0].note == 36 && ev[1].note == 36);
}

TEST(test_retrig_rest_silent)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, ACID_SEQ_REST | ACID_SEQ_RTG);
    run(0);
    CHECK(strcmp(step_log(), "......") == 0);
}

TEST(test_retrig_blob)
{
    setup();
    acid_seq_set_step(&q, 1, 3, 7, 5 | ACID_SEQ_RTG | ACID_SEQ_SLIDE);
    uint8_t blob[ACID_SEQ_BLOB];
    CHECK(acid_seq_export(&q, blob, sizeof blob) == ACID_SEQ_BLOB);
    acid_seq_t r;
    CHECK(acid_seq_import(&r, blob, sizeof blob));
    CHECK(r.t[1].pat[3][7] == (5 | ACID_SEQ_RTG | ACID_SEQ_SLIDE));
}

// Слайд через паузы: нота со SLIDE держится через пустые шаги и слайдит в следующую ноту.
TEST(test_slide_through_rests)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE); // C2 + SLIDE
    acid_seq_set_step(&q, 0, 0, 3, 2);                  // E2 (через 2 паузы)
    acid_seq_set_step(&q, 0, 0, 15, 4 | ACID_SEQ_SLIDE); // G2 + SLIDE на конце такта
    run(0);
    // Шаг 0: C2 on
    CHECK(tick(-1) == 1 && ev[0].on && ev[0].note == 36);
    for (int t = 1; t < 18; t++) { // остаток шага 0 и 2 паузы (шаги 1 и 2) - тишина (держим C2)
        CHECK(tick(-1) == 0);
    }
    int n3 = acid_tonal_degree_note(&tonal, 36, 2);
    int n15 = acid_tonal_degree_note(&tonal, 36, 4);
    // Шаг 3: n3 on раньше C2 off (глайд!)
    CHECK(tick(-1) == 2);
    CHECK(ev[0].on && ev[0].note == n3);
    CHECK(!ev[1].on && ev[1].note == 36);
    for (int t = 1; t < 5; t++) { // тик 5 (GATE_TICK) гасит n3
        tick(-1);
    }
    CHECK(tick(-1) == 1 && !ev[0].on && ev[0].note == n3);
    // Доезжаем до шага 15: n15 + SLIDE, затем перенос через конец такта на шаг 0 (C2)
    for (int step = 4; step < 15; step++) {
        for (int t = 0; t < 6; t++) {
            tick(-1);
        }
    }
    CHECK(tick(-1) == 1 && ev[0].on && ev[0].note == n15); // шаг 15: n15 on
    for (int t = 1; t < 6; t++) {
        CHECK(tick(-1) == 0);
    }
    CHECK(tick(-1) == 2); // шаг 0 нового такта: C2 on раньше n15 off
    CHECK(ev[0].on && ev[0].note == 36);
    CHECK(!ev[1].on && ev[1].note == n15);
}

// Слайд через паузы при смене такта песни и та же нота (просто держится), а stop/rewind гасят.
TEST(test_slide_through_rests_song)
{
    setup();
    row(0, 0, "AB", 1);
    acid_seq_set_step(&q, 0, 0, 14, 0 | ACID_SEQ_SLIDE); // C2 + SLIDE на шаге 14 такта A
    acid_seq_set_step(&q, 0, 1, 2, 0);                   // C2 на шаге 2 такта B (через 3 паузы)
    run(0);
    for (int step = 0; step < 14; step++) {
        for (int t = 0; t < 6; t++) {
            tick(-1);
        }
    }
    CHECK(tick(-1) == 1 && ev[0].on && ev[0].note == 36);
    for (int t = 1; t < 6 + 6 + 2 * 6; t++) { // шаг 15 такта A и шаги 0-1 такта B
        CHECK(tick(-1) == 0);
    }
    CHECK(tick(-1) == 0); // шаг 2 такта B: та же нота C2, просто держится
    for (int t = 1; t < 5; t++) {
        tick(-1);
    }
    CHECK(tick(-1) == 1 && !ev[0].on && ev[0].note == 36); // и гаснет на GATE_TICK шага 2
}

TEST(test_polymetry_len)
{
    setup();
    acid_seq_set_len(&q, 0, 0, 5);
    CHECK(q.t[0].len[0] == 5);
    acid_seq_set_len(&q, 0, 0, 0); // out of range - ignore
    CHECK(q.t[0].len[0] == 5);
    one_note(0, 0, 0);
    one_note(0, 0, 4);
    run(0);
    // 5 steps * 6 ticks = 30 ticks per loop
    for (int t = 0; t < 30; t++) {
        tick(-1);
    }
    // Should loop back to step 0
    CHECK(q.t[0].step == 0);
}

TEST(test_div_rates)
{
    setup();
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_16) == 6);
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_32) == 3);
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_8) == 12);
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_4) == 24);
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_16T) == 4);
    CHECK(acid_seq_div_ticks(ACID_SEQ_DIV_8T) == 8);
    CHECK(acid_seq_div_ticks(99) == 6); // out of range default

    acid_seq_set_div(&q, 0, 0, ACID_SEQ_DIV_32);
    CHECK(q.t[0].div[0] == ACID_SEQ_DIV_32);
    one_note(0, 0, 0);
    run(0);
    // Step ticks should be 3
    CHECK(tick(-1) == 1);
    CHECK(tick(-1) == 0);
    CHECK(tick(-1) == 1); // gate close at tick 2 (3rd tick)
    CHECK(q.t[0].step == 1);
}

TEST(test_slide_ticks_calc)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 2);
    acid_seq_set_div(&q, 0, 0, ACID_SEQ_DIV_32); // 3 ticks per step
    run(0);
    tick(-1); // step 0, slide active, next note at step 1 (3 ticks away)
    CHECK(ev[0].slide_ticks == 3);
}

TEST(test_blob_v3_roundtrip)
{
    setup();
    acid_seq_set_len(&q, 0, 2, 7);
    acid_seq_set_div(&q, 0, 2, ACID_SEQ_DIV_16T);
    run(0);
    static uint8_t blob[ACID_SEQ_BLOB];
    CHECK(acid_seq_export(&q, blob, sizeof blob) == ACID_SEQ_BLOB);
    acid_seq_t q2;
    acid_seq_init(&q2);
    CHECK(acid_seq_import(&q2, blob, ACID_SEQ_BLOB) == 1);
    CHECK(q2.t[0].len[2] == 7);
    CHECK(q2.t[0].div[2] == ACID_SEQ_DIV_16T);
}

TEST(test_seq_long_patterns_128)
{
    setup();
    acid_seq_set_len(&q, 0, 0, 128);
    CHECK(q.t[0].len[0] == 128);
    acid_seq_set_step(&q, 0, 0, 0, 0);
    acid_seq_set_step(&q, 0, 0, 127, 4);
    run(0);
    for (int t = 0; t < 128 * 6; t++) {
        tick(-1);
    }
    CHECK(q.t[0].step == 0);
}

TEST(test_acid_seq_dup_pat)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 1);
    acid_seq_set_step(&q, 0, 0, 1, 3);
    CHECK(q.t[0].len[0] == 16);
    acid_seq_dup_pat(&q, 0, 0); // 16 -> 32
    CHECK(q.t[0].len[0] == 32);
    CHECK(q.t[0].pat[0][16] == 1);
    CHECK(q.t[0].pat[0][17] == 3);

    acid_seq_dup_pat(&q, 0, 0); // 32 -> 64
    CHECK(q.t[0].len[0] == 64);
    CHECK(q.t[0].pat[0][32] == 1);

    acid_seq_dup_pat(&q, 0, 0); // 64 -> 128
    CHECK(q.t[0].len[0] == 128);
    CHECK(q.t[0].pat[0][64] == 1);

    acid_seq_dup_pat(&q, 0, 0); // 128 -> 256
    CHECK(q.t[0].len[0] == 256);
}

TEST(test_slide_lookahead_limit_64)
{
    setup();
    acid_seq_set_len(&q, 0, 0, 128);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 70, 5);
    run(0);
    tick(-1);
    CHECK(ev[0].slide_ticks == 0);
}

TEST(test_blob_v3_backward_compat)
{
    #define TRACK_BLOB_V3 (16 * ACID_SEQ_PATS + 4 * ACID_SEQ_PATS + ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS + 2)
    #define BLOB_V3_LEN_TEST (4 + 2 * TRACK_BLOB_V3 + 1)
    static uint8_t v3_blob[BLOB_V3_LEN_TEST];
    memset(v3_blob, 0, sizeof v3_blob);
    v3_blob[0] = 'S';
    v3_blob[1] = 'Q';
    v3_blob[2] = '1';
    v3_blob[3] = 3;
    acid_seq_t q2;
    acid_seq_init(&q2);
    CHECK(acid_seq_import(&q2, v3_blob, BLOB_V3_LEN_TEST) == 1);
    CHECK(q2.t[0].len[0] == 16);
}

TEST(test_four_tracks_and_bases)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0);
    acid_seq_set_step(&q, 1, 0, 0, 0);
    acid_seq_set_step(&q, 2, 0, 0, 0);
    acid_seq_set_step(&q, 3, 0, 0, 0);

    acid_seq_ev_t off[2];
    for (int s = 0; s < 4; s++) {
        acid_seq_run(&q, s, 1, 0, off);
    }

    int n = tick(-1);
    CHECK(n == 4);
    int notes[4] = {0};
    for (int i = 0; i < n; i++) {
        notes[ev[i].synth] = ev[i].note;
    }
    CHECK(notes[0] == 36);
    CHECK(notes[1] == 48);
    CHECK(notes[2] == 36);
    CHECK(notes[3] == 48);
}

TEST(test_seq_param_locks)
{
    setup();
    CHECK(acid_seq_set_lock(&q, 0, 0, 0, 2, 64) == 1);
    CHECK(acid_seq_set_lock(&q, 0, 0, 0, 2, 80) == 1);
    acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP];
    int n = acid_seq_step_locks(&q, 0, 0, 0, out);
    CHECK(n == 1);
    CHECK(out[0].step == 0 && out[0].enc == 2 && out[0].val == 80);

    CHECK(acid_seq_set_lock(&q, 0, 0, 0, 2, ACID_SEQ_LOCK_NONE) == 1);
    CHECK(acid_seq_step_locks(&q, 0, 0, 0, out) == 0);

    CHECK(acid_seq_set_lock(&q, 0, 0, 5, 2, 10) == 1);
    CHECK(acid_seq_set_lock(&q, 0, 0, 5, 3, 20) == 1);
    CHECK(acid_seq_set_lock(&q, 0, 0, 5, 4, 30) == 1);
    CHECK(acid_seq_set_lock(&q, 0, 0, 5, 5, 40) == 1);
    CHECK(acid_seq_set_lock(&q, 0, 0, 5, 6, 50) == 0);

    acid_seq_clear_step_locks(&q, 0, 0, 5);
    CHECK(acid_seq_step_locks(&q, 0, 0, 5, out) == 0);

    acid_seq_set_lock(&q, 0, 0, 0, 2, 100);
    run(0);
    tick(-1);
    uint16_t restore_mask = 0;
    int locks_count = acid_seq_take_locks(&q, 0, out, &restore_mask);
    CHECK(locks_count == 1);
    CHECK(out[0].enc == 2 && out[0].val == 100);
    CHECK(restore_mask == 0);

    tick(-1);
    locks_count = acid_seq_take_locks(&q, 0, out, &restore_mask);
    CHECK(locks_count == 0);

    for (int t = 2; t < 6; t++) {
        tick(-1);
    }
    tick(-1);
    locks_count = acid_seq_take_locks(&q, 0, out, &restore_mask);
    CHECK(locks_count == 0);
    CHECK(restore_mask == (1u << 2));

    uint16_t stopped = acid_seq_stop_locks(&q, 0);
    CHECK(stopped == 0);
}

TEST(test_seq_dup_pat_locks)
{
    setup();
    acid_seq_set_lock(&q, 0, 0, 2, 5, 42);
    acid_seq_dup_pat(&q, 0, 0);
    acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP];
    CHECK(acid_seq_step_locks(&q, 0, 0, 18, out) == 1);
    CHECK(out[0].step == 18 && out[0].enc == 5 && out[0].val == 42);
}

// Укорачивание длины такта посреди шага (tick != 0) переключает песню на следующий такт.
TEST(test_shrink_len_mid_step_triggers_song_next)
{
    setup();
    one_note(0, 0, 0);
    one_note(0, 1, 4);
    row(0, 0, "AB", 1);
    run(0);

    for (int t = 0; t < 2 * 6 + 2; t++) {
        tick(-1);
    }
    CHECK(q.t[0].cur_pat == 0);
    CHECK(q.t[0].step == 2);
    CHECK(q.t[0].tick == 2);

    acid_seq_set_len(&q, 0, 0, 2);

    tick(-1);
    CHECK(q.t[0].cur_pat == 1);
    CHECK(q.t[0].step == 0);
    CHECK(q.t[0].tick == 1);
    CHECK(nev >= 1);
    CHECK(ev[0].on && ev[0].note == 40);
}

TEST(test_256_song_boundary)
{
    setup();
    acid_seq_set_len(&q, 0, 0, 256);
    CHECK(q.t[0].len[0] == 256);
    uint8_t cells[ACID_SEQ_CELLS];
    memset(cells, ACID_SEQ_EMPTY, sizeof cells);
    cells[0] = 0; cells[1] = 1;
    acid_seq_set_row(&q, 0, 0, cells, 1);
    acid_seq_run(&q, 0, 1, 0, ev);
    for (int i = 0; i < 256 * 6; i++) tick(-1);
    CHECK(q.t[0].cur_pat == 1);
    CHECK(q.t[0].step == 0);
    static uint8_t blob[ACID_SEQ_BLOB];
    acid_seq_export(&q, blob, sizeof blob);
    static acid_seq_t restored;
    CHECK(acid_seq_import(&restored, blob, sizeof blob));
    CHECK(restored.t[0].len[0] == 256);
}

TEST(test_copy_atomic_pool)
{
    setup();
    for (int st = 0; st < 16; st++) for (int enc = 2; enc < 6; enc++) CHECK(acid_seq_set_lock(&q, 0, 0, st, enc, 90));
    q.t[0].pat[0][16] = 7;
    CHECK(!acid_seq_dup_pat(&q, 0, 0));
    CHECK(q.t[0].len[0] == 16 && q.t[0].pat[0][16] == 7);
    CHECK(acid_seq_copy_steps(&q, 0, 0, 0, 0, 16));
    CHECK(q.t[0].nlocks[0] == 64);
    acid_seq_clear_step_locks(&q, 0, 0, 0);
    CHECK(acid_seq_copy_steps(&q, 0, 0, 1, 255, 1));
    acid_seq_lock_t out[4];
    CHECK(acid_seq_step_locks(&q, 0, 0, 255, out) == 4);
}

TEST(test_v6_migration_and_short_header)
{
    static uint8_t old[4 + 4 * (128 * 8 + 4 * 8 + 8 * 8 + 8 + 2 + 8 * (1 + 64 * 3)) + 1];
    memset(old, 0, sizeof old);
    memcpy(old, "SQ1\6", 4);
    uint8_t *p = old + 4;
    for (int s = 0; s < 4; s++) {
        memset(p, ACID_SEQ_REST, 128 * 8); p[127] = 3; p += 128 * 8;
        p += 16;
        memset(p, 128, 8); p += 16;
        for (int pat = 0; pat < 8; pat++) {
            if (!pat) { p[0] = 1; p[1] = 127; p[2] = 2; p[3] = 90; }
            p += 1 + 64 * 3;
        }
        memset(p, 255, 64); p += 64;
        memset(p, 1, 8); p += 10;
    }
    *p = 123;
    setup();
    CHECK(acid_seq_import(&q, old, sizeof old));
    CHECK(q.bpm == 123 && q.t[3].len[0] == 128);
    CHECK(q.t[3].pat[0][127] == 3 && q.t[3].pat[0][128] == ACID_SEQ_REST);
    CHECK(q.t[3].nlocks[0] == 1);
    CHECK(!acid_seq_import(&q, NULL, 0));
    old[3] = 99;
    CHECK(!acid_seq_import(&q, old, sizeof old));
}

int main(void)
{
    RUN(test_v6_migration_and_short_header);
    RUN(test_copy_atomic_pool);
    RUN(test_256_song_boundary);
    RUN(test_song_walk);
    RUN(test_empty_song_plays_edit);
    RUN(test_empty_row_skipped);
    RUN(test_gate_and_rest);
    RUN(test_accent);
    RUN(test_slide);
    RUN(test_off_matches_on_after_tonal_change);
    RUN(test_waits_bar);
    RUN(test_stop_releases);
    RUN(test_edit_playing_row);
    RUN(test_oct_and_synth2);
    RUN(test_tie_same_note);
    RUN(test_rewind_no_slide_artifact);
    RUN(test_blob_roundtrip);
    RUN(test_step_octave_up);
    RUN(test_pattern_scale);
    RUN(test_blob_v1_imports);
    RUN(test_blob_rejects_foreign);
    RUN(test_clk_rate);
    RUN(test_clk_ext_mutes);
    RUN(test_retrig_x2_x3);
    RUN(test_retrig_keeps_note_and_accent);
    RUN(test_retrig_after_slide_same_note);
    RUN(test_retrig_rest_silent);
    RUN(test_retrig_blob);
    RUN(test_slide_through_rests);
    RUN(test_slide_through_rests_song);
    RUN(test_polymetry_len);
    RUN(test_div_rates);
    RUN(test_slide_ticks_calc);
    RUN(test_blob_v3_roundtrip);
    RUN(test_seq_long_patterns_128);
    RUN(test_acid_seq_dup_pat);
    RUN(test_slide_lookahead_limit_64);
    RUN(test_blob_v3_backward_compat);
    RUN(test_four_tracks_and_bases);
    RUN(test_seq_param_locks);
    RUN(test_seq_dup_pat_locks);
    RUN(test_shrink_len_mid_step_triggers_song_next);
    TEST_MAIN_END();
}


