// Нативный POLY EP (тип 28) Rhodes/DX-FM: высота (Гёрцель), 6 голосов, кейтрекинг индекса FM,
// тремоло, сон после отпускания и половинная частота слоя.
#include "acid.h"
#include "acid_poly_ep.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define CH 32
#define PAGE_SYNTH1 6
#define PAGE_LAYER1 10
#define BASS 4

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

static void set_param(acid_synth_t *syn, int page, int enc, int v)
{
    acid_synth_set_knob(syn, page, enc, v);
}

static void init_ep(int page, int trem_d)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
    acid_synth_set_knob(&s, page, 1, ACID_TYPE_POLY_EP);
    set_param(&s, page, 2, 10);    // CHAR: Rhodes
    set_param(&s, page, 3, 64);    // TINE
    set_param(&s, page, 4, 64);    // BARK
    set_param(&s, page, 5, 64);    // BELL
    set_param(&s, page, 6, 127);   // DECAY долгий
    set_param(&s, page, 7, 40);    // REL
    set_param(&s, page, 9, 64);    // TREM R
    set_param(&s, page, 10, trem_d); // TREM D
    set_param(&s, page, 11, 64);   // BRIGHT
    set_param(&s, page, 12, 64);   // DETUNE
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

TEST(test_poly_ep_pitch_goertzel)
{
    init_ep(PAGE_SYNTH1, 0);
    render_chunks(12);
    CHECK(s.voice[0].type == ACID_TYPE_POLY_EP);
    note_on(BASS, 57, 110); // A3 = 220 Гц
    render_chunks(60);
    static float buf[24000];
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double a220 = goertzel(buf, 24000, 220.0);
    double lo = goertzel(buf, 24000, 200.0);
    double hi = goertzel(buf, 24000, 240.0);
    CHECK(a220 > 0.005);
    CHECK(lo < a220 * 0.2);
    CHECK(hi < a220 * 0.2);

    // E9 TRANS = +12 полутонов.
    acid_synth_set_knob(&s, PAGE_SYNTH1, 8, 76);
    note_off(BASS, 57);
    for (int i = 0; i < 500 && acid_poly_ep_active(&s.voice[0].poly.ep); i++) {
        render_chunks(1);
    }
    note_on(BASS, 57, 110);
    render_chunks(60);
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double a440 = goertzel(buf, 24000, 440.0);
    double flo = goertzel(buf, 24000, 420.0);
    double fhi = goertzel(buf, 24000, 460.0);
    CHECK(a440 > 0.005);
    CHECK(flo < a440 * 0.2);
    CHECK(fhi < a440 * 0.2);
}

TEST(test_poly_ep_polyphony_six_and_stealing)
{
    init_ep(PAGE_SYNTH1, 0);
    render_chunks(12);
    static const int notes[6] = {48, 50, 52, 53, 55, 57};
    for (int i = 0; i < 6; i++) {
        note_on(BASS, notes[i], 100);
    }
    CHECK(acid_poly_ep_voices_active(&s.voice[0].poly.ep) == 6);
    int finite = 1;
    double energy = 0.0;
    float peak = 0.0f;
    for (int i = 0; i < 160; i++) {
        acid_synth_render_lr(&s, l, r, CH);
        for (int j = 0; j < CH; j++) {
            finite &= isfinite(l[j]) && isfinite(r[j]);
            energy += (double)l[j] * l[j] + (double)r[j] * r[j];
            float a = fabsf(l[j]) > fabsf(r[j]) ? fabsf(l[j]) : fabsf(r[j]);
            peak = a > peak ? a : peak;
        }
    }
    CHECK(finite);
    CHECK(energy > 0.005);
    CHECK(peak <= 0.51f);
    CHECK(acid_poly_ep_voices_active(&s.voice[0].poly.ep) == 6);

    note_on(BASS, 60, 100); // седьмая нота крадёт самый старый голос (48)
    CHECK(acid_poly_ep_voices_active(&s.voice[0].poly.ep) == 6);
    int has48 = 0, has60 = 0;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        const acid_poly_ep_voice_t *v = &s.voice[0].poly.ep.v[k];
        if (v->active && v->note == 48) has48 = 1;
        if (v->active && v->note == 60) has60 = 1;
    }
    CHECK(!has48 && has60);
}

TEST(test_poly_ep_keytracking)
{
    static acid_poly_ep_t e;
    acid_poly_ep_init(&e, SR);
    acid_poly_ep_set_param(&e, ACID_PEP_CHAR, 100);
    acid_poly_ep_set_param(&e, ACID_PEP_TINE, 110);
    acid_poly_ep_set_param(&e, ACID_PEP_BARK, 80);
    acid_poly_ep_set_param(&e, ACID_PEP_BELL, 64);
    acid_poly_ep_note_on(&e, 48, acid_midi_to_hz(48), 0.9f, 0);
    acid_poly_ep_note_on(&e, 84, acid_midi_to_hz(84), 0.9f, 0);
    const acid_poly_ep_voice_t *lo = NULL, *hi = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        if (e.v[k].active && e.v[k].note == 48) lo = &e.v[k];
        if (e.v[k].active && e.v[k].note == 84) hi = &e.v[k];
    }
    CHECK(lo != NULL && hi != NULL);
    CHECK(lo->fm_index > hi->fm_index * 1.5f); // верхняя нота глуше по индексу FM
    CHECK(lo->keytrack > hi->keytrack);
    CHECK(hi->fm_index > 0.05f); // но не выключен совсем
    static float out[128];
    CHECK(acid_poly_ep_render(&e, out, 128) == 1);
    for (int i = 0; i < 128; i++) {
        CHECK(isfinite(out[i]));
    }
}

static double window_ratio(int chunks)
{
    double min_r = 1e9, max_r = 0.0;
    double e = 0.0;
    int n = 0;
    for (int c = 0; c < chunks; c++) {
        render_chunks(1);
        for (int j = 0; j < CH; j++) {
            e += (double)l[j] * l[j];
            n++;
        }
        if (n >= 512) {
            double r = sqrt(e / (double)n);
            if (r < min_r) min_r = r;
            if (r > max_r) max_r = r;
            e = 0.0;
            n = 0;
        }
    }
    return min_r > 1e-9 ? max_r / min_r : 0.0;
}

TEST(test_poly_ep_tremolo)
{
    init_ep(PAGE_SYNTH1, 127); // быстрый и глубокий тремоло (12 Гц)
    render_chunks(12);
    set_param(&s, PAGE_SYNTH1, 9, 127);  // TREM R = максимум
    set_param(&s, PAGE_SYNTH1, 10, 127); // TREM D = максимум
    set_param(&s, PAGE_SYNTH1, 2, 64);
    note_on(BASS, 57, 120);
    render_chunks(40);
    double on = window_ratio(320); // ~0.21 с на 12 Гц: несколько периодов тремоло
    CHECK(on > 1.3);

    init_ep(PAGE_SYNTH1, 0);
    render_chunks(12);
    set_param(&s, PAGE_SYNTH1, 10, 0);
    note_on(BASS, 57, 120);
    render_chunks(40);
    double off = window_ratio(320);
    CHECK(off > 0.5 && off < 1.25);
}

TEST(test_poly_ep_sleeps_after_release)
{
    init_ep(PAGE_SYNTH1, 0);
    render_chunks(12);
    set_param(&s, PAGE_SYNTH1, 7, 10); // REL короткий
    note_on(BASS, 57, 110);
    render_chunks(80);
    CHECK(acid_poly_ep_active(&s.voice[0].poly.ep));
    note_off(BASS, 57);
    int chunks = 0;
    while (acid_poly_ep_active(&s.voice[0].poly.ep) && chunks < 600) {
        render_chunks(1);
        chunks++;
    }
    CHECK(!acid_poly_ep_active(&s.voice[0].poly.ep));
    CHECK(chunks < 600);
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

TEST(test_poly_ep_held_note_sleeps_after_decay)
{
    init_ep(PAGE_SYNTH1, 0);
    render_chunks(12);
    set_param(&s, PAGE_SYNTH1, 6, 1); // DECAY короткий
    note_on(BASS, 57, 110);
    int chunks = 0;
    while (acid_poly_ep_active(&s.voice[0].poly.ep) && chunks < 4000) {
        render_chunks(1);
        chunks++;
    }
    CHECK(!acid_poly_ep_active(&s.voice[0].poly.ep));
    CHECK(chunks < 4000);
}

TEST(test_poly_ep_half_rate_pitch)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
    acid_synth_set_route(&s, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_knob(&s, PAGE_LAYER1, 1, ACID_TYPE_POLY_EP);
    set_param(&s, PAGE_LAYER1, 2, 10);
    set_param(&s, PAGE_LAYER1, 6, 127);
    set_param(&s, PAGE_LAYER1, 7, 40);
    set_param(&s, PAGE_LAYER1, 10, 0);
    s.tight = 2;
    render_chunks(12);
    CHECK(s.voice[2].type == ACID_TYPE_POLY_EP);
    CHECK(s.voice[2].half == 1);
    CHECK_NEAR(s.voice[2].poly.ep.sr, 24000.0f, 1.0f);
    acid_midi_event_t on = {.type = ACID_MIDI_NOTE_ON, .ch = 6, .d1 = 57, .d2 = 110};
    acid_synth_midi(&s, &on);
    render_chunks(60);
    static float buf[24000];
    for (int off = 0; off < 24000; off += CH) {
        acid_synth_render_lr(&s, buf + off, l, CH);
    }
    double a220 = goertzel(buf, 24000, 220.0);
    double lo = goertzel(buf, 24000, 200.0);
    double hi = goertzel(buf, 24000, 240.0);
    CHECK(a220 > 0.002);
    CHECK(lo < a220 * 0.25);
    CHECK(hi < a220 * 0.25);
}

TEST(test_poly_ep_render_tail_returns_active)
{
    static acid_poly_ep_t e;
    acid_poly_ep_init(&e, SR);
    acid_poly_ep_note_on(&e, 57, 220.0f, 0.8f, 0);
    acid_poly_ep_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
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
        v->phase2 = 0.6f;
        v->mod_phase = 0.1f;
        e.rel_coef = 0.5f;
        static float out[16];
        CHECK(acid_poly_ep_render(&e, out, 16) == 1);
        CHECK(!v->active);
        CHECK(out[0] != 0.0f);
        for (int i = 1; i < 16; i++) {
            CHECK(out[i] == 0.0f);
        }
        CHECK(acid_poly_ep_render(&e, out, 16) == 0);
    }
}

TEST(test_poly_ep_nyquist_clamp)
{
    static acid_poly_ep_t e;
    acid_poly_ep_init(&e, SR);
    acid_poly_ep_set_param(&e, ACID_PEP_DETUNE, 127);
    acid_poly_ep_note_on(&e, 120, SR * 0.5f, 0.8f, 0);
    acid_poly_ep_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
        if (e.v[k].active && e.v[k].note == 120) {
            v = &e.v[k];
        }
    }
    CHECK(v != NULL);
    if (v) {
        CHECK(v->inc1 <= 0.45f);
        CHECK(v->inc2 <= 0.45f);
    }
}

TEST(test_poly_ep_caches_pitch_and_rate)
{
    static acid_poly_ep_t e;
    acid_poly_ep_init(&e, SR);
    acid_poly_ep_set_param(&e, ACID_PEP_DETUNE, 127);
    acid_poly_ep_note_on(&e, 57, 220.0f, 0.8f, 0);
    acid_poly_ep_voice_t *v = NULL;
    for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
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
    CHECK(v->incm <= 0.45f);

    // retune пересчитывает приращения сразу, без рендера.
    acid_poly_ep_retune(&e, 57, 440.0f);
    CHECK_NEAR(v->inc1, inc1 * 2.0f, inc1 * 0.001f);
    CHECK_NEAR(v->incm, v->inc1 * 14.0f, v->inc1 * 0.02f);

    // set_param меняет расстройку второго слоя сразу.
    float old_inc2 = v->inc2;
    acid_poly_ep_set_param(&e, ACID_PEP_DETUNE, 0);
    CHECK(v->inc2 < old_inc2 * 0.99f);

    // set_rate пересчитывает частоты активных голосов сразу.
    float before = v->inc1;
    acid_poly_ep_set_rate(&e, 24000.0f);
    CHECK_NEAR(v->inc1, before * 2.0f, before * 0.001f);
}

int main(void)
{
    RUN(test_poly_ep_pitch_goertzel);
    RUN(test_poly_ep_polyphony_six_and_stealing);
    RUN(test_poly_ep_keytracking);
    RUN(test_poly_ep_tremolo);
    RUN(test_poly_ep_sleeps_after_release);
    RUN(test_poly_ep_held_note_sleeps_after_decay);
    RUN(test_poly_ep_half_rate_pitch);
    RUN(test_poly_ep_render_tail_returns_active);
    RUN(test_poly_ep_nyquist_clamp);
    RUN(test_poly_ep_caches_pitch_and_rate);
    TEST_MAIN_END();
}
