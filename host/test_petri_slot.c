// Тип синта PETRI (25): слот звучит от таблиц чашки, слой его не берёт, память ручек переходит с версии 3.
#include "acid.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define BASS 4
#define PETRI 25

static acid_synth_t s, b;
static float buf[48000];

static void send(acid_synth_t *x, uint8_t type, uint8_t ch, uint8_t d1, uint8_t d2)
{
    acid_midi_event_t e = {.type = type, .ch = ch, .d1 = d1, .d2 = d2};
    acid_synth_midi(x, &e);
}

static float rms(int n)
{
    acid_synth_render(&s, buf, (size_t)n);
    double sq = 0.0;
    for (int i = 0; i < n; i++) {
        sq += (double)buf[i] * buf[i];
    }
    return (float)sqrt(sq / n);
}

static void live(void)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
}

TEST(petri_type_sounds)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    CHECK(s.voice[0].type == PETRI);
    CHECK(rms(4800) < 1e-4f);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    float r = rms(9600);
    printf("  petri rms %.3f\n", r);
    CHECK(r > 0.02f);
    acid_petri_t *p = s.voice[0].pet;
    CHECK(p != NULL);
    CHECK(acid_petri_active(p));
    send(&s, ACID_MIDI_NOTE_OFF, BASS, 45, 0);
    for (int i = 0; i < 7; i++) {
        rms(48000); // релиз 0.6 с - постоянная времени: до 1e-4 ~5.5 с
    }
    CHECK(!acid_petri_active(p));
}

TEST(petri_chord_voices)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 52, 100);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 57, 100);
    rms(480);
    acid_petri_t *p = s.voice[0].pet;
    CHECK(p != NULL);
    int on = 0;
    for (int k = 0; p && k < ACID_PETRI_VOICES; k++) {
        on += p->v[k].gate;
    }
    CHECK(on == 3);
    send(&s, ACID_MIDI_NOTE_OFF, BASS, 52, 0);
    rms(2400); // дальше окна дребезга
    on = 0;
    for (int k = 0; p && k < ACID_PETRI_VOICES; k++) {
        on += p->v[k].gate;
    }
    CHECK(on == 2);
}

static int gate_of(int note)
{
    acid_petri_t *p = s.voice[0].pet;
    if (!p) {
        return 0;
    }
    for (int k = 0; k < ACID_PETRI_VOICES; k++) {
        if (p->v[k].gate && p->v[k].note == note) {
            return 1;
        }
    }
    return 0;
}

// Две короткие ноты аккорда подряд: вторая отпускается через MERGE_S от своего нажатия, а не от соседней.
TEST(short_chord_release_uses_own_press)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 52, 100);
    rms(1000);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 57, 100);
    send(&s, ACID_MIDI_NOTE_OFF, BASS, 45, 0); // короткая: отложена
    send(&s, ACID_MIDI_NOTE_OFF, BASS, 52, 0); // короткая: 45 отпущена, 52 отложена до нажатия + 50 мс
    rms(2000);                                 // 52 нажата 3000 сэмплов назад, окно 2400
    CHECK(!gate_of(45));
    CHECK(!gate_of(52));
    CHECK(gate_of(57));
}

TEST(type_switch_kills_petri_voices)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    rms(960);
    acid_synth_set_knob(&s, 6, 1, 0);
    rms(960);
    CHECK(s.voice[0].type == 0);
    send(&s, ACID_MIDI_NOTE_OFF, BASS, 45, 0);
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    CHECK(!acid_petri_active(s.voice[0].pet)); // старые голоса не всплыли
}

// Аккорд зажат на 303, тип сменили на PETRI: после ухода звучат все три ноты, не только верхняя.
TEST(type_switch_to_petri_keeps_chord)
{
    live();
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 52, 100);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 57, 100);
    rms(960);
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    CHECK(s.voice[0].type == PETRI);
    CHECK(gate_of(45) && gate_of(52) && gate_of(57));
}

// PETRI доступен на любом голосе, в том числе на V3/V4 (бывшие слои).
TEST(petri_on_v3_v4_symmetric)
{
    live();
    acid_synth_set_route(&s, 0, ACID_ROUTE_OWN_TRACK);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, PETRI);
    rms(960);
    CHECK(s.voice[2].type == PETRI);
    CHECK(s.voice[2].pet != NULL);
    CHECK(s.voice[0].pet == NULL && s.voice[1].pet == NULL);
    acid_petri_frame_t pf;
    memset(&pf, 0, sizeof pf);
    for (int i = 0; i < ACID_PETRI_TABLE; i++) {
        pf.tab[i] = (int16_t)(8000 * sinf(6.2831853f * i / ACID_PETRI_TABLE));
    }
    acid_synth_petri(&s, &pf);
    CHECK(s.voice[2].pet->pending == 1);
    send(&s, ACID_MIDI_NOTE_ON, 6, 45, 100); // V3, своя дорожка
    float r3 = rms(9600);
    CHECK(r3 > 0.005f);
    CHECK(acid_petri_active(s.voice[2].pet));
    send(&s, ACID_MIDI_NOTE_OFF, 6, 45, 0);
    rms(4800);

    live();
    acid_synth_set_route(&s, 1, ACID_ROUTE_OWN_TRACK);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1 + 1, 1, PETRI);
    rms(960);
    CHECK(s.voice[3].type == PETRI);
    CHECK(s.voice[3].pet != NULL);
    CHECK(s.voice[0].pet == NULL && s.voice[1].pet == NULL && s.voice[2].pet == NULL);
    acid_synth_petri(&s, &pf);
    CHECK(s.voice[3].pet->pending == 1);
    send(&s, ACID_MIDI_NOTE_ON, 7, 52, 100); // V4, своя дорожка
    float r4 = rms(9600);
    CHECK(r4 > 0.005f);
    CHECK(acid_petri_active(s.voice[3].pet));
}

// Активных PETRI не больше двух: третий голос отвергается, освобождение слота пула принимает новый.
TEST(petri_limit_two_voices)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    acid_synth_set_knob(&s, 7, 1, PETRI);
    rms(960);
    CHECK(s.voice[0].type == PETRI && s.voice[1].type == PETRI);
    CHECK(s.voice[0].pet != NULL && s.voice[1].pet != NULL);
    CHECK(s.voice[0].pet != s.voice[1].pet);
    acid_petri_frame_t f;
    memset(&f, 0, sizeof f);
    for (int i = 0; i < ACID_PETRI_TABLE; i++) {
        f.tab[i] = (int16_t)(8000 * sinf(6.2831853f * i / ACID_PETRI_TABLE));
    }
    acid_synth_petri(&s, &f);
    CHECK(s.voice[0].pet->pending == 1 && s.voice[1].pet->pending == 1);

    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, PETRI);
    rms(960);
    CHECK(s.voice[2].type == ACID_LAYER_OFF);
    CHECK(s.voice[2].sel_type == ACID_LAYER_OFF && s.voice[2].next_type == ACID_LAYER_OFF);
    CHECK(s.voice[2].pet == NULL);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1 + 1, 1, PETRI);
    rms(960);
    CHECK(s.voice[3].type == ACID_LAYER_OFF && s.voice[3].sel_type == ACID_LAYER_OFF && s.voice[3].pet == NULL);

    // V1 уходит с PETRI: слот пула свободен, V3 принимает PETRI.
    acid_synth_set_knob(&s, 6, 1, 0);
    rms(960);
    CHECK(s.voice[0].type == 0 && s.voice[0].pet == NULL);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, PETRI);
    rms(960);
    CHECK(s.voice[2].type == PETRI && s.voice[2].pet != NULL);
    CHECK(s.voice[2].pet != s.voice[1].pet);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1 + 1, 1, PETRI);
    rms(960);
    CHECK(s.voice[3].type == ACID_LAYER_OFF && s.voice[3].pet == NULL);

    // V2 уходит: V4 принимает PETRI; у двух голосов разные экземпляры пула.
    acid_synth_set_knob(&s, 7, 1, 3);
    rms(960);
    CHECK(s.voice[1].type == 3 && s.voice[1].pet == NULL);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1 + 1, 1, PETRI);
    rms(960);
    CHECK(s.voice[3].type == PETRI && s.voice[3].pet != NULL);
    CHECK(s.voice[2].pet != s.voice[3].pet);

    // V3 уходит: слот свободен, V1 снова может взять PETRI.
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, 0);
    rms(960);
    CHECK(s.voice[2].pet == NULL);
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    CHECK(s.voice[0].type == PETRI && s.voice[0].pet != NULL);
    CHECK(s.voice[0].pet != s.voice[3].pet);
}

TEST(layer_off_is_26)
{
    CHECK(ACID_LAYER_OFF == 27);
    CHECK(ACID_TYPE_PETRI == 25);
    live();
    CHECK(acid_synth_knob(&s, ACID_PAGE_LAYER1, 1) == 27);
}

TEST(petri_knob_lists)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    // Индексы энкодеров с 0: 8 - режим рельефа (энкодер 9), 10 - форма орбиты (энкодер 11).
    acid_synth_set_knob(&s, 6, 8, 2);
    CHECK(acid_synth_knob(&s, 6, 8) == 2);
    acid_synth_set_knob(&s, 6, 8, 7); // режимов 4: вне списка игнор
    CHECK(acid_synth_knob(&s, 6, 8) == 2);
    acid_synth_set_knob(&s, 6, 10, 4);
    acid_synth_set_knob(&s, 6, 10, 5);
    CHECK(acid_synth_knob(&s, 6, 10) == 4);
    CHECK(acid_synth_knob(&s, 6, 2) == 57); // срез по умолчанию ~540 Гц
}

// Модуляция пожирателей с отрицательной глубиной закрывает фильтр.
TEST(petri_route_moves_cutoff)
{
    live();
    acid_synth_set_knob(&s, 6, 1, PETRI);
    rms(960);
    acid_petri_frame_t f;
    memset(&f, 0, sizeof f);
    for (int i = 0; i < ACID_PETRI_TABLE; i++) {
        f.tab[i] = (int16_t)(16000 * sinf(6.2831853f * i / ACID_PETRI_TABLE));
    }
    acid_synth_petri(&s, &f);
    send(&s, ACID_MIDI_NOTE_ON, BASS, 45, 100);
    rms(9600);
    float g0 = s.voice[0].g;
    f.mods[0] = 127; // все пожиратели
    acid_synth_petri(&s, &f);
    rms(9600);
    CHECK(s.voice[0].g < g0 * 0.8f);
}

static void old_blob(uint8_t *blob, size_t *len, int ver)
{
    // Раскладка версий 2-3: 25 типов на слот, у слоя «выкл» = 25.
    const int OLD_TYPES = 25, slots = ver == 2 ? ACID_SLOTS : 2 * ACID_SLOTS;
    uint8_t *p = blob;
    memcpy(p, "AS5", 3);
    p[3] = (uint8_t)ver;
    p += 4;
    for (int k = 0; k < slots; k++) {
        *p++ = k < ACID_SLOTS ? (uint8_t)(k == 0 ? 11 : 3) : 25;
        memset(p, 0xFF, (size_t)OLD_TYPES * ACID_KNOBS);
        p[11 * ACID_KNOBS + 2] = 99; // тип 11, энкодер 3
        p += OLD_TYPES * ACID_KNOBS;
    }
    memset(p, 0xFF, ACID_TONAL_KNOBS);
    p += ACID_TONAL_KNOBS;
    *len = (size_t)(p - blob);
}

TEST(blob_v3_imports)
{
    static uint8_t blob[4096];
    size_t len;
    for (int ver = 2; ver <= 3; ver++) {
        old_blob(blob, &len, ver);
        acid_synth_init(&b, SR);
        CHECK(acid_synth_import(&b, blob, len) == 1);
        CHECK(acid_synth_knob(&b, 6, 1) == 11);
        CHECK(acid_synth_knob(&b, 6, 2) == 99);
        CHECK(acid_synth_knob(&b, 7, 1) == 3);
        CHECK(acid_synth_knob(&b, ACID_PAGE_LAYER1, 1) == ACID_LAYER_OFF);
    }
}

TEST(blob_v4_roundtrip_petri)
{
    live();
    acid_synth_set_knob(&s, 7, 1, PETRI);
    rms(960);
    acid_synth_set_knob(&s, 7, 3, 33);
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&s, blob, sizeof blob) == ACID_SYNTH_BLOB);
    acid_synth_init(&b, SR);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    CHECK(acid_synth_knob(&b, 7, 1) == PETRI && acid_synth_knob(&b, 7, 3) == 33);
}

// Амплитуда тона hz на буфере x (формула Гёрцеля, окно целое число периодов).
static float goertzel_mag(const float *x, int n, float hz)
{
    float w = 2.0f * 3.14159265358979323846f * hz / SR;
    float c2 = 2.0f * cosf(w);
    float q1 = 0.0f, q2 = 0.0f;
    for (int i = 0; i < n; i++) {
        float q0 = c2 * q1 - q2 + x[i];
        q2 = q1;
        q1 = q0;
    }
    float p = q1 * q1 + q2 * q2 - c2 * q1 * q2;
    return sqrtf(p > 0.0f ? p : 0.0f) / (float)n;
}

// PETRI на V3 на половинной частоте слоя (FX 15 = 127) должен звучать на той же ноте A3 = 220 Гц,
// а не на октаву ниже: частота чашки и фильтра пересчитывается на 24 кГц без сброса фазы.
TEST(petri_v3_half_keeps_pitch)
{
    acid_petri_frame_t pf;
    memset(&pf, 0, sizeof pf);
    for (int i = 0; i < ACID_PETRI_TABLE; i++) {
        pf.tab[i] = (int16_t)(8000 * sinf(6.2831853f * i / ACID_PETRI_TABLE));
    }
    float half0_220 = 0.0f;
    for (int half = 0; half <= 1; half++) {
        live();
        acid_synth_set_route(&s, 0, ACID_ROUTE_OWN_TRACK);
        acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, PETRI);
        rms(960);
        CHECK(s.voice[2].type == PETRI && s.voice[2].pet != NULL);
        acid_synth_petri(&s, &pf);
        send(&s, ACID_MIDI_NOTE_ON, 6, 57, 100); // A3 = 220 Гц
        if (half) {
            acid_synth_set_knob(&s, 8, 14, 127); // FX 15: половинная частота слоя
        }
        rms(9600); // кроссфейд таблицы и атака
        CHECK(s.voice[2].half == half);
        CHECK_NEAR(s.voice[2].pet->sr, half ? 24000.0f : 48000.0f, 1.0f);
        rms(48000);
        float m110 = goertzel_mag(buf, 48000, 110.0f);
        float m220 = goertzel_mag(buf, 48000, 220.0f);
        printf("  petri v3 half=%d: 110=%.4f 220=%.4f\n", half, m110, m220);
        CHECK(m220 > 0.002f);
        CHECK(m220 > m110 * 4.0f); // основной тон 220, не 110
        if (!half) {
            half0_220 = m220;
        } else {
            CHECK(m220 > half0_220 * 0.5f && m220 < half0_220 * 2.0f);
        }
        send(&s, ACID_MIDI_NOTE_OFF, 6, 57, 0);
        rms(4800);
    }
}

int main(void)
{
    RUN(petri_type_sounds);
    RUN(petri_chord_voices);
    RUN(short_chord_release_uses_own_press);
    RUN(type_switch_kills_petri_voices);
    RUN(type_switch_to_petri_keeps_chord);
    RUN(petri_on_v3_v4_symmetric);
    RUN(petri_limit_two_voices);
    RUN(layer_off_is_26);
    RUN(petri_knob_lists);
    RUN(petri_route_moves_cutoff);
    RUN(blob_v3_imports);
    RUN(blob_v4_roundtrip_petri);
    RUN(petri_v3_half_keeps_pitch);
    TEST_MAIN_END();
}
