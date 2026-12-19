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
        acid_synth_flush_switches(&a);
        acid_synth_flush_switches(&b);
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
        acid_synth_flush_switches(&b);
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

// Шумовые модели Plaits (17, 22, 23) на отдельных голосах: RNG у каждого голоса свой, поэтому порядок
// рендера slot0, slot1 и layer0 не меняет ни одного сэмпла.
static void noise_init(acid_synth_t *s)
{
    acid_synth_init(s, SR);
    acid_synth_notes_off(s);
    acid_synth_set_knob(s, 6, 1, 18);               // slot0: модель 17
    acid_synth_set_knob(s, 7, 1, 23);               // slot1: модель 22
    acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, 24); // layer0: модель 23
    static float l[CH], r[CH];
    for (int k = 0; k < 16; k++) { // уход старых типов и приход новых
        acid_synth_flush_switches(s);
        acid_synth_render_lr(s, l, r, CH);
    }
    acid_midi_event_t on0 = {.type = ACID_MIDI_NOTE_ON, .ch = 4, .d1 = 45, .d2 = 110};
    acid_midi_event_t on1 = {.type = ACID_MIDI_NOTE_ON, .ch = 5, .d1 = 52, .d2 = 110};
    acid_synth_midi(s, &on0); // slot0 и layer0 (маршрут по умолчанию LAYER S1)
    acid_synth_midi(s, &on1); // slot1
}

static int noise_split_same(int chunks)
{
    static acid_synth_side_t side;
    static acid_synth_src_t src;
    static float s1[CH], ly0[CH], ly1[CH], wl[CH], wr[CH];
    float la[CH], ra[CH], lb[CH], rb[CH];
    noise_init(&a);
    noise_init(&b);
    CHECK(a.voice[0].type == 18 && a.voice[1].type == 23 && a.voice[2].type == 24);
    CHECK(a.voice[0].fade == 0 && a.voice[1].fade == 0 && a.voice[2].fade == 0);
    int same = 1;
    double energy = 0.0;
    for (int k = 0; k < chunks; k++) {
        acid_synth_render_lr(&a, la, ra, CH);
        acid_synth_flush_switches(&b);
        int order = k % 3;
        if (order == 0) {
            acid_synth_render_src(&b, &src, CH);
            acid_synth_render_layer(&b, 0, ly0, CH);
            acid_synth_render_layer(&b, 1, ly1, CH);
            acid_synth_render_slot(&b, 1, s1, CH);
        } else if (order == 1) {
            acid_synth_render_slot(&b, 1, s1, CH);
            acid_synth_render_layer(&b, 0, ly0, CH);
            acid_synth_render_layer(&b, 1, ly1, CH);
            acid_synth_render_src(&b, &src, CH);
        } else {
            acid_synth_render_layer(&b, 0, ly0, CH);
            acid_synth_render_slot(&b, 1, s1, CH);
            acid_synth_render_src(&b, &src, CH);
            acid_synth_render_layer(&b, 1, ly1, CH);
        }
        acid_synth_render_drums(&b, &src, CH);
        acid_synth_render_side(&b, &side, CH);
        acid_synth_render_reverb(&b, b.rv_prev, wl, wr, CH);
        acid_synth_render_mix_lr(&b, lb, rb, CH, s1, ly0, ly1, &src, &side, b.rv_prev, wl, wr);
        same &= memcmp(la, lb, sizeof la) == 0 && memcmp(ra, rb, sizeof ra) == 0;
        for (int i = 0; i < CH; i++) {
            energy += (double)la[i] * la[i] + (double)ra[i] * ra[i];
        }
    }
    CHECK(energy > 0.01); // модели реально звучат, а не тишина
    return same;
}

TEST(test_split_noise_rng_bit_exact) { CHECK(noise_split_same(90)); }

// Один кусок: цельный acid_synth_render_lr в a и раздельный путь в b, как в main.c.
// Сверяем и звук, и состояние переключателей типа с Auto-Eco: flush ровно раз на кусок, до slot[1].
static int switch_chunk_same(float *la, float *ra, float *lb, float *rb)
{
    static acid_synth_side_t side;
    static acid_synth_src_t src;
    static float s1[CH], ly0[CH], ly1[CH], wl[CH], wr[CH];
    acid_synth_render_lr(&a, la, ra, CH);
    acid_synth_flush_switches(&b);
    acid_synth_render_slot(&b, 1, s1, CH);
    acid_synth_render_layer(&b, 0, ly0, CH);
    acid_synth_render_layer(&b, 1, ly1, CH);
    acid_synth_render_src(&b, &src, CH);
    acid_synth_render_drums(&b, &src, CH);
    acid_synth_render_side(&b, &side, CH);
    acid_synth_render_reverb(&b, b.rv_prev, wl, wr, CH);
    acid_synth_render_mix_lr(&b, lb, rb, CH, s1, ly0, ly1, &src, &side, b.rv_prev, wl, wr);
    int same = memcmp(la, lb, CH * sizeof(float)) == 0 && memcmp(ra, rb, CH * sizeof(float)) == 0;
    same &= a.voice[1].type == b.voice[1].type && a.voice[1].switch_pending == b.voice[1].switch_pending;
    same &= a.voice[1].fade == b.voice[1].fade;
    same &= a.auto_half[0] == b.auto_half[0] && a.auto_half[1] == b.auto_half[1];
    same &= a.voice[2].type == b.voice[2].type && a.voice[3].type == b.voice[3].type;
    return same;
}

// slot[1] меняет тип на модель 22 с перегрузом 127, пока layer[0] включён и звучит.
// Уход типа заканчивается внутри куска, но смена типа и Auto-Eco идут строго между кусками.
TEST(test_split_type_switch_layer_active)
{
    static float la[CH], ra[CH], lb[CH], rb[CH];
    acid_synth_t *ss[2] = {&a, &b};
    for (int k = 0; k < 2; k++) {
        acid_synth_t *s = ss[k];
        acid_synth_init(s, SR);
        acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, 21);     // layer0: MODAL
        acid_synth_set_knob(s, ACID_PAGE_LAYER1, 13, 127);   // перегруз: 732 мкс
        acid_synth_set_knob(s, ACID_PAGE_LAYER1 + 1, 1, 21); // layer1: MODAL без перегруза, 537 мкс
        acid_synth_set_route(s, 3, ACID_ROUTE_OWN, 3);    // layer0 (V3) младше по приоритету Auto-Eco
        acid_midi_event_t n4 = {.type = ACID_MIDI_NOTE_ON, .ch = 4, .d1 = 45, .d2 = 110};
        acid_midi_event_t n5 = {.type = ACID_MIDI_NOTE_ON, .ch = 5, .d1 = 52, .d2 = 110};
        acid_midi_event_t n7 = {.type = ACID_MIDI_NOTE_ON, .ch = 7, .d1 = 57, .d2 = 110};
        acid_synth_midi(s, &n4); // slot0 и layer0
        acid_synth_midi(s, &n5); // slot1
        acid_synth_midi(s, &n7); // layer1 по своей дорожке
        CHECK(s->auto_half[0] == 0 && s->auto_half[1] == 0);
    }
    int same = 1;
    double energy = 0.0;
    // Прогрев: слои выходят из OFF, slot[1] ещё на прежнем типе 11.
    for (int k = 0; k < 12; k++) {
        same &= switch_chunk_same(la, ra, lb, rb);
        for (int i = 0; i < CH; i++) {
            energy += (double)la[i] * la[i] + (double)ra[i] * ra[i];
        }
    }
    CHECK(same);
    CHECK(energy > 0.001);
    CHECK(a.voice[2].type == 21 && a.voice[3].type == 21);
    CHECK(a.voice[2].nheld > 0 && a.voice[3].nheld > 0);
    CHECK(a.voice[1].type == 11 && a.voice[1].switch_pending == 0);
    CHECK(a.auto_half[0] == 0 && a.auto_half[1] == 0);

    // Модель 22 с перегрузом 127: сумма цен голосов ядра 0 переходит порог Auto-Eco.
    acid_synth_set_knob(&a, 7, 1, 22);
    acid_synth_set_knob(&a, 7, 13, 127);
    acid_synth_set_knob(&b, 7, 1, 22);
    acid_synth_set_knob(&b, 7, 13, 127);
    CHECK(a.auto_half[0] == 1 && a.auto_half[1] == 0);
    CHECK(b.auto_half[0] == 1 && b.auto_half[1] == 0);

    // Уход 192 сэмпла и приход идут кусками по 32: смена типа только между кусками.
    same = 1;
    energy = 0.0;
    for (int k = 0; k < 12; k++) {
        same &= switch_chunk_same(la, ra, lb, rb);
        for (int i = 0; i < CH; i++) {
            energy += (double)la[i] * la[i] + (double)ra[i] * ra[i];
        }
    }
    CHECK(same);
    CHECK(energy > 0.001);
    CHECK(a.voice[1].type == 22 && b.voice[1].type == 22);
    CHECK(a.voice[2].type == 21 && a.voice[2].nheld > 0 && a.voice[2].half == 1);
    CHECK(a.auto_half[0] == 1 && a.auto_half[1] == 0);
}

// clock_now растёт в неподвижном пути микса одинаково для цельного и раздельного рендера.
TEST(test_split_clock_now_advances)
{
    float la[CH], ra[CH], lb[CH], rb[CH], s1[CH];
    acid_synth_init(&a, SR);
    acid_synth_init(&b, SR);
    int same = 1;
    for (int k = 0; k < 10; k++) {
        acid_synth_render_lr(&a, la, ra, CH);
        acid_synth_flush_switches(&b);
        acid_synth_render_slot(&b, 1, s1, CH);
        acid_synth_render_with_lr(&b, lb, rb, CH, s1);
        same &= a.clock_now == b.clock_now;
        same &= a.clock_now == (uint32_t)((k + 1) * CH);
    }
    CHECK(same);
    CHECK(a.clock_now == 10 * CH);
}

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

// Цена слота планировщика: таблица моделей, 303/PETRI/DRAW и надбавка за активный перегруз.
TEST(test_sched_slot_cost)
{
    acid_voice_t v;
    memset(&v, 0, sizeof v);
    memset(v.knob, KNOB_NONE, sizeof v.knob);
    CHECK(ACID_CORE0_ECO_US == 1650);
    CHECK(DRIVE_COST_US == 195);
    CHECK(PETRI_COST_US == 350);
    CHECK(DRAW_COST_US == 180);
    CHECK(PLAITS_COST_US[0] == 334 && PLAITS_COST_US[20] == 537 && PLAITS_COST_US[23] == 132);

    v.type = v.sel_type = 0;
    CHECK(acid_sched_slot_cost_us(&v) == ACID_303_COST_US);
    CHECK(acid_sched_slot_cost_us(&v) == 146);
    v.type = v.sel_type = ACID_TYPE_PETRI;
    CHECK(acid_sched_slot_cost_us(&v) == PETRI_COST_US);
    v.type = v.sel_type = ACID_TYPE_DRAW;
    CHECK(acid_sched_slot_cost_us(&v) == DRAW_COST_US);
    int table_ok = 1;
    for (int m = 0; m < 24; m++) {
        v.type = v.sel_type = 1 + m;
        table_ok &= acid_sched_slot_cost_us(&v) == (int)PLAITS_COST_US[m];
    }
    CHECK(table_ok);

    // Перегруз звучащего типа и выбранного-не-звучащего.
    v.type = v.sel_type = 0;
    v.drv.drive = 1;
    CHECK(acid_sched_slot_cost_us(&v) == 146 + DRIVE_COST_US);
    v.drv.drive = 0;
    v.type = 0;
    v.sel_type = 21; // модель 20 (MODAL), 537
    v.knob[21][DRIVE_ENC] = 100;
    CHECK(acid_sched_slot_cost_us(&v) == 537 + DRIVE_COST_US);
    v.knob[21][DRIVE_ENC] = 0;
    CHECK(acid_sched_slot_cost_us(&v) == 537);
    v.knob[21][DRIVE_ENC] = KNOB_NONE;
    CHECK(acid_sched_slot_cost_us(&v) == 537);

    // Выключенный/вне диапазона слот ничего не стоит.
    v.sel_type = ACID_TYPE_POLY_VA;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.sel_type = ACID_TYPE_POLY_EP;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.sel_type = ACID_TYPE_OFF;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.sel_type = ACID_TYPES;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.sel_type = -1;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
}

static void sched_slot_set(acid_voice_t *v, int type, int drive)
{
    memset(v, 0, sizeof *v);
    memset(v->knob, KNOB_NONE, sizeof v->knob);
    v->type = v->sel_type = type;
    v->drv.drive = drive ? 1 : 0;
}

// Auto-Eco: порог, приоритет ролей LAYER/DUO/OWN и понижение обоих слоёв на перегрузе.
TEST(test_sched_auto_eco)
{
    static acid_synth_t s;
    memset(&s, 0, sizeof s);
    const int MODAL = 21; // модель 20, 537 мкс

    // 180 + 732 + 732 = 1644 <= 1650: оба слоя остаются на 48 кГц.
    sched_slot_set(&s.voice[1], ACID_TYPE_DRAW, 0);
    sched_slot_set(&s.voice[2], MODAL, 1);
    sched_slot_set(&s.voice[3], MODAL, 1);
    s.route[2] = (acid_voice_route_t){ACID_ROUTE_LAYER, 0};
    s.route[3] = (acid_voice_route_t){ACID_ROUTE_LAYER, 1};
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 0 && s.auto_half[1] == 0);

    // 350 + 732 + 732 = 1814 > 1650: младший слой (V4) уходит первым, после деления цены сумма ниже порога.
    sched_slot_set(&s.voice[1], ACID_TYPE_PETRI, 0);
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 0 && s.auto_half[1] == 1);

    // V3 в LAYER, V4 в OWN TRACK: V3 уступает раньше, хотя он дороже.
    sched_slot_set(&s.voice[1], MODAL, 1); // 732
    sched_slot_set(&s.voice[2], MODAL, 1); // 732
    sched_slot_set(&s.voice[3], MODAL, 0); // 537
    s.route[2] = (acid_voice_route_t){ACID_ROUTE_LAYER, 0};
    s.route[3] = (acid_voice_route_t){ACID_ROUTE_OWN, 3};
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 1 && s.auto_half[1] == 0);

    // Обратный порядок ролей: V3 в OWN TRACK, V4 в LAYER - уступает V4.
    sched_slot_set(&s.voice[1], MODAL, 0); // 537
    sched_slot_set(&s.voice[2], MODAL, 1); // 732
    sched_slot_set(&s.voice[3], MODAL, 0); // 537
    s.route[2] = (acid_voice_route_t){ACID_ROUTE_OWN, 2};
    s.route[3] = (acid_voice_route_t){ACID_ROUTE_LAYER, 0};
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 0 && s.auto_half[1] == 1);

    // Экстремальная нагрузка: 732 + 732 + 732 = 2196, после половины младшего 1830 > 1650 - оба слоя.
    sched_slot_set(&s.voice[1], MODAL, 1);
    sched_slot_set(&s.voice[2], MODAL, 1);
    sched_slot_set(&s.voice[3], MODAL, 1);
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 1 && s.auto_half[1] == 1);
}

int main(void)
{
    RUN(test_sched_slot_cost);
    RUN(test_sched_auto_eco);
    RUN(test_split_demo_bit_exact);
    RUN(test_split_stress_bit_exact);
    RUN(test_split_layout_demo_bit_exact);
    RUN(test_split_layout_stress_bit_exact);
    RUN(test_split_noise_rng_bit_exact);
    RUN(test_split_type_switch_layer_active);
    RUN(test_split_clock_now_advances);
    RUN(test_split_choose);
    TEST_MAIN_END();
}
