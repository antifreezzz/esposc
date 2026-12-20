// Нативный POLY VA (тип 27): точность высоты (Гёрцель), 6 голосов без клиппинга и NaN,
// voice stealing, сон после отпускания и половинная частота слоя.
#include "acid.h"
#include "acid_poly_va.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define CH 32
#define PAGE_SYNTH1 6
#define PAGE_LAYER1 10
#define BASS 4
#define SEQ2 5

static acid_synth_t s;
static float l[CH], r[CH];

static double goertzel(const float *x, int n, double f)
{
    double w = 2.0 * 3.14159265358979323846 * f / SR;
    double c = 2.0 * cos(w), s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; i++) {
        double s0 = (double)x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    double p = s1 * s1 + s2 * s2 - c * s1 * s2;
    return 2.0 * sqrt(p > 0.0 ? p : 0.0) / (double)n;
}

static void init_va(int page)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
    acid_synth_set_knob(&s, page, 1, ACID_TYPE_POLY_VA);
    acid_synth_set_knob(&s, page, 2, 0);    // E3 WAVE: пила
    acid_synth_set_knob(&s, page, 3, 64);   // E4 PW/DET: без расстройки
    acid_synth_set_knob(&s, page, 4, 127);  // E5 CUTOFF открыт
    acid_synth_set_knob(&s, page, 5, 8);    // E6 RESO низкий
    acid_synth_set_knob(&s, page, 6, 0);    // E7 F ENV без модуляции
    acid_synth_set_knob(&s, page, 9, 0);    // E10 ATK короткая
    acid_synth_set_knob(&s, page, 10, 40);  // E11 DEC
    acid_synth_set_knob(&s, page, 11, 127); // E12 SUS максимум
    acid_synth_set_knob(&s, page, 12, 0);   // E13 REL короткий
}

static void note_on(int ch, int note, int vel)
{
    acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch = (uint8_t)ch, .d1 = (uint8_t)note, .d2 = (uint8_t)vel};
    acid_synth_midi(&s, &e);
}

static void note_off(int ch, int note)
{
    acid_midi_event_t e = {.type = ACID_MIDI_NOTE_OFF, .ch = (uint8_t)ch, .d1 = (uint8_t)note, .d2 = 0};
    acid_synth_midi(&s, &e);
}

static void render_chunks(int chunks)
{
    for (int i = 0; i < chunks; i++) {
        acid_synth_render_lr(&s, l, r, CH);
    }
}

TEST(test_poly_va_pitch_goertzel)
{
    init_va(PAGE_SYNTH1);
    render_chunks(12);
    CHECK(s.voice[0].type == ACID_TYPE_POLY_VA);
    note_on(BASS, 57, 110); // A3 = 220 Гц
    render_chunks(100);
    static float buf[24000];
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double a220 = goertzel(buf, 24000, 220.0);
    double lo = goertzel(buf, 24000, 200.0);
    double hi = goertzel(buf, 24000, 240.0);
    CHECK(a220 > 0.01);
    CHECK(lo < a220 * 0.2);
    CHECK(hi < a220 * 0.2);

    // Транспозиция E9 (+12 полутонов) поднимает ту же ноту на октаву.
    acid_synth_set_knob(&s, PAGE_SYNTH1, 8, 76); // E9 TRANS +12
    note_off(BASS, 57);
    for (int i = 0; i < 500 && acid_poly_va_active(&s.voice[0].poly.va); i++) {
        render_chunks(1);
    }
    note_on(BASS, 57, 110);
    render_chunks(100);
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double b440 = goertzel(buf, 24000, 440.0);
    double blo = goertzel(buf, 24000, 420.0);
    double bhi = goertzel(buf, 24000, 460.0);
    CHECK(b440 > 0.01);
    CHECK(blo < b440 * 0.2);
    CHECK(bhi < b440 * 0.2);
}

TEST(test_poly_va_polyphony_six_and_stealing)
{
    init_va(PAGE_SYNTH1);
    render_chunks(12);
    static const int notes[6] = {48, 50, 52, 53, 55, 57};
    for (int i = 0; i < 6; i++) {
        note_on(BASS, notes[i], 100);
    }
    CHECK(acid_poly_va_voices_active(&s.voice[0].poly.va) == 6);
    int finite = 1;
    double energy = 0.0;
    float peak = 0.0f;
    for (int i = 0; i < 200; i++) {
        acid_synth_render_lr(&s, l, r, CH);
        for (int j = 0; j < CH; j++) {
            finite &= isfinite(l[j]) && isfinite(r[j]);
            energy += (double)l[j] * l[j] + (double)r[j] * r[j];
            float a = fabsf(l[j]) > fabsf(r[j]) ? fabsf(l[j]) : fabsf(r[j]);
            peak = a > peak ? a : peak;
        }
    }
    CHECK(finite);
    CHECK(energy > 0.01);
    CHECK(peak <= 0.51f); // мастер-лимитер держит выход, без клиппинга
    CHECK(acid_poly_va_voices_active(&s.voice[0].poly.va) == 6);

    // Седьмая нота крадёт самый старый голос (первую ноту 48).
    note_on(BASS, 60, 100);
    CHECK(acid_poly_va_voices_active(&s.voice[0].poly.va) == 6);
    int has48 = 0, has60 = 0;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        const acid_poly_va_voice_t *v = &s.voice[0].poly.va.v[k];
        if (v->active && v->note == 48) has48 = 1;
        if (v->active && v->note == 60) has60 = 1;
    }
    CHECK(!has48 && has60);
    for (int i = 0; i < 50; i++) {
        acid_synth_render_lr(&s, l, r, CH);
        for (int j = 0; j < CH; j++) {
            CHECK(isfinite(l[j]) && isfinite(r[j]));
        }
    }
}

TEST(test_poly_va_sleeps_after_release)
{
    init_va(PAGE_SYNTH1);
    render_chunks(12);
    note_on(BASS, 57, 100);
    render_chunks(80);
    CHECK(acid_poly_va_active(&s.voice[0].poly.va));
    note_off(BASS, 57);
    int chunks = 0;
    while (acid_poly_va_active(&s.voice[0].poly.va) && chunks < 500) {
        render_chunks(1);
        chunks++;
    }
    CHECK(!acid_poly_va_active(&s.voice[0].poly.va));
    CHECK(chunks < 500);
    // После полного сна выход точный ноль (голос пропускается без хвоста).
    render_chunks(16);
    int zeros = 1;
    for (int i = 0; i < 16; i++) {
        acid_synth_render_lr(&s, l, r, CH);
        for (int j = 0; j < CH; j++) {
            zeros &= l[j] == 0.0f && r[j] == 0.0f;
        }
    }
    CHECK(zeros);
}

TEST(test_poly_va_half_rate_pitch)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
    acid_synth_set_route(&s, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_knob(&s, PAGE_LAYER1, 1, ACID_TYPE_POLY_VA);
    acid_synth_set_knob(&s, PAGE_LAYER1, 2, 0);    // E3 WAVE пила
    acid_synth_set_knob(&s, PAGE_LAYER1, 4, 127);  // E5 CUTOFF
    acid_synth_set_knob(&s, PAGE_LAYER1, 5, 8);    // E6 RESO
    acid_synth_set_knob(&s, PAGE_LAYER1, 6, 0);    // E7 F ENV
    acid_synth_set_knob(&s, PAGE_LAYER1, 9, 0);    // E10 ATK
    acid_synth_set_knob(&s, PAGE_LAYER1, 10, 40);  // E11 DEC
    acid_synth_set_knob(&s, PAGE_LAYER1, 11, 127); // E12 SUS
    acid_synth_set_knob(&s, PAGE_LAYER1, 12, 40);  // E13 REL
    s.tight = 2; // половинная частота слоя (как Auto-Eco/защита)
    render_chunks(12);
    CHECK(s.voice[2].type == ACID_TYPE_POLY_VA);
    CHECK(s.voice[2].half == 1);
    CHECK_NEAR(s.voice[2].poly.va.sr, 24000.0f, 1.0f);
    acid_midi_event_t on = {.type = ACID_MIDI_NOTE_ON, .ch = 6, .d1 = 57, .d2 = 110};
    acid_synth_midi(&s, &on);
    render_chunks(100);
    static float buf[24000];
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double a220 = goertzel(buf, 24000, 220.0);
    double lo = goertzel(buf, 24000, 200.0);
    double hi = goertzel(buf, 24000, 240.0);
    CHECK(a220 > 0.005);
    CHECK(lo < a220 * 0.25);
    CHECK(hi < a220 * 0.25);
}

TEST(test_poly_va_render_tail_returns_active)
{
    static acid_poly_va_t e;
    acid_poly_va_init(&e, SR);
    acid_poly_va_note_on(&e, 57, 220.0f, 0.8f, 0);
    acid_poly_va_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        if (e.v[k].active && e.v[k].note == 57) {
            v = &e.v[k];
        }
    }
    CHECK(v != NULL);
    if (v) {
        // Голос затухает на втором сэмпле куска: первый ещё звучит и не должен пропасть.
        v->gate = 0;
        v->stage = 3;
        v->amp = 2.5e-5f;
        v->phase1 = 0.25f;
        v->phase2 = 0.25f;
        v->phase3 = 0.0f;
        e.rel_coef = 0.5f;
        static float out[16];
        CHECK(acid_poly_va_render(&e, out, 16) == 1);
        CHECK(!v->active);
        CHECK(out[0] != 0.0f);
        for (int i = 1; i < 16; i++) {
            CHECK(out[i] == 0.0f);
        }
        CHECK(acid_poly_va_render(&e, out, 16) == 0);
    }
}

TEST(test_poly_va_caches_pitch_wave_and_rate)
{
    static acid_poly_va_t e;
    acid_poly_va_init(&e, SR);
    acid_poly_va_set_param(&e, ACID_PVA_PW_DET, 127); // расстройка вверх
    acid_poly_va_note_on(&e, 57, 220.0f, 0.8f, 0);
    acid_poly_va_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
        if (e.v[k].active && e.v[k].note == 57) {
            v = &e.v[k];
        }
    }
    CHECK(v != NULL);
    if (!v) {
        return;
    }
    float inc1 = v->inc1, inc2 = v->inc2;
    CHECK(inc1 > 0.0f && inc2 > inc1);
    CHECK_NEAR(v->idt1 * inc1, 1.0f, 1e-4f);
    CHECK_NEAR(v->idt2 * inc2, 1.0f, 1e-4f);

    // retune пересчитывает inc/idt сразу, без рендера.
    acid_poly_va_retune(&e, 57, 440.0f);
    CHECK_NEAR(v->inc1, inc1 * 2.0f, inc1 * 0.001f);
    CHECK_NEAR(v->idt1 * v->inc1, 1.0f, 1e-4f);

    // set_param меняет расстройку и форму без ожидания рендера.
    float old_inc2 = v->inc2;
    acid_poly_va_set_param(&e, ACID_PVA_PW_DET, 0);
    CHECK(v->inc2 < old_inc2 * 0.98f);
    CHECK_NEAR(v->idt2 * v->inc2, 1.0f, 1e-4f);

    acid_poly_va_set_param(&e, ACID_PVA_WAVE, 20);
    CHECK(v->wave_mode == 0);
    acid_poly_va_set_param(&e, ACID_PVA_WAVE, 120);
    CHECK(v->wave_mode == 2);

    // set_rate пересчитывает приращения активных голосов сразу.
    float before = v->inc1;
    acid_poly_va_set_rate(&e, 24000.0f);
    CHECK_NEAR(v->inc1, before * 2.0f, before * 0.001f);
    CHECK_NEAR(v->idt1 * v->inc1, 1.0f, 1e-4f);
}

TEST(test_poly_va_wave_modes_finite)
{
    static const uint8_t waves[3] = {0, 64, 127};
    for (int w = 0; w < 3; w++) {
        static acid_poly_va_t e;
        acid_poly_va_init(&e, SR);
        acid_poly_va_set_param(&e, ACID_PVA_WAVE, waves[w]);
        acid_poly_va_set_param(&e, ACID_PVA_PW_DET, 40);
        acid_poly_va_set_param(&e, ACID_PVA_CUTOFF, 100);
        acid_poly_va_set_param(&e, ACID_PVA_FENV, 64);
        acid_poly_va_note_on(&e, 57, 220.0f, 0.8f, 1);
        float out[64];
        double energy = 0.0;
        int finite = 1;
        CHECK(acid_poly_va_render(&e, out, 64) == 1);
        for (int i = 0; i < 64; i++) {
            finite &= isfinite(out[i]);
            energy += (double)out[i] * out[i];
        }
        CHECK(finite);
        CHECK(energy > 1e-6);
    }
}

int main(void)
{
    RUN(test_poly_va_pitch_goertzel);
    RUN(test_poly_va_polyphony_six_and_stealing);
    RUN(test_poly_va_sleeps_after_release);
    RUN(test_poly_va_half_rate_pitch);
    RUN(test_poly_va_render_tail_returns_active);
    RUN(test_poly_va_caches_pitch_wave_and_rate);
    RUN(test_poly_va_wave_modes_finite);
    TEST_MAIN_END();
}
