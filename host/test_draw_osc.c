// 2D-вейвтейбл DRAW (тип 26): хранилище acid_wt, 16 интегрированных волн 4x4, нативный C-движок
// (билинейный морфинг X/Y + реальный wavefolder), тип в синте на всех 4 голосах, 24 кГц и чтение blob.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acid.h"
#include "acid_wt.h"
#include "acid_wt_engine.h"
#include "test.h"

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

// Амплитуда частоты по Гёрцелю.
static double goertzel_amp_(const float *x, int n, double hz)
{
    double w = 2.0 * 3.14159265358979323846 * hz / (double)SR;
    double c = 2.0 * cos(w), s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; i++) {
        double s0 = (double)x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    double p = s1 * s1 + s2 * s2 - c * s1 * s2;
    return p > 0.0 ? 2.0 * sqrt(p) / (double)n : 0.0;
}

static void reset_wt_tables_(void)
{
    acid_wt_init(&wt_);
    acid_wt_osc_build(&wt_, tables_);
    acid_wt_engine_set_tables(tables_);
}

static void native_render_(acid_wt_engine_t *e, float note, float sr, float timbre, float morph, float harmonics,
                           float *out, int n)
{
    float hz = 440.0f * powf(2.0f, (note - 69.0f) / 12.0f);
    acid_wt_engine_render_hz(e, hz, sr, timbre, morph, harmonics, out, n);
}

static void synth_settle_(acid_synth_t *s)
{
    static float l[1024], r[1024];
    for (int i = 0; i < 6; i++) {
        acid_synth_render_lr(s, l, r, 1024);
    }
}

static void render_layer_chunks_(acid_synth_t *s, int k, float *out, int n)
{
    for (int off = 0; off < n; off += 64) {
        int m = n - off < 64 ? n - off : 64;
        acid_synth_flush_switches(s);
        acid_synth_render_layer(s, k, out + off, (size_t)m);
    }
}

static void settle_layer_(acid_synth_t *s, int k)
{
    static float tmp[64];
    for (int i = 0; i < 200; i++) {
        acid_synth_flush_switches(s);
        acid_synth_render_layer(s, k, tmp, 64);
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
    reset_wt_tables_(); // углы: SIN, TRI, SAW, SQR
    acid_wt_engine_t e;
    acid_wt_engine_init(&e);
    // Угол (0,0) = SIN, FOLD = 0.
    native_render_(&e, 45.0f, SR, 0.0f, 0.0f, 0.0f, buf_, 48000);
    CHECK(finite_(buf_, 48000));
    CHECK(rms_(buf_ + 4800, 48000 - 4800) > 0.01f);
    double hz = hz_(buf_ + 4800, 48000 - 4800);
    double want = 440.0 * pow(2.0, (45.0 - 69.0) / 12.0);
    double cents = 1200.0 * log2(hz / want);
    if (!(fabs(cents) < 5.0)) {
        printf("    DRAW %.2f Гц, ждали %.2f (%+.1f центов)\n", hz, want, cents);
    }
    CHECK(fabs(cents) < 5.0);
    memcpy(buf_a_, buf_ + 12000, sizeof buf_a_);

    // Угол (1,1) (между SIN и TRI/SQR) - звук другой.
    acid_wt_engine_init(&e);
    native_render_(&e, 45.0f, SR, 1.0f, 1.0f, 0.0f, buf_, 24000);
    CHECK(finite_(buf_, 24000));
    CHECK(rms_(buf_ + 4800, 24000 - 4800) > 0.01f);
    double diff = 0.0;
    for (int i = 0; i < 24000; i++) {
        double d = buf_a_[i] - buf_[i];
        diff += d * d;
    }
    CHECK(sqrt(diff / 24000.0) > 0.05);

    // Центр (0.5, 0.5) - конечный и звучит.
    acid_wt_engine_init(&e);
    native_render_(&e, 45.0f, SR, 0.5f, 0.5f, 0.0f, buf_, 24000);
    CHECK(finite_(buf_, 24000));
    CHECK(rms_(buf_ + 4800, 24000 - 4800) > 0.01f);

    // Настоящий wavefolder: на чистом синусе (0,0) при FOLD=1 число переходов через ноль вырастает.
    acid_wt_engine_init(&e);
    native_render_(&e, 45.0f, SR, 0.0f, 0.0f, 0.0f, buf_a_, 24000);
    int zc_clean = zero_crossings_(buf_a_ + 4800, 24000 - 4800);
    acid_wt_engine_init(&e);
    native_render_(&e, 45.0f, SR, 0.0f, 0.0f, 1.0f, buf_b_, 24000);
    CHECK(finite_(buf_b_, 24000));
    CHECK(rms_(buf_b_ + 4800, 24000 - 4800) > 0.01f);
    int zc_fold = zero_crossings_(buf_b_ + 4800, 24000 - 4800);
    if (!(zc_fold > zc_clean * 2)) {
        printf("    wavefolder слабо гнёт: zc clean=%d, fold=%d\n", zc_clean, zc_fold);
    }
    CHECK(zc_fold > zc_clean * 2);
}

TEST(test_draw_osc_engine_without_tables_still_plays)
{
    acid_wt_engine_set_tables(NULL);
    acid_wt_engine_t e;
    acid_wt_engine_init(&e);
    native_render_(&e, 45.0f, SR, 0.0f, 0.0f, 0.0f, buf_, 24000);
    CHECK(finite_(buf_, 24000));
    CHECK(rms_(buf_ + 4800, 24000 - 4800) > 0.005f);
}

TEST(test_draw_type_in_synth)
{
    reset_wt_tables_();
    acid_synth_t *s = &s_;
    acid_synth_init(s, SR);
    acid_synth_set_knob(s, SYN1, 1, ACID_TYPE_DRAW);
    CHECK(acid_synth_knob(s, SYN1, 1) == ACID_TYPE_DRAW);
    synth_settle_(s);
    CHECK(s->voice[0].type == ACID_TYPE_DRAW);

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
    acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, ACID_TYPE_OFF);
    CHECK(acid_synth_knob(s, ACID_PAGE_LAYER1, 1) == ACID_TYPE_OFF);
}

TEST(test_blob_old_versions_rejected)
{
    static acid_synth_t *s = &s_;
    acid_synth_init(s, SR);
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(s, blob, sizeof blob) == ACID_SYNTH_BLOB);
    CHECK(blob[3] == 13);
    for (int ver = 1; ver <= 12; ver++) {
        blob[3] = (uint8_t)ver;
        CHECK(acid_synth_import(s, blob, sizeof blob) == 0); // прежние AS5 v1..v12 отвергаются
    }
    blob[3] = 13;
    CHECK(acid_synth_import(s, blob, sizeof blob) == 1);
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
    reset_wt_tables_();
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
    acid_wt_engine_set_tables(NULL);
}

TEST(test_draw_wt_edit_no_click)
{
    reset_wt_tables_();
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
            acid_wt_engine_set_tables(tables_);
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
    acid_wt_engine_set_tables(NULL);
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
    reset_wt_tables_();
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
    acid_wt_engine_set_tables(NULL);
}

// Нативный DRAW звучит на всех четырёх голосах V1..V4.
TEST(test_draw_all_four_voices)
{
    reset_wt_tables_();
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_synth_init(&s_, SR);
        for (int j = 0; j < ACID_VOICES; j++) {
            int pj = j < 2 ? SYN1 + j : ACID_PAGE_LAYER1 + (j - 2);
            acid_synth_set_knob(&s_, pj, 1, j == k ? ACID_TYPE_DRAW : ACID_TYPE_OFF);
            acid_synth_set_route(&s_, j, ACID_ROUTE_OWN, j);
        }
        synth_settle_(&s_);
        CHECK(s_.voice[k].type == ACID_TYPE_DRAW);
        acid_midi_event_t on = {ACID_MIDI_NOTE_ON, (uint8_t)(4 + k), (uint8_t)(45 + k), 100};
        acid_synth_midi(&s_, &on);
        for (int i = 0; i < 4; i++) {
            acid_synth_render_lr(&s_, buf_ + i * 12000, buf_ + 48000 + i * 12000, 12000);
        }
        CHECK(finite_(buf_, 48000));
        float r = rms_(buf_, 48000);
        if (!(r > 0.002f)) {
            printf("    DRAW voice %d rms %f\n", k, r);
        }
        CHECK(r > 0.002f);
    }
}

// Точность высоты через Гёрцель на полной (48 кГц) и половинной (24 кГц) частоте слоя.
TEST(test_draw_pitch_goertzel_full_and_half)
{
    // Полная частота: V1, нота A3 = 220 Гц.
    reset_wt_tables_();
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, SYN1, 1, ACID_TYPE_DRAW);
    synth_settle_(&s_);
    acid_midi_event_t on = {ACID_MIDI_NOTE_ON, 4, 57, 110};
    acid_synth_midi(&s_, &on);
    for (int i = 0; i < 3; i++) acid_synth_render(&s_, buf_, 2048); // прогрев
    acid_synth_render(&s_, buf_a_, 16384);
    CHECK(finite_(buf_a_, 16384));
    double a220 = goertzel_amp_(buf_a_, 16384, 220.0);
    double a110 = goertzel_amp_(buf_a_, 16384, 110.0);
    double a440 = goertzel_amp_(buf_a_, 16384, 440.0);
    if (!(a220 > 0.01 && a110 < a220 * 0.25 && a440 < a220 * 0.25)) {
        printf("    DRAW full Goertzel: 110=%.4f 220=%.4f 440=%.4f\n", a110, a220, a440);
    }
    CHECK(a220 > 0.01);
    CHECK(a110 < a220 * 0.25);
    CHECK(a440 < a220 * 0.25);

    // Половинная частота слоя V3 (tight=2): та же нота A3, высота не уезжает на октаву.
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, ACID_PAGE_LAYER1, 1, ACID_TYPE_DRAW);
    for (int j = 0; j < ACID_VOICES; j++) {
        int pj = j < 2 ? SYN1 + j : ACID_PAGE_LAYER1 + (j - 2);
        if (j != 2 && acid_synth_knob(&s_, pj, 1) != ACID_TYPE_DRAW) {
            acid_synth_set_knob(&s_, pj, 1, ACID_TYPE_OFF);
        }
        acid_synth_set_route(&s_, j, j == 2 ? ACID_ROUTE_OWN : ACID_ROUTE_OWN, j);
    }
    s_.tight = 2; // защита: слои считаются на 24 кГц
    settle_layer_(&s_, 0);
    CHECK(s_.voice[2].type == ACID_TYPE_DRAW);
    CHECK(s_.voice[2].half);
    acid_midi_event_t on3 = {ACID_MIDI_NOTE_ON, 6, 57, 110};
    acid_synth_midi(&s_, &on3);
    render_layer_chunks_(&s_, 0, buf_, 4800);
    render_layer_chunks_(&s_, 0, buf_a_, 16384);
    CHECK(finite_(buf_a_, 16384));
    double h220 = goertzel_amp_(buf_a_, 16384, 220.0);
    double h110 = goertzel_amp_(buf_a_, 16384, 110.0);
    double h440 = goertzel_amp_(buf_a_, 16384, 440.0);
    if (!(h220 > 0.005 && h110 < h220 * 0.25 && h440 < h220 * 0.25)) {
        printf("    DRAW half Goertzel: 110=%.4f 220=%.4f 440=%.4f\n", h110, h220, h440);
    }
    CHECK(h220 > 0.005);
    CHECK(h110 < h220 * 0.25);
    CHECK(h440 < h220 * 0.25);
}

// Отклик на X/Y морфинг, правку ячейки таблицы, ручку фильтра LPG и транспозицию.
TEST(test_draw_knobs_morph_table_filter_trans)
{
    reset_wt_tables_();
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, SYN1, 1, ACID_TYPE_DRAW);
    synth_settle_(&s_);
    acid_midi_event_t on = {ACID_MIDI_NOTE_ON, 4, 45, 110};
    acid_synth_midi(&s_, &on);
    acid_synth_render(&s_, buf_a_, 8192); // базовый тембр X=0 Y=0

    // X и Y морфинг меняет форму.
    acid_synth_set_knob(&s_, SYN1, 3, 127); // WAVE X
    acid_synth_set_knob(&s_, SYN1, 4, 127); // WAVE Y
    acid_synth_render(&s_, buf_b_, 8192);
    double diff_xy = 0.0;
    for (int i = 0; i < 8192; i++) {
        double d = buf_a_[i] - buf_b_[i];
        diff_xy += d * d;
    }
    CHECK(sqrt(diff_xy / 8192.0) > 0.01);

    // Правка ячейки (0,0) и новая таблица слышна в синте.
    uint8_t custom[ACID_WT_POINTS];
    for (int i = 0; i < ACID_WT_POINTS; i++) {
        custom[i] = (uint8_t)(i < 64 ? 240 : 16);
    }
    acid_wt_set(&wt_, 0, custom);
    acid_wt_osc_build_cell(&wt_, 0, tables_);
    acid_wt_engine_set_tables(tables_);
    acid_synth_render(&s_, buf_a_, 8192);
    double diff_wt = 0.0;
    for (int i = 0; i < 8192; i++) {
        double d = buf_a_[i] - buf_b_[i];
        diff_wt += d * d;
    }
    CHECK(sqrt(diff_wt / 8192.0) > 0.01);

    // Ручка LPG (фильтр SVF): закрытие слышно, полный край - байпас без работы.
    acid_synth_set_knob(&s_, SYN1, 6, 127); // LPG открыт -> байпас
    acid_synth_render(&s_, buf_a_, 4096);
    CHECK(s_.voice[0].wvf.mode == ACID_VFILT_BYPASS);
    acid_synth_set_knob(&s_, SYN1, 6, 0); // LPG закрыт -> SVF LP
    acid_synth_render(&s_, buf_b_, 4096);
    CHECK(s_.voice[0].wvf.mode == ACID_VFILT_SVF_LP);
    double diff_lp = 0.0;
    for (int i = 0; i < 4096; i++) {
        double d = buf_a_[i] - buf_b_[i];
        diff_lp += d * d;
    }
    CHECK(sqrt(diff_lp / 4096.0) > 0.01);
    acid_synth_set_knob(&s_, SYN1, 6, 64); // вернуть умолчание

    // TRANS: та же нота после смены транспозиции звучит на октаву выше.
    acid_midi_event_t off = {ACID_MIDI_NOTE_OFF, 4, 45, 0};
    acid_synth_midi(&s_, &off);
    synth_settle_(&s_);
    acid_synth_set_knob(&s_, SYN1, 8, 76); // +12 полутонов
    acid_synth_midi(&s_, &on);
    for (int i = 0; i < 3; i++) acid_synth_render(&s_, buf_, 2048);
    acid_synth_render(&s_, buf_a_, 16384);
    double t220 = goertzel_amp_(buf_a_, 16384, 220.0);
    double t110 = goertzel_amp_(buf_a_, 16384, 110.0);
    if (!(t220 > 0.01 && t110 < t220 * 0.25)) {
        printf("    DRAW TRANS Goertzel: 110=%.4f 220=%.4f\n", t110, t220);
    }
    CHECK(t220 > 0.01);
    CHECK(t110 < t220 * 0.25);
    acid_wt_engine_set_tables(NULL);
}

// Тройное правило сна для DRAW: движок замолкает, SVF затихает, перегруз досчитывает 0 до ACID_DRIVE_SLEEP.
TEST(test_draw_sleep_triple_rule)
{
    reset_wt_tables_();
    static float l[1024], r[1024];
    acid_synth_init(&s_, SR);
    acid_synth_set_knob(&s_, SYN1, 1, ACID_TYPE_DRAW);
    acid_synth_set_knob(&s_, SYN1, 13, 127); // DRIVE
    acid_synth_set_knob(&s_, SYN1, 15, 127); // HOWL
    synth_settle_(&s_);
    acid_midi_event_t on = {ACID_MIDI_NOTE_ON, 4, 45, 120};
    acid_synth_midi(&s_, &on);
    for (int i = 0; i < 4; i++) acid_synth_render_lr(&s_, l, r, 1024);
    CHECK(rms_(l, 1024) > 0.002f);

    acid_midi_event_t off = {ACID_MIDI_NOTE_OFF, 4, 45, 0};
    acid_synth_midi(&s_, &off);
    acid_voice_t *v = &s_.voice[0];
    int slept = 0;
    for (int i = 0; i < 400; i++) { // до 8.5 с: движок, SVF и петля воя успевают уснуть
        acid_synth_render_lr(&s_, l, r, 1024);
        if (v->drv.quiet == ACID_DRIVE_SLEEP && acid_vfilt_quiet(&v->wvf, 1e-4f) && v->wvf.amp.value == 0.0f) {
            slept = 1;
            break;
        }
    }
    CHECK(slept);
    CHECK(v->drv.quiet == ACID_DRIVE_SLEEP);
    CHECK(v->wvf.amp.value == 0.0f);
    acid_synth_render_lr(&s_, l, r, 1024);
    CHECK(rms_(l, 1024) == 0.0f);
    acid_wt_engine_set_tables(NULL);
}

int main(void)
{
    RUN(test_wt_blob_and_tables);
    RUN(test_draw_osc_2d_morph_and_fold);
    RUN(test_draw_osc_engine_without_tables_still_plays);
    RUN(test_draw_type_in_synth);
    RUN(test_blob_old_versions_rejected);
    RUN(test_blob_roundtrip_keeps_draw);
    RUN(test_draw_osc_morph_fold_pitch_no_click);
    RUN(test_draw_wt_edit_no_click);
    RUN(test_draw_perf_volume_and_mix_no_click);
    RUN(test_draw_all_four_voices);
    RUN(test_draw_pitch_goertzel_full_and_half);
    RUN(test_draw_knobs_morph_table_filter_trans);
    RUN(test_draw_sleep_triple_rule);
    TEST_MAIN_END();
}
