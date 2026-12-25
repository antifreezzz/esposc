// 8-дорожечный секвенсер ударки: шаги, свинг, триоли, дробь, песня, blob, синт, Grids и экран.
#include "acid_dseq.h"
#include "acid_mod.h"
#include "acid_synth.h"
#include "pl_dseq.h"
#include "test.h"

#include <string.h>

static int hits_of(const acid_hit_t *out, int n, int note)
{
    int k = 0;
    for (int i = 0; i < n; i++) {
        k += out[i].note == note;
    }
    return k;
}

TEST(test_dseq_defaults_and_set)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    for (int p = 0; p < ACID_DSEQ_PATS; p++) {
        CHECK(d.len[p] == 16 && d.div[p] == ACID_DSEQ_DIV_16 && d.swing[p] == 0);
    }
    for (int r = 0; r < ACID_DSEQ_ROWS; r++) {
        CHECK(d.rep[r] == 1);
        for (int c = 0; c < ACID_DSEQ_CELLS; c++) CHECK(d.cell[r][c] == ACID_SEQ_EMPTY);
    }
    CHECK(d.run == 0 && d.edit == 0);

    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_ACCENT, 2, 1));
    CHECK(d.pat[0][0][0] == acid_dseq_make_step(ACID_DSEQ_ACCENT, 2, 1));
    acid_dseq_set_step(&d, 8, 0, 0, 1);
    acid_dseq_set_step(&d, 0, 8, 0, 1);
    acid_dseq_set_step(&d, 0, 0, 32, 1);
    CHECK(d.pat[0][0][0] == acid_dseq_make_step(ACID_DSEQ_ACCENT, 2, 1));

    uint8_t steps[ACID_DSEQ_STEPS];
    memset(steps, 0xFF, sizeof steps);
    acid_dseq_set_pat_drum(&d, 1, 2, steps);
    CHECK(d.pat[1][2][0] == 0x7F && d.pat[1][2][31] == 0x7F);

    acid_dseq_set_cfg(&d, 0, 0, 0, 0);
    acid_dseq_set_cfg(&d, 0, 33, 0, 0);
    acid_dseq_set_cfg(&d, 0, 16, ACID_DSEQ_DIVS, 0);
    acid_dseq_set_cfg(&d, 0, 16, 0, 4);
    CHECK(d.len[0] == 16 && d.div[0] == 0 && d.swing[0] == 0);
    acid_dseq_set_cfg(&d, 3, 24, ACID_SEQ_DIV_8T, 2);
    CHECK(d.len[3] == 24 && d.div[3] == ACID_SEQ_DIV_8T && d.swing[3] == 2);

    uint8_t cells[ACID_DSEQ_CELLS] = {2, 0, 8, ACID_SEQ_EMPTY, 0, 0, 0, 0};
    acid_dseq_set_row(&d, 1, cells, 4);
    CHECK(d.cell[1][0] == 2 && d.cell[1][1] == 0 && d.cell[1][2] == ACID_SEQ_EMPTY && d.rep[1] == 4);
    acid_dseq_set_row(&d, 8, cells, 1);
    acid_dseq_set_row(&d, 1, cells, 17);
    CHECK(d.rep[1] == 4);

    acid_dseq_set_edit(&d, 5);
    CHECK(d.edit == 5);
    acid_dseq_set_edit(&d, 8);
    CHECK(d.edit == 5);
}

TEST(test_dseq_basic_pattern)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 4, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_ACCENT, 0, 0));
    acid_dseq_set_step(&d, 0, 1, 2, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);

    int kicks = 0, snares = 0;
    for (int i = 0; i < 24; i++) {
        acid_hit_t out[16];
        int n = acid_dseq_clock(&d, -1, out);
        for (int k = 0; k < n; k++) {
            if (out[k].note == 36) {
                CHECK(i == 0);
                CHECK(out[k].vel == ACID_DSEQ_VEL_ACCENT);
                kicks++;
            } else if (out[k].note == 38) {
                CHECK(i == 12);
                CHECK(out[k].vel == ACID_DSEQ_VEL_HIT);
                snares++;
            } else {
                CHECK(0);
            }
        }
    }
    CHECK(kicks == 1 && snares == 1);
}

TEST(test_dseq_swing)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 2, ACID_SEQ_DIV_16, 2);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 1, 1, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);
    int snare_at = -1;
    for (int i = 0; i < 16 && snare_at < 0; i++) {
        acid_hit_t out[16];
        int n = acid_dseq_clock(&d, -1, out);
        if (hits_of(out, n, 38)) {
            snare_at = i;
        }
    }
    CHECK(snare_at == 8); // 16-я с swing 2: 8 тиков, следующая 4

    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 2, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 1, 1, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);
    snare_at = -1;
    for (int i = 0; i < 16 && snare_at < 0; i++) {
        acid_hit_t out[16];
        int n = acid_dseq_clock(&d, -1, out);
        if (hits_of(out, n, 38)) {
            snare_at = i;
        }
    }
    CHECK(snare_at == 6);
}

TEST(test_dseq_triplet_len)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 3, ACID_SEQ_DIV_8T, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 1, 1, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 2, 2, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);
    int at[4], na = 0;
    for (int i = 0; i < 24; i++) {
        acid_hit_t out[16];
        int n = acid_dseq_clock(&d, -1, out);
        if (n > 0 && na < 4) {
            at[na++] = i;
        }
    }
    CHECK(na == 3 && at[0] == 0 && at[1] == 8 && at[2] == 16); // 8 тиков на шаг, len 3
}

TEST(test_dseq_rolls)
{
    for (int roll = 1; roll <= 3; roll++) {
        acid_dseq_t d;
        acid_dseq_init(&d);
        acid_dseq_set_cfg(&d, 0, 1, ACID_SEQ_DIV_16, 0);
        acid_dseq_set_step(&d, 0, 3, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, roll));
        acid_dseq_run(&d, 1, 0);
        int at[4], vel[4], na = 0;
        for (int i = 0; i < 6; i++) {
            acid_hit_t out[16];
            int n = acid_dseq_clock(&d, -1, out);
            for (int k = 0; k < n && na < 4; k++) {
                at[na] = i;
                vel[na] = out[k].vel;
                na++;
            }
        }
        if (roll == 1) {
            CHECK(na == 2 && at[0] == 0 && at[1] == 3 && vel[0] == 92 && vel[1] == 69);
        } else {
            CHECK(na == 3 && at[0] == 0 && at[1] == 2 && at[2] == 4 && vel[1] == 69 && vel[2] == 69);
        }
    }

    // Короткий шаг (1/32, 3 тика): дробь на 2 не влезает, повторов нет.
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 1, ACID_SEQ_DIV_32, 0);
    acid_dseq_set_step(&d, 0, 3, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 1));
    acid_dseq_run(&d, 1, 0);
    int hits = 0;
    for (int i = 0; i < 3; i++) {
        acid_hit_t out[16];
        hits += acid_dseq_clock(&d, -1, out);
    }
    CHECK(hits == 1);
}

TEST(test_dseq_armed_start)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 4, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 1);
    acid_hit_t out[16];
    CHECK(acid_dseq_clock(&d, 3, out) == 0);
    CHECK(acid_dseq_clock(&d, -1, out) == 0);
    CHECK(acid_dseq_clock(&d, 0, out) == 1 && out[0].note == 36);
    CHECK(acid_dseq_clock(&d, 1, out) == 0); // тот же шаг, тик 1
}

TEST(test_dseq_song_chain)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 1, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_cfg(&d, 1, 1, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 1, 1, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    uint8_t cells[ACID_DSEQ_CELLS] = {0, 1, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY,
                                      ACID_SEQ_EMPTY, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY};
    acid_dseq_set_row(&d, 0, cells, 1);
    acid_dseq_run(&d, 1, 0);
    acid_hit_t out[16];
    CHECK(acid_dseq_clock(&d, -1, out) == 1 && out[0].note == 36);
    int snare_at = -1, kick_at = -1;
    for (int i = 1; i < 18; i++) {
        int n = acid_dseq_clock(&d, -1, out);
        if (hits_of(out, n, 38) && snare_at < 0) snare_at = i;
        if (hits_of(out, n, 36) && snare_at >= 0 && kick_at < 0) kick_at = i;
    }
    CHECK(snare_at == 6 && kick_at == 12);

    // Песня пуста: играет такт экрана (edit).
    acid_dseq_init(&d);
    acid_dseq_set_edit(&d, 3);
    acid_dseq_set_cfg(&d, 3, 1, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 3, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);
    CHECK(acid_dseq_clock(&d, -1, out) == 1 && out[0].note == 36);
    int again = 0;
    for (int i = 1; i < 7; i++) {
        int n = acid_dseq_clock(&d, -1, out);
        again += hits_of(out, n, 36);
    }
    CHECK(again == 1); // шаг 0 такта 3 на седьмом тике
}

TEST(test_dseq_rewind)
{
    acid_dseq_t d;
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 2, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 1, 1, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_run(&d, 1, 0);
    acid_hit_t out[16];
    for (int i = 0; i < 8; i++) acid_dseq_clock(&d, -1, out);
    CHECK(d.step == 1);
    acid_dseq_rewind(&d);
    CHECK(d.run == 1 && d.step == 0 && d.tick == 0 && d.armed == 0);
    CHECK(acid_dseq_clock(&d, -1, out) == 1 && out[0].note == 36);
}

TEST(test_dseq_export_import)
{
    static acid_dseq_t src, dst;
    static uint8_t buf[ACID_DSEQ_BLOB];
    acid_dseq_init(&src);
    acid_dseq_set_cfg(&src, 0, 24, ACID_SEQ_DIV_8T, 2);
    acid_dseq_set_cfg(&src, 2, 8, ACID_SEQ_DIV_32, 1);
    acid_dseq_set_step(&src, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_ACCENT, 0, 1));
    acid_dseq_set_step(&src, 2, 3, 5, acid_dseq_make_step(ACID_DSEQ_HIT, 1, 0));
    uint8_t cells[ACID_DSEQ_CELLS] = {2, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY,
                                      ACID_SEQ_EMPTY, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY, ACID_SEQ_EMPTY};
    acid_dseq_set_row(&src, 1, cells, 3);
    acid_dseq_set_edit(&src, 2);
    src.run = 1;

    size_t n = acid_dseq_export(&src, buf, sizeof buf);
    CHECK(n == ACID_DSEQ_HEADER + 2 * (1 + ACID_DSEQ_STEPS)); // два непустых паттерна, по одному барабану
    acid_dseq_init(&dst);
    CHECK(acid_dseq_import(&dst, buf, n));
    CHECK(dst.run == 1 && dst.edit == 2);
    CHECK(dst.len[0] == 24 && dst.div[0] == ACID_SEQ_DIV_8T && dst.swing[0] == 2);
    CHECK(dst.len[2] == 8 && dst.div[2] == ACID_SEQ_DIV_32 && dst.swing[2] == 1);
    CHECK(dst.pat[0][0][0] == acid_dseq_make_step(ACID_DSEQ_ACCENT, 0, 1));
    CHECK(dst.pat[2][3][5] == acid_dseq_make_step(ACID_DSEQ_HIT, 1, 0));
    CHECK(dst.cell[1][0] == 2 && dst.cell[1][1] == ACID_SEQ_EMPTY && dst.rep[1] == 3);

    static acid_dseq_t keep;
    keep = dst;
    buf[0] = 'X';
    CHECK(!acid_dseq_import(&dst, buf, n));
    buf[0] = 'D';
    CHECK(!acid_dseq_import(&dst, buf, n - 1));
    CHECK(!acid_dseq_import(&dst, buf, n + 1));
    CHECK(memcmp(&dst, &keep, sizeof dst) == 0);

    buf[ACID_DSEQ_HEADER - 1] = 0x80; // бит паттерна вне диапазона
    CHECK(!acid_dseq_import(&dst, buf, n));
    buf[ACID_DSEQ_HEADER - 1] = 0x05;

    acid_dseq_init(&src);
    n = acid_dseq_export(&src, buf, sizeof buf);
    CHECK(n == ACID_DSEQ_HEADER);
    CHECK(acid_dseq_import(&dst, buf, n));
    CHECK(dst.run == 0 && dst.len[0] == 16);
}

TEST(test_dseq_note_mapping)
{
    CHECK(acid_dseq_note(0, 0) == 36);
    CHECK(acid_dseq_note(1, 3) == 38);
    CHECK(acid_dseq_note(2, 0) == 39);
    CHECK(acid_dseq_note(3, 0) == 42 && acid_dseq_note(3, 1) == 46 && acid_dseq_note(3, 2) == 44);
    CHECK(acid_dseq_note(3, 7) == 42);
    CHECK(acid_dseq_note(4, 0) == 51 && acid_dseq_note(4, 1) == 53 && acid_dseq_note(4, 2) == 49);
    static const uint8_t toms[6] = {41, 43, 45, 47, 48, 50};
    for (int i = 0; i < 6; i++) CHECK(acid_dseq_note(5, i) == toms[i]);
    CHECK(acid_dseq_note(5, 7) == 50);
    CHECK(acid_dseq_note(6, 0) == 37);
    CHECK(acid_dseq_note(7, 0) == 56);
    CHECK(acid_dseq_vel(ACID_DSEQ_OFF) == 0 && acid_dseq_vel(ACID_DSEQ_GHOST) == 48 &&
          acid_dseq_vel(ACID_DSEQ_HIT) == 92 && acid_dseq_vel(ACID_DSEQ_ACCENT) == 122);
}

TEST(test_dseq_synth_drums)
{
    static acid_synth_t s;
    static acid_dseq_t d;
    memset(&s, 0, sizeof s);
    acid_synth_init(&s, 48000.0f);
    acid_dseq_init(&d);
    acid_dseq_set_cfg(&d, 0, 1, ACID_SEQ_DIV_16, 0);
    acid_dseq_set_step(&d, 0, 0, 0, acid_dseq_make_step(ACID_DSEQ_ACCENT, 0, 0));
    acid_dseq_set_step(&d, 0, 1, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 2, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_dseq_set_step(&d, 0, 3, 0, acid_dseq_make_step(ACID_DSEQ_HIT, 0, 0));
    acid_synth_use_dseq(&s, &d);
    acid_dseq_run(&d, 1, 0);
    acid_midi_event_t clk = {.type = ACID_MIDI_CLOCK};
    acid_synth_midi(&s, &clk);
    unsigned trig = acid_synth_take_trig(&s);
    CHECK(trig & ACID_TRIG_KICK);
    CHECK(trig & ACID_TRIG_SNARE);
    CHECK(trig & ACID_TRIG_CLAP);
    CHECK(trig & ACID_TRIG_HAT);
    CHECK(s.kick_vel > 0.0f && s.snare_vel > 0.0f && s.clap_vel > 0.0f && s.hat_vel > 0.0f);

    acid_midi_event_t stop = {.type = ACID_MIDI_STOP};
    acid_synth_midi(&s, &stop);
    CHECK(d.run == 0);
    acid_synth_midi(&s, &clk);
    trig = acid_synth_take_trig(&s);
    CHECK(!(trig & ACID_TRIG_KICK));
}

TEST(test_dseq_stamp_grids_16)
{
    static pl_dseq_dump_t dump;
    memset(&dump, 0, sizeof dump);
    dump.pat[0][2][0] = 0x15;
    dump.pat[0][5][1] = 0x16;
    dump.pat[0][6][2] = 0x17;
    dump.pat[0][7][3] = 0x18;
    uint8_t raw[16] = {0};
    raw[2] = 64;
    raw[3] = 64;
    raw[4] = raw[5] = raw[6] = 127;
    raw[8] = PL_DSEQ_HAT_CLOSED;
    raw[9] = PL_DSEQ_TIME_HAT;
    raw[13] = PL_GRIDS_SRC_MAP;
    raw[14] = 2;
    pl_dseq_stamp_grids(&dump, 0, raw, NULL);
    CHECK(dump.len[0] == 32 && dump.div[0] == PL_DSEQ_DIV_16 && dump.swing[0] == 2);
    const uint8_t dens[3] = {pl_grids_u8(raw[4]), pl_grids_u8(raw[5]), pl_grids_u8(raw[6])};
    const uint8_t zero[3] = {0, 0, 0};
    for (int s = 0; s < 32; s++) {
        uint16_t st = pl_grids_src_step(PL_GRIDS_SRC_MAP, NULL, pl_grids_u8(raw[2]), pl_grids_u8(raw[3]), dens,
                                        zero, s);
        for (int dr = 0; dr < 2; dr++) {
            int lv = ((st >> dr) & 1) ? ((st >> (3 + dr)) & 1 ? PL_DSEQ_ACCENT
                                                              : (st >> (6 + dr)) & 1 ? PL_DSEQ_GHOST
                                                                                       : PL_DSEQ_HIT)
                                      : PL_DSEQ_OFF;
            CHECK(dump.pat[0][dr][s] == (lv ? pl_dseq_make_step(lv, 0, 0) : 0));
        }
        int hat = ((st >> 2) & 1) ? ((st >> 5) & 1 ? PL_DSEQ_ACCENT
                                                    : (st >> 8) & 1 ? PL_DSEQ_GHOST : PL_DSEQ_HIT)
                                  : PL_DSEQ_OFF;
        CHECK(dump.pat[0][3][s] == (hat ? pl_dseq_make_step(hat, PL_DSEQ_HAT_SUB_CLOSED, 0) : 0));
        CHECK(dump.pat[0][4][s] == 0); // time HAT: тарелки молчат
    }
    CHECK(dump.pat[0][2][0] == 0x15 && dump.pat[0][5][1] == 0x16 && dump.pat[0][6][2] == 0x17 &&
          dump.pat[0][7][3] == 0x18);
}

TEST(test_dseq_stamp_grids_12t_user)
{
    static pl_dseq_dump_t dump;
    static pl_grids_pat_t user[PL_GRIDS_USER];
    memset(&dump, 0, sizeof dump);
    pl_grids_user_init(user);
    user[1].grid = PL_GRIDS_12T;
    user[1].len = 24;
    user[1].lv[0 * PL_GRIDS_STEPS + 0] = PL_GRIDS_LV_ACC;
    user[1].lv[1 * PL_GRIDS_STEPS + 5] = PL_GRIDS_LV_HIT;
    user[1].lv[2 * PL_GRIDS_STEPS + 7] = PL_GRIDS_LV_GHOST;
    uint8_t raw[16] = {0};
    raw[2] = 0;
    raw[3] = 0;
    raw[4] = raw[5] = raw[6] = 127;
    raw[8] = PL_DSEQ_HAT_CLOSED;
    raw[9] = PL_DSEQ_TIME_HAT;
    raw[13] = PL_GRIDS_SRC_USER + 1;
    raw[14] = 3;
    pl_dseq_stamp_grids(&dump, 0, raw, user);
    CHECK(dump.len[0] == 24 && dump.div[0] == PL_DSEQ_DIV_8T && dump.swing[0] == 0);
    const uint8_t dens[3] = {255, 255, 255};
    const uint8_t zero[3] = {0, 0, 0};
    for (int s = 0; s < 24; s++) {
        int g = (s / 12) * 16 + s % 12;
        uint16_t st = pl_grids_src_step(PL_GRIDS_SRC_USER + 1, user, 0, 0, dens, zero, g);
        int kick = ((st >> 0) & 1) ? ((st >> 3) & 1 ? PL_DSEQ_ACCENT : PL_DSEQ_HIT) : PL_DSEQ_OFF;
        int snare = ((st >> 1) & 1) ? ((st >> 4) & 1 ? PL_DSEQ_ACCENT : PL_DSEQ_HIT) : PL_DSEQ_OFF;
        int hat = ((st >> 2) & 1) ? ((st >> 5) & 1 ? PL_DSEQ_ACCENT
                                                    : (st >> 8) & 1 ? PL_DSEQ_GHOST : PL_DSEQ_HIT)
                                 : PL_DSEQ_OFF;
        CHECK(dump.pat[0][0][s] == (kick ? pl_dseq_make_step(kick, 0, 0) : 0));
        CHECK(dump.pat[0][1][s] == (snare ? pl_dseq_make_step(snare, 0, 0) : 0));
        CHECK(dump.pat[0][3][s] == (hat ? pl_dseq_make_step(hat, PL_DSEQ_HAT_SUB_CLOSED, 0) : 0));
    }
}

TEST(test_dseq_stamp_grids_pedal_ride)
{
    static pl_dseq_dump_t dump;
    static pl_grids_pat_t user[PL_GRIDS_USER];
    pl_grids_user_init(user);
    user[0].grid = PL_GRIDS_16;
    user[0].len = 32;
    user[0].lv[2 * PL_GRIDS_STEPS + 4] = PL_GRIDS_LV_GHOST;  // педаль на 2
    user[0].lv[2 * PL_GRIDS_STEPS + 12] = PL_GRIDS_LV_GHOST; // педаль на 4
    user[0].lv[2 * PL_GRIDS_STEPS + 0] = PL_GRIDS_LV_ACC;    // открытый/колокол
    uint8_t raw[16] = {0};
    raw[4] = raw[5] = raw[6] = 127;
    raw[8] = PL_DSEQ_HAT_OPEN;
    raw[9] = PL_DSEQ_TIME_RIDE;
    raw[13] = PL_GRIDS_SRC_USER;
    pl_dseq_stamp_grids(&dump, 0, raw, user);
    CHECK(acid_dseq_step_roll(0) == 0);
    CHECK(dump.pat[0][3][0] == pl_dseq_make_step(PL_DSEQ_ACCENT, PL_DSEQ_HAT_SUB_OPEN, 0));
    CHECK(dump.pat[0][4][0] == pl_dseq_make_step(PL_DSEQ_ACCENT, PL_DSEQ_CYM_SUB_BELL, 0));
    CHECK(dump.pat[0][3][4] == pl_dseq_make_step(PL_DSEQ_GHOST, PL_DSEQ_HAT_SUB_PEDAL, 0));
    CHECK(dump.pat[0][4][4] == pl_dseq_make_step(PL_DSEQ_GHOST, PL_DSEQ_CYM_SUB_RIDE, 0));
    CHECK(dump.pat[0][3][12] == pl_dseq_make_step(PL_DSEQ_GHOST, PL_DSEQ_HAT_SUB_PEDAL, 0));
}

TEST(test_dseq_rect_at_drag)
{
    int x, y, w, h;
    // Каждый существующий элемент обоих видов лежит в рабочей области 480x480: x 0..480, y 116..432.
    for (int view = PL_DSEQ_PATTERN; view <= PL_DSEQ_SONG; view++) {
        for (int id = PL_DST_RUN; id < PL_DST_IDS; id++) {
            int imax = id == PL_DST_BAR    ? 16
                       : id == PL_DST_PAT  ? 8
                       : id == PL_DST_PAGE ? 2
                       : id == PL_DST_CELL ? 8
                                           : 2;
            int rmax = (id == PL_DST_CELL || id == PL_DST_REP) ? PL_DSEQ_ROWS : 1;
            for (int idx = 0; idx < imax; idx++) {
                for (int row = 0; row < rmax; row++) {
                    if (!pl_dseq_rect(view, id, idx, row, &x, &y, &w, &h)) {
                        continue;
                    }
                    CHECK(x >= 0 && x + w <= 480 && y >= 116 && y + h <= 432);
                }
            }
        }
    }

    CHECK(pl_dseq_rect(PL_DSEQ_PATTERN, PL_DST_RUN, 0, -1, &x, &y, &w, &h));
    CHECK(x == 4 && y == 118 && w == 56 && h == 32);
    CHECK(!pl_dseq_rect(PL_DSEQ_PATTERN, PL_DST_BRUSH, 2, -1, &x, &y, &w, &h));
    CHECK(!pl_dseq_rect(PL_DSEQ_SONG, PL_DST_PAGE, 0, -1, &x, &y, &w, &h));
    CHECK(!pl_dseq_rect(PL_DSEQ_PATTERN, PL_DST_REP, 0, 0, &x, &y, &w, &h));
    CHECK(!pl_dseq_rect(PL_DSEQ_PATTERN, PL_DST_CELL, 16, 0, &x, &y, &w, &h));

    int arg = -1, row = -1;
    CHECK(pl_dseq_at(PL_DSEQ_PATTERN, 210, PL_DSEQ_TIER1_Y + 57, &arg, &row) == PL_DST_BAR);
    CHECK(arg == 11 && row == -1);
    CHECK(pl_dseq_at(PL_DSEQ_PATTERN, 4 + 5 * 44 + 20, 154 + 15, &arg, &row) == PL_DST_PAT);
    CHECK(arg == 5 && row == -1);
    CHECK(pl_dseq_at(PL_DSEQ_PATTERN, 364 + 56 + 26, 154 + 15, &arg, &row) == PL_DST_PAGE);
    CHECK(arg == 1 && row == -1);
    CHECK(pl_dseq_at(PL_DSEQ_PATTERN, 20, 130, &arg, &row) == PL_DST_RUN);
    CHECK(arg == 0 && row == -1);
    CHECK(pl_dseq_at(PL_DSEQ_PATTERN, 500, 470, &arg, &row) == PL_DST_NONE);
    CHECK(pl_dseq_at(PL_DSEQ_SONG, 4 + 2 * 50 + 20, 156 + 1 * 34 + 15, &arg, &row) == PL_DST_CELL);
    CHECK(arg == 2 && row == 1);
    CHECK(pl_dseq_at(PL_DSEQ_SONG, 408 + 34, 156 + 3 * 34 + 15, &arg, &row) == PL_DST_REP);
    CHECK(arg == 0 && row == 3);

    CHECK(pl_dseq_bar_lv(10) == PL_DSEQ_ACCENT);
    CHECK(pl_dseq_bar_lv(45) == PL_DSEQ_HIT);
    CHECK(pl_dseq_bar_lv(75) == PL_DSEQ_GHOST);
    CHECK(pl_dseq_bar_lv(95) == PL_DSEQ_OFF);

    uint8_t steps[16] = {0};
    pl_dseq_drag_t dr;
    // Тап переключает шаг, неподвижный повтор после него ничего не трогает.
    pl_dseq_drag_begin(&dr, PL_DSEQ_BRUSH_VEL, 0);
    CHECK(pl_dseq_drag(&dr, steps, 30, PL_DSEQ_TIER0_Y + 45, 0) == 1);
    CHECK(steps[0] == pl_dseq_make_step(PL_DSEQ_HIT, 0, 0));
    CHECK(pl_dseq_drag(&dr, steps, 30, PL_DSEQ_TIER0_Y + 45, 0) == 0);
    CHECK(steps[0] == pl_dseq_make_step(PL_DSEQ_HIT, 0, 0));

    // Протяжка по двум ярусам: высота задаёт уровень, дробь шага сохраняется.
    pl_dseq_drag_begin(&dr, PL_DSEQ_BRUSH_VEL, 1);
    CHECK(pl_dseq_drag(&dr, steps, 3 * PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER1_Y + 10, 1) == 1);
    CHECK(steps[11] == pl_dseq_make_step(PL_DSEQ_ACCENT, 1, 0));
    CHECK(pl_dseq_drag(&dr, steps, 3 * PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER1_Y + 45, 1) == 1);
    CHECK(steps[11] == pl_dseq_make_step(PL_DSEQ_HIT, 1, 0));
    CHECK(pl_dseq_drag(&dr, steps, 3 * PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER1_Y + 95, 1) == 1);
    CHECK(steps[11] == 0);
    CHECK(pl_dseq_drag(&dr, steps, 2 * PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER0_Y + 75, 1) == 1);
    CHECK(steps[2] == pl_dseq_make_step(PL_DSEQ_GHOST, 1, 0));

    // ROLL листает дробь и не стирает уже выбранный вариант (sub) шага.
    steps[1] = pl_dseq_make_step(PL_DSEQ_HIT, PL_DSEQ_HAT_SUB_OPEN, 0);
    pl_dseq_drag_begin(&dr, PL_DSEQ_BRUSH_ROLL, 0);
    CHECK(!pl_dseq_drag(&dr, steps, 7*PL_DSEQ_BAR_W+10, PL_DSEQ_TIER1_Y+45, 0));
    CHECK(dr.last_step==15);
    CHECK(pl_dseq_drag(&dr, steps, PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER0_Y + 45, 1) == 1);
    CHECK(steps[1] == pl_dseq_make_step(PL_DSEQ_HIT, PL_DSEQ_HAT_SUB_OPEN, 1));
    CHECK(pl_dseq_drag(&dr, steps, PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER0_Y + 45, 1) == 0); // один оборот на шаг
    CHECK(pl_dseq_drag(&dr, steps, 0, PL_DSEQ_TIER0_Y + 45, 1) == 1); // пустой шаг переключился тапом ранее
    CHECK(pl_dseq_drag(&dr, steps, PL_DSEQ_BAR_W + 10, PL_DSEQ_TIER0_Y + 45, 1) == 1);
    CHECK(pl_dseq_step_roll(steps[1]) == 2);
    CHECK(pl_dseq_step_sub(steps[1]) == PL_DSEQ_HAT_SUB_OPEN);
}

int main(void)
{
    RUN(test_dseq_defaults_and_set);
    RUN(test_dseq_basic_pattern);
    RUN(test_dseq_swing);
    RUN(test_dseq_triplet_len);
    RUN(test_dseq_rolls);
    RUN(test_dseq_armed_start);
    RUN(test_dseq_song_chain);
    RUN(test_dseq_rewind);
    RUN(test_dseq_export_import);
    RUN(test_dseq_note_mapping);
    RUN(test_dseq_synth_drums);
    RUN(test_dseq_stamp_grids_16);
    RUN(test_dseq_stamp_grids_12t_user);
    RUN(test_dseq_stamp_grids_pedal_ride);
    RUN(test_dseq_rect_at_drag);
    TEST_MAIN_END();
}
