// 2D-вейвтейбл DRAW (тип 26): хранилище acid_wt, 16 интегрированных волн 4x4, движок Plaits 24
// (билинейный морфинг X/Y + реальный wavefolder), тип в синте и чтение старых blob.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acid.h"
#include "acid_plaits.h"
#include "acid_wt.h"
#include "test.h"

#define BLK ACID_PLAITS_BLOCK
#define SR 48000.0f
#define SYN1 6 // страница синта 1 (внутри acid_synth.c - PAGE_SYNTH1)

static _Alignas(4) uint8_t tables_[ACID_WT_OSC_SIZE];
static float buf_[48000 * 2];
static float buf_a_[24000], buf_b_[24000];
static acid_wt_t wt_;
static acid_synth_t s_, sa_, sb_; // большие структуры: не на стеке

static float rms_(const float *x, int n)
{
    double sq = 0.0;
    for (int i = 0; i < n; i++) {
        sq += (double)x[i] * x[i];
    }
    return (float)sqrt(sq / n);
}

static int finite_(const float *x, int n)
{
    for (int i = 0; i < n; i++) {
        if (!isfinite(x[i])) {
            return 0;
        }
    }
    return 1;
}

static int zero_crossings_(const float *x, int n)
{
    int zc = 0;
    for (int i = 1; i < n; i++) {
        if ((x[i - 1] <= 0.0f && x[i] > 0.0f) || (x[i - 1] >= 0.0f && x[i] < 0.0f)) {
            zc++;
        }
    }
    return zc;
}

// Частота по автокорреляции: пик в окне 40 Гц..2 кГц и параболическая доводка по трём отсчётам.
static double hz_(const float *x, int n)
{
    int min_lag = (int)(SR / 2000.0f), max_lag = (int)(SR / 40.0f);
    if (max_lag > n / 2) {
        max_lag = n / 2;
    }
    double best = -1e30, best2 = -1e30, prev = 0.0, cur = 0.0;
    int lag = 0;
    for (int d = min_lag; d <= max_lag; d++) {
        double s = 0.0;
        for (int i = 0; i + d < n; i += 4) {
            s += (double)x[i] * x[i + d];
        }
        prev = cur;
        cur = s;
        if (cur > best && prev < cur && d < max_lag) {
            best = cur;
            best2 = prev;
            lag = d;
        }
    }
    if (!lag) {
        return 0.0;
    }
    double y0 = best2, y1 = best, y2 = 0.0;
    for (int i = 0; i + lag + 1 < n; i += 4) {
        y2 += (double)x[i] * x[i + lag + 1];
    }
    double denom = y0 - 2.0 * y1 + y2;
    double off = denom != 0.0 ? 0.5 * (y0 - y2) / denom : 0.0;
    return (double)SR / ((double)lag + off);
}

static void plaits_render_(acid_plaits_t *p, const acid_plaits_params_t *pp, float *out, int n)
{
    for (int i = 0; i + BLK <= n; i += BLK) {
        acid_plaits_render(p, pp, out + i, BLK);
    }
}

TEST(test_wt_blob_and_tables)
{
    acid_wt_init(&wt_);
    CHECK(!acid_wt_take_save(&wt_));

    uint8_t custom[ACID_WT_POINTS];
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        custom[i] = (uint8_t)(128 + (i < 64 ? 80 : -80));
    }
    CHECK(!acid_wt_set(&wt_, -1, custom));
    CHECK(!acid_wt_set(&wt_, ACID_WT_CELLS, custom));
    CHECK(acid_wt_set(&wt_, 5, custom));
    CHECK(acid_wt_take_save(&wt_));
    CHECK(acid_wt_set(&wt_, 5, custom) && !acid_wt_take_save(&wt_)); // без изменений

    static uint8_t blob[ACID_WT_BLOB];
    CHECK(acid_wt_export(&wt_, blob, sizeof blob) == ACID_WT_BLOB);
    CHECK(blob[0] == 'W' && blob[1] == 'T' && blob[2] == '1' && blob[3] == 1);
    CHECK(acid_wt_export(&wt_, blob, ACID_WT_BLOB - 1) == 0);

    acid_wt_t b;
    acid_wt_init(&b);
    CHECK(acid_wt_import(&b, blob, sizeof blob));
    CHECK(memcmp(b.pt, wt_.pt, sizeof wt_.pt) == 0);
    blob[0] = 'X';
    CHECK(!acid_wt_import(&b, blob, sizeof blob));

    // Сборка 16 интегрированных таблиц (4224 байта).
    acid_wt_osc_build(&wt_, tables_);
    const int16_t *w = (const int16_t *)tables_;
    for (int k = 0; k < ACID_WT_CELLS; k++) {
        const int16_t *t = w + (size_t)k * (ACID_WT_POINTS + 4);
        int peak = 0;
        for (int i = 0; i < ACID_WT_POINTS; i++) {
            int a = t[i] < 0 ? -t[i] : t[i];
            peak = a > peak ? a : peak;
        }
        CHECK(peak >= 1000);
        for (int i = 0; i < 4; i++) {
            CHECK(t[ACID_WT_POINTS + i] == t[i]); // стражи для Hermite
        }
    }
}

TEST(test_draw_osc_2d_morph_and_fold)
{
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_); // углы: SIN, TRI, SAW, SQR
    acid_plaits_set_draw_data(tables_);

    acid_plaits_t *p = acid_plaits_create();
    acid_plaits_init(p);
    // Угол (0,0) = SIN, FOLD = 0.
    acid_plaits_params_t pp = {
        .model = ACID_PLAITS_MODELS, .note = 45.0f, .harmonics = 0.0f, .timbre = 0.0f, .morph = 0.0f,
        .decay = 0.5f, .lpg_colour = 0.5f, .level = 1.0f, .trigger = 1,
    };
    plaits_render_(p, &pp, buf_, 48000);
    CHECK(finite_(buf_, 48000));
    CHECK(rms_(buf_ + 4800, 48000 - 4800) > 0.01f);
    double hz = hz_(buf_ + 4800, 48000 - 4800);
    double want = 440.0 * pow(2.0, (45.0 - 69.0) / 12.0);
    double cents = 1200.0 * log2(hz / want);
    if (!(fabs(cents) < 5.0)) {
        printf("    DRAW %.2f Гц, ждали %.2f (%+.1f центов)\n", hz, want, cents);
    }
    CHECK(fabs(cents) < 5.0);

    // Сравним углы (0,0) и (1,1) (SIN vs SQR) — разный выход.
    memcpy(buf_a_, buf_ + 12000, sizeof buf_a_);
    pp.timbre = 1.0f;
    pp.morph = 1.0f;
    plaits_render_(p, &pp, buf_, 36000);
    CHECK(finite_(buf_, 36000));
    CHECK(rms_(buf_ + 12000, 24000) > 0.01f);
    double diff = 0.0;
    for (int i = 0; i < 24000; i++) {
        double d = buf_a_[i] - buf_[12000 + i];
        diff += d * d;
    }
    CHECK(sqrt(diff / 24000.0) > 0.05);

    // Центр (0.5, 0.5) — конечный и звучит.
    pp.timbre = 0.5f;
    pp.morph = 0.5f;
    plaits_render_(p, &pp, buf_, 24000);
    CHECK(finite_(buf_, 24000));
    CHECK(rms_(buf_ + 4800, 24000 - 4800) > 0.01f);

    // Настоящий wavefolder: на чистом синусе (0,0) при FOLD=1 число переходов через ноль вырастает.
    pp.timbre = 0.0f;
    pp.morph = 0.0f;
    pp.harmonics = 0.0f;
    plaits_render_(p, &pp, buf_a_, 24000);
    int zc_clean = zero_crossings_(buf_a_ + 4800, 24000 - 4800);

    pp.harmonics = 1.0f;
    plaits_render_(p, &pp, buf_b_, 24000);
    CHECK(finite_(buf_b_, 24000));
    CHECK(rms_(buf_b_ + 4800, 24000 - 4800) > 0.01f);
    int zc_fold = zero_crossings_(buf_b_ + 4800, 24000 - 4800);
    if (!(zc_fold > zc_clean * 2)) {
        printf("    wavefolder слабо гнёт: zc clean=%d, fold=%d\n", zc_clean, zc_fold);
    }
    CHECK(zc_fold > zc_clean * 2);

    acid_plaits_set_draw_data(NULL);
    acid_plaits_init(p);
}

TEST(test_draw_osc_engine_without_tables_still_plays)
{
    acid_plaits_set_draw_data(NULL);
    acid_plaits_t *p = acid_plaits_create();
    acid_plaits_init(p);
    acid_plaits_params_t pp = {
        .model = ACID_PLAITS_MODELS, .note = 45.0f, .harmonics = 0.0f, .timbre = 0.0f, .morph = 0.0f,
        .decay = 0.5f, .lpg_colour = 0.5f, .level = 1.0f, .trigger = 1,
    };
    plaits_render_(p, &pp, buf_, 24000);
    CHECK(finite_(buf_, 24000));
    CHECK(rms_(buf_ + 4800, 24000 - 4800) > 0.005f);
}

TEST(test_draw_type_in_synth)
{
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_);
    acid_plaits_set_draw_data(tables_);

    acid_synth_t *s = &s_;
    acid_synth_init(s, SR);
    acid_synth_set_knob(s, SYN1, 1, ACID_TYPE_DRAW);
    CHECK(acid_synth_knob(s, SYN1, 1) == ACID_TYPE_DRAW);

    acid_midi_event_t on = {ACID_MIDI_NOTE_ON, 4, 45, 100};
    acid_synth_midi(s, &on);
    for (int i = 0; i < 4; i++) {
        acid_synth_render_lr(s, buf_ + i * 9600, buf_ + 48000 + i * 9600, 9600);
    }
    CHECK(finite_(buf_, 48000));
    CHECK(rms_(buf_, 48000) > 0.002f);
    double hz = hz_(buf_, 48000);
    double want = 440.0 * pow(2.0, (45.0 - 69.0) / 12.0);
    CHECK(fabs(1200.0 * log2(hz / want)) < 5.0);

    acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, ACID_TYPE_DRAW);
    CHECK(acid_synth_knob(s, ACID_PAGE_LAYER1, 1) == ACID_TYPE_DRAW);
    acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, ACID_LAYER_OFF);
    CHECK(acid_synth_knob(s, ACID_PAGE_LAYER1, 1) == ACID_LAYER_OFF);

    acid_plaits_set_draw_data(NULL);
}

TEST(test_blob_v11_layer_off_becomes_off)
{
    static uint8_t blob[ACID_SYNTH_BLOB_V11];
    memset(blob, 0, sizeof blob);
    memcpy(blob, "AS5\x0B", 4);
    uint8_t *b = blob + 4;
    for (int k = 0; k < 2 * ACID_SLOTS; k++) {
        *b++ = (uint8_t)(k == 0 ? 11 : k == 1 ? ACID_TYPE_PETRI : ACID_TYPES_V11);
        b += ACID_TYPES_V11 * ACID_KNOBS;
    }
    b += ACID_TONAL_KNOBS + ACID_SAVED_PAGES * ACID_KNOBS + ACID_REVERB_KNOBS + ACID_PITCH_KNOBS;
    *b++ = ACID_ROUTE_LAYER_S1;
    *b++ = ACID_ROUTE_LAYER_S2;
    CHECK((size_t)(b - blob) == ACID_SYNTH_BLOB_V11);

    acid_synth_t *s = &s_;
    acid_synth_init(s, SR);
    CHECK(acid_synth_import(s, blob, sizeof blob) == 1);
    CHECK(acid_synth_knob(s, SYN1, 1) == 11);
    CHECK(acid_synth_knob(s, SYN1 + 1, 1) == ACID_TYPE_PETRI);
    CHECK(acid_synth_knob(s, ACID_PAGE_LAYER1, 1) == ACID_LAYER_OFF);
    CHECK(acid_synth_knob(s, ACID_PAGE_LAYER1 + 1, 1) == ACID_LAYER_OFF);
}

TEST(test_blob_roundtrip_keeps_draw)
{
    static uint8_t blob[ACID_SYNTH_BLOB];
    acid_synth_t *a = &sa_, *b = &sb_;
    acid_synth_init(a, SR);
    acid_synth_set_knob(a, SYN1 + 1, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(a, ACID_PAGE_LAYER1, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(a, SYN1 + 1, 4, 90);
    CHECK(acid_synth_export(a, blob, sizeof blob) == ACID_SYNTH_BLOB);

    acid_synth_init(b, SR);
    CHECK(acid_synth_import(b, blob, sizeof blob) == 1);
    CHECK(acid_synth_knob(b, SYN1 + 1, 1) == ACID_TYPE_DRAW);
    CHECK(acid_synth_knob(b, ACID_PAGE_LAYER1, 1) == ACID_TYPE_DRAW);
    CHECK(acid_synth_knob(b, SYN1 + 1, 4) == 90);
}

static float max_diff_lr_(const float *l, const float *r, int n, float pl, float pr)
{
    float md = 0.0f;
    for (int i = 0; i < n; i++) {
        float dl = fabsf(l[i] - pl);
        float dr = fabsf(r[i] - pr);
        if (dl > md) md = dl;
        if (dr > md) md = dr;
        pl = l[i];
        pr = r[i];
    }
    return md;
}

static void setup_draw_drone_(int slot_page, int held_mode)
{
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_);
    acid_plaits_set_draw_data(tables_);
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, slot_page, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(&s_, 0, slot_page == SYN1 ? 4 : 3, 0); // глушим второй голос
    acid_synth_set_knob(&s_, 9, 5, held_mode);
    acid_synth_render_lr(&s_, buf_, buf_ + 48000, 960);
    acid_synth_set_drone(&s_, 1);
    for (int i = 0; i < 4; i++) {
        acid_synth_render_lr(&s_, buf_a_, buf_b_, 4800);
    }
}

static void check_knob_no_click_(const char *label, int slot_page, int held_mode, int page, int enc, int v0, int v1,
                                 int drag, float margin)
{
    float l[4800], r[4800];
    setup_draw_drone_(slot_page, held_mode);
    if (v0 >= 0) {
        acid_synth_set_knob(&s_, page, enc, v0);
        for (int i = 0; i < 2; i++) acid_synth_render_lr(&s_, l, r, 4800);
    }
    acid_synth_render_lr(&s_, l, r, 2400);
    float before = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);

    float worst = 0.0f;
    if (!drag) {
        for (int trial = 0; trial < 16; trial++) {
            setup_draw_drone_(slot_page, held_mode);
            if (v0 >= 0) {
                acid_synth_set_knob(&s_, page, enc, v0);
                for (int i = 0; i < 2; i++) acid_synth_render_lr(&s_, l, r, 4800);
            }
            for (int t = 0; t <= trial; t++) {
                acid_synth_render_lr(&s_, l, r, 48);
            }
            float pl = l[47], pr = r[47];
            acid_synth_set_knob(&s_, page, enc, v1);
            for (int c = 0; c < 60; c++) {
                acid_synth_render_lr(&s_, l, r, 32);
                float md = max_diff_lr_(l, r, 32, pl, pr);
                if (md > worst) worst = md;
                pl = l[31];
                pr = r[31];
            }
        }
    } else {
        setup_draw_drone_(slot_page, held_mode);
        if (v0 >= 0) {
            acid_synth_set_knob(&s_, page, enc, v0);
            for (int i = 0; i < 2; i++) acid_synth_render_lr(&s_, l, r, 4800);
        }
        acid_synth_render_lr(&s_, l, r, 32);
        float pl = l[31], pr = r[31];
        int cur = v0;
        int dir = v1 > v0 ? 8 : -8;
        while ((dir > 0 && cur < v1) || (dir < 0 && cur > v1)) {
            cur += dir;
            if ((dir > 0 && cur > v1) || (dir < 0 && cur < v1)) cur = v1;
            acid_synth_set_knob(&s_, page, enc, cur);
            for (int c = 0; c < 15; c++) {
                acid_synth_render_lr(&s_, l, r, 32);
                float md = max_diff_lr_(l, r, 32, pl, pr);
                if (md > worst) worst = md;
                pl = l[31];
                pr = r[31];
            }
        }
    }
    for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 4800);
    acid_synth_render_lr(&s_, l, r, 2400);
    float after = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);
    float ref = before > after ? before : after;
    float limit = ref * 1.5f + margin;
    if (!(worst < limit)) {
        printf("    %s: worst=%.5f >= limit=%.5f (before=%.5f after=%.5f)\n", label, worst, limit, before, after);
    }
    CHECK(worst < limit);
}

TEST(test_draw_osc_morph_fold_pitch_no_click)
{
    check_knob_no_click_("WAVE X jump 0->127",   SYN1, 1, SYN1, 3, 0, 127, 0, 0.006f);
    check_knob_no_click_("WAVE X drag 0->127",   SYN1, 1, SYN1, 3, 0, 127, 1, 0.006f);
    check_knob_no_click_("WAVE Y jump 0->127",   SYN1, 1, SYN1, 4, 0, 127, 0, 0.006f);
    check_knob_no_click_("FOLD jump 0->127",     SYN1, 1, SYN1, 2, 0, 127, 0, 0.006f);
    check_knob_no_click_("FOLD drag 0->127",     SYN1, 1, SYN1, 2, 0, 127, 1, 0.006f);
    check_knob_no_click_("TRANS jump 76->52",    SYN1, 2, SYN1, 8, 76, 52, 0, 0.006f);
    acid_plaits_set_draw_data(NULL);
}

TEST(test_draw_wt_edit_no_click)
{
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_);
    const int16_t *w = (const int16_t *)tables_;
    for (int c = 0; c < ACID_WT_CELLS; c++) {
        const int16_t *t = w + (size_t)c * (ACID_WT_POINTS + 4);
        long sum = 0;
        for (int i = 0; i < ACID_WT_POINTS; i++) {
            sum += t[i];
        }
        long mean = sum / ACID_WT_POINTS;
        if (!(labs(mean) < 200)) {
            printf("    cell %d mean=%ld not zero-centered\n", c, mean);
        }
        CHECK(labs(mean) < 200);
    }

    static _Alignas(4) uint8_t cell_tables[ACID_WT_OSC_SIZE];
    memset(cell_tables, 0xAA, sizeof cell_tables);
    for (int c = 0; c < ACID_WT_CELLS; c++) {
        acid_wt_osc_build_cell(&wt_, c, cell_tables);
    }
    CHECK(memcmp(cell_tables, tables_, sizeof tables_) == 0);

    float l[4800], r[4800];
    uint8_t inv[ACID_WT_POINTS], sqr[ACID_WT_POINTS];
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        inv[i] = (uint8_t)(255 - wt_.pt[0][i]);
        sqr[i] = (uint8_t)(i < 64 ? 240 : 16);
    }

    // Инверсия SIN (0,0) и смена SIN->SQR на лету
    for (int kind = 0; kind < 2; kind++) {
        const uint8_t *dst = kind == 0 ? inv : sqr;
        setup_draw_drone_(SYN1, 1);
        acid_synth_render_lr(&s_, l, r, 2400);
        float before = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);
        float worst = 0.0f;
        for (int trial = 0; trial < 8; trial++) {
            setup_draw_drone_(SYN1, 1);
            for (int t = 0; t <= trial; t++) {
                acid_synth_render_lr(&s_, l, r, 32);
            }
            float pl = l[31], pr = r[31];
            acid_wt_set(&wt_, 0, dst);
            acid_wt_osc_build(&wt_, tables_);
            acid_plaits_reload_user_data(s_.voice[0].plaits);
            for (int c = 0; c < 20; c++) {
                acid_synth_render_lr(&s_, l, r, 32);
                float md = max_diff_lr_(l, r, 32, pl, pr);
                if (md > worst) worst = md;
                pl = l[31];
                pr = r[31];
            }
        }
        for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 4800);
        acid_synth_render_lr(&s_, l, r, 2400);
        float after = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);
        float ref = before > after ? before : after;
        float limit = ref * 1.5f + 0.008f;
        if (!(worst < limit)) {
            printf("    wt edit %s: worst=%.5f >= limit=%.5f (before=%.5f after=%.5f)\n",
                   kind == 0 ? "invert" : "sqr", worst, limit, before, after);
        }
        CHECK(worst < limit);
    }
    acid_plaits_set_draw_data(NULL);
}

TEST(test_draw_perf_volume_and_mix_no_click)
{
    float l[4800], r[4800];
    check_knob_no_click_("PERF V1 jump 85->0",     SYN1, 1, 0, 3, 85, 0,   0, 0.006f);
    // Проверим, что при V1=0 после затухания сглаживания на выходе тишина
    setup_draw_drone_(SYN1, 1);
    acid_synth_set_knob(&s_, 0, 3, 0);
    acid_synth_render_lr(&s_, l, r, 4800);
    acid_synth_render_lr(&s_, l, r, 4800);
    CHECK(rms_(l, 4800) < 1e-5f);

    check_knob_no_click_("PERF V1 jump 0->127",    SYN1, 1, 0, 3, 0, 127,  0, 0.006f);
    check_knob_no_click_("PERF V1 drag 85->0",     SYN1, 1, 0, 3, 85, 0,   1, 0.006f);
    check_knob_no_click_("PERF V2 jump 85->0",     SYN1 + 1, 1, 0, 4, 85, 0, 0, 0.006f);
    check_knob_no_click_("PERF MASTER jump 127->0",SYN1, 1, 0, 1, 127, 0,  0, 0.006f);
    check_knob_no_click_("PERF MASTER jump 0->127",SYN1, 1, 0, 1, 0, 127,  0, 0.006f);
    check_knob_no_click_("PERF MASTER drag 127->0",SYN1, 1, 0, 1, 127, 0,  1, 0.006f);
    check_knob_no_click_("MIX DRIVE jump 54->127", SYN1, 1, 0, 2, 54, 127, 0, 0.006f);
    check_knob_no_click_("MIX PAN V1 64->0",       SYN1, 1, 0, 13, 64, 0,  0, 0.006f);
    check_knob_no_click_("MIX PAN V1 0->127",      SYN1, 1, 0, 13, 0, 127, 0, 0.006f);
    check_knob_no_click_("SLOT DRIVE 0->1",        SYN1, 1, SYN1, 13, 0, 1,   0, 0.006f);
    check_knob_no_click_("SLOT DRIVE 1->0",        SYN1, 1, SYN1, 13, 1, 0,   0, 0.006f);
    check_knob_no_click_("SLOT DRIVE 1->127",      SYN1, 1, SYN1, 13, 1, 127, 0, 0.006f);

    // LAYER GAIN (FX enc 12, индекс 12) с активным слоем 0 типа DRAW
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_);
    acid_plaits_set_draw_data(tables_);
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, SYN1, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(&s_, ACID_PAGE_LAYER1, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(&s_, 0, 4, 0);
    acid_synth_render_lr(&s_, l, r, 960);
    acid_synth_set_drone(&s_, 1);
    for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 4800);
    acid_synth_render_lr(&s_, l, r, 2400);
    float before = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);
    float worst = 0.0f;
    for (int trial = 0; trial < 8; trial++) {
        acid_synth_init(&s_, SR);
        acid_synth_set_knob(&s_, SYN1, 1, ACID_TYPE_DRAW);
        acid_synth_set_knob(&s_, ACID_PAGE_LAYER1, 1, ACID_TYPE_DRAW);
        acid_synth_set_knob(&s_, 0, 4, 0);
        acid_synth_render_lr(&s_, l, r, 960);
        acid_synth_set_drone(&s_, 1);
        for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 4800);
        for (int t = 0; t <= trial; t++) acid_synth_render_lr(&s_, l, r, 32);
        float pl = l[31], pr = r[31];
        acid_synth_set_knob(&s_, 8, 12, 0);
        for (int c = 0; c < 60; c++) {
            acid_synth_render_lr(&s_, l, r, 32);
            float md = max_diff_lr_(l, r, 32, pl, pr);
            if (md > worst) worst = md;
            pl = l[31];
            pr = r[31];
        }
    }
    for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 4800);
    acid_synth_render_lr(&s_, l, r, 2400);
    float after = max_diff_lr_(l + 1, r + 1, 2399, l[0], r[0]);
    float ref = before > after ? before : after;
    float limit = ref * 1.5f + 0.006f;
    if (!(worst < limit)) {
        printf("    LAYER GAIN 100->0: worst=%.5f >= limit=%.5f (before=%.5f after=%.5f)\n",
               worst, limit, before, after);
    }
    CHECK(worst < limit);

    acid_plaits_set_draw_data(NULL);
}

int main(void)
{
    RUN(test_wt_blob_and_tables);
    RUN(test_draw_osc_2d_morph_and_fold);
    RUN(test_draw_osc_engine_without_tables_still_plays);
    RUN(test_draw_type_in_synth);
    RUN(test_blob_v11_layer_off_becomes_off);
    RUN(test_blob_roundtrip_keeps_draw);
    RUN(test_draw_osc_morph_fold_pitch_no_click);
    RUN(test_draw_wt_edit_no_click);
    RUN(test_draw_perf_volume_and_mix_no_click);
    TEST_MAIN_END();
}
