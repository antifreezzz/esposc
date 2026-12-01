// 2D-вейвтейбл DRAW (тип 26): хранилище acid_wt, 16 интегрированных волн 4x4, движок Plaits 24
// (билинейный морфинг X/Y + реальный wavefolder), тип в синте и чтение старых blob.
#include <math.h>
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

int main(void)
{
    RUN(test_wt_blob_and_tables);
    RUN(test_draw_osc_2d_morph_and_fold);
    RUN(test_draw_osc_engine_without_tables_still_plays);
    RUN(test_draw_type_in_synth);
    RUN(test_blob_v11_layer_off_becomes_off);
    RUN(test_blob_roundtrip_keeps_draw);
    TEST_MAIN_END();
}
