// Рендер по ядрам: тарелки и перкуссия (side), синт 1 с ударкой (src) и смесь считаются раздельно,
// а звучат бит в бит как общий acid_synth_render_with_lr.
#include "acid.h"
#include "acid_demo.h"
#include "test.h"

#include <string.h>

#define SR 48000.0f
#define CH ACID_DEMO_CHUNK

static acid_synth_t a, b;
static acid_demo_t da, db;

// Песня кусками по CH, как прошивка: слот 1 на кусок вперёд не нужен, сравниваем только способ рендера.
static int same_as_whole(const acid_demo_song_t *song, int seconds)
{
    static acid_midi_event_t ev[96];
    static acid_synth_side_t side;
    static acid_synth_src_t src;
    static float ly[CH], ly1[CH];
    static float rv_send[2][CH], rv_wl[CH], rv_wr[CH];
    float la[CH], ra[CH], lb[CH], rb[CH], s1[CH];
    acid_synth_init(&a, SR);
    acid_synth_init(&b, SR);
    acid_synth_set_knob(&a, 8, 15, 127);
    acid_synth_set_knob(&b, 8, 15, 127);
    memset(rv_send, 0, sizeof rv_send);
    acid_demo_init(&da, song);
    acid_demo_init(&db, song);
    int same = 1;
    for (int k = 0; k < seconds * 48000 / CH; k++) {
        int n = acid_demo_events(&da, ev, 96);
        for (int i = 0; i < n; i++) {
            acid_synth_midi(&a, &ev[i]);
        }
        n = acid_demo_events(&db, ev, 96);
        for (int i = 0; i < n; i++) {
            acid_synth_midi(&b, &ev[i]);
        }
        acid_synth_render_slot(&a, 1, s1, CH);
        acid_synth_render_with_lr(&a, la, ra, CH, s1);
        acid_synth_render_slot(&b, 1, s1, CH);
        acid_synth_render_layer(&b, 0, ly, CH); // слой синта 1
        acid_synth_render_layer(&b, 1, ly1, CH); // слой синта 2
        acid_synth_render_src(&b, &src, CH);
        acid_synth_render_drums(&b, &src, CH);
        acid_synth_render_side(&b, &side, CH);
        int cur = k & 1;
        acid_synth_render_reverb(&b, rv_send[cur ^ 1], rv_wl, rv_wr, CH);
        acid_synth_render_mix_lr(&b, lb, rb, CH, s1, ly, ly1, &src, &side, rv_send[cur], rv_wl, rv_wr);
        same &= memcmp(la, lb, sizeof la) == 0 && memcmp(ra, rb, sizeof ra) == 0;
    }

    return same;
}

TEST(test_split_demo_bit_exact) { CHECK(same_as_whole(&acid_demo_song, 60)); }

TEST(test_split_stress_bit_exact) { CHECK(same_as_whole(&acid_stress_song, 10)); }

// Та же песня, но раскладкой прошивки: слот 1 и слои считаются на кусок вперёд (двойные буферы),
// ударка по плану уходит на ядро 0, слой - на ядро 1. Раскладка не должна менять ни одного сэмпла.
static void layout_run(const acid_demo_song_t *song, int chunks, const acid_split_t *plan, float *l, float *r)
{
    static acid_midi_event_t ev[96];
    static acid_synth_side_t side;
    static acid_synth_src_t src;
    static float s1[2][CH], ly0[2][CH], ly1[2][CH];
    static float rv[2][CH], wl[CH], wr[CH];
    acid_synth_init(&b, SR);
    acid_synth_set_knob(&b, 8, 15, 127);
    memset(s1, 0, sizeof s1);
    memset(ly0, 0, sizeof ly0);
    memset(ly1, 0, sizeof ly1);
    memset(rv, 0, sizeof rv);
    acid_demo_init(&db, song);
    int next = 0;
    for (int k = 0; k < chunks; k++) {
        int n = acid_demo_events(&db, ev, 96);
        for (int i = 0; i < n; i++) {
            acid_synth_midi(&b, &ev[i]);
        }
        int ready = next;
        next ^= 1;
        // Ядро 0: тарелки и перкуссия куска, ударка по плану, потом посыл прошлого куска.
        acid_synth_render_side(&b, &side, CH);
        if (plan->drums_c0) {
            acid_synth_render_drums(&b, &src, CH);
        }
        acid_synth_render_reverb(&b, rv[ready ^ 1], wl, wr, CH);
        // Ядро 1: синт 1 куска и ударка, если она его.
        acid_synth_render_src(&b, &src, CH);
        if (!plan->drums_c0) {
            acid_synth_render_drums(&b, &src, CH);
        }
        // Ядро 0: кусок вперёд.
        acid_synth_render_slot(&b, 1, s1[next], CH);
        if (!plan->layer0_c1) {
            acid_synth_render_layer(&b, 0, ly0[next], CH);
        }
        if (!plan->layer1_c1) {
            acid_synth_render_layer(&b, 1, ly1[next], CH);
        }
        // Ядро 1 после эффектов: слои, ушедшие к нему.
        if (plan->layer0_c1) {
            acid_synth_render_layer(&b, 0, ly0[next], CH);
        }
        if (plan->layer1_c1) {
            acid_synth_render_layer(&b, 1, ly1[next], CH);
        }
        acid_synth_render_mix_lr(&b, l + k * CH, r + k * CH, CH, s1[ready], ly0[ready], ly1[ready], &src, &side,
                                 rv[ready], wl, wr);
    }
}

// Все раскладки дают один и тот же звук: разница только в том, кто считает.
static int layout_same(const acid_demo_song_t *song, int chunks)
{
    enum { MAXC = 400 };
    static float l0[MAXC * CH], r0[MAXC * CH], l1[MAXC * CH], r1[MAXC * CH];
    acid_split_t base = {0, 0, 0};
    layout_run(song, chunks, &base, l0, r0);
    const acid_split_t plans[] = {
        {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {1, 0, 1}, {1, 1, 1},
    };
    int same = 1;
    for (size_t p = 0; p < sizeof plans / sizeof plans[0]; p++) {
        layout_run(song, chunks, &plans[p], l1, r1);
        same &= memcmp(l0, l1, (size_t)chunks * CH * sizeof(float)) == 0;
        same &= memcmp(r0, r1, (size_t)chunks * CH * sizeof(float)) == 0;
    }
    return same;
}

TEST(test_split_layout_demo_bit_exact) { CHECK(layout_same(&acid_demo_song, 300)); }

TEST(test_split_layout_stress_bit_exact) { CHECK(layout_same(&acid_stress_song, 40)); }

// Выбор раскладки по измеренным ценам участков (мкс за кусок).
TEST(test_split_choose)
{
    // Стенд stress: слоёв нет, синт 1 тяжёлый. Ударку на ядро 0 не переносим: её буферы (512 Б на кусок)
    // читает ядро 1, перенос строк кэша дороже самой ударки. Раскладка остаётся базовой.
    acid_split_cost_t c = {.side = 148, .rev = 10, .slot1 = 215, .ev = 53, .v1 = 233, .fx = 141, .drums = 41};
    acid_split_t p = acid_split_choose(&c);
    CHECK(p.drums_c0 == 0 && p.layer0_c1 == 0 && p.layer1_c1 == 0);
    // Стенд seq: слои тяжёлые, синт 1 лёгкий. Один слой уходит на ядро 1, где есть запас.
    acid_split_cost_t q = {.side = 20, .rev = 10, .slot1 = 113, .layer0 = 109, .layer1 = 109,
                           .ev = 31, .v1 = 112, .fx = 53, .drums = 36};
    p = acid_split_choose(&q);
    CHECK(p.drums_c0 == 0 && p.layer0_c1 + p.layer1_c1 == 1);
    // Стенд layers: тяжёлые и синт 1, и слои. Раскладка остаётся базовой.
    acid_split_cost_t r = {.side = 53, .rev = 10, .slot1 = 211, .layer0 = 104, .layer1 = 104,
                           .ev = 12, .v1 = 224, .fx = 133, .drums = 41};
    p = acid_split_choose(&r);
    CHECK(p.drums_c0 == 0 && p.layer0_c1 == 0 && p.layer1_c1 == 0);
    // Ударка стала дорогой, а ядро 1 занято эффектами: её выгодно унести на ядро 0.
    acid_split_cost_t d = {.side = 10, .rev = 5, .slot1 = 20, .ev = 30, .v1 = 20, .fx = 60, .drums = 90};
    p = acid_split_choose(&d);
    CHECK(p.drums_c0 == 1 && p.layer0_c1 == 0 && p.layer1_c1 == 0);
    // Всё молчит: базовая, владение не дёргаем.
    acid_split_cost_t z = {0};
    p = acid_split_choose(&z);
    CHECK(p.drums_c0 == 0 && p.layer0_c1 == 0 && p.layer1_c1 == 0);
}

int main(void)
{
    RUN(test_split_demo_bit_exact);
    RUN(test_split_stress_bit_exact);
    RUN(test_split_layout_demo_bit_exact);
    RUN(test_split_layout_stress_bit_exact);
    RUN(test_split_choose);
    TEST_MAIN_END();
}
