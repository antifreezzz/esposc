// Рендер по ядрам: все 4 голоса, ударка и тарелки/перкуссия считаются на кусок вперёд в пинг-понг
// буферы (вариант B), а звучат бит в бит как общий рендер. Планировщик и единый Auto-Eco проверяются тут же.
#include "acid.h"
#include "acid_demo.h"
#include "acid_router.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define CH ACID_DEMO_CHUNK
#define MAXC 400

static acid_synth_t a, b;
static acid_demo_t da, db;

static acid_split_t plan_of(int mask, int drums_core)
{
    acid_split_t p;
    p.drums_core = (uint8_t)drums_core;
    for (int k = 0; k < ACID_VOICES; k++) {
        p.voice_core[k] = (uint8_t)((mask >> k) & 1);
    }
    return p;
}

// Пинг-понг буферы куска: vbuf[voice][2][CH], ударка, side и посыл/ wet реверба.
typedef struct {
    float vbuf[ACID_VOICES][2][CH];
    acid_synth_src_t dsrc[2];
    acid_synth_side_t side[2];
    float send[2][CH], wl[2][CH], wr[2][CH];
    int cur;
} pipe_t;

static void pipe_init(pipe_t *p)
{
    memset(p, 0, sizeof *p);
}

static void pipe_chunk(acid_synth_t *s, pipe_t *p, const acid_split_t *pl, float *l, float *r)
{
    int cur = p->cur, nxt = cur ^ 1;
    acid_synth_flush_switches(s);
    acid_synth_render_side(s, &p->side[nxt], CH);
    if (pl->drums_core == 0) {
        acid_synth_render_drums(s, &p->dsrc[nxt], CH);
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (pl->voice_core[k] == 0) {
            acid_synth_render_voice(s, k, p->vbuf[k][nxt], CH);
        }
    }
    acid_synth_render_reverb(s, p->send[cur ^ 1], p->wl[cur], p->wr[cur], CH);
    const float *vb[ACID_VOICES];
    for (int k = 0; k < ACID_VOICES; k++) {
        vb[k] = p->vbuf[k][cur];
    }
    acid_synth_render_mix_voices_lr(s, l, r, CH, vb, &p->dsrc[cur], &p->side[cur], p->send[cur], p->wl[cur],
                                    p->wr[cur]);
    if (pl->drums_core == 1) {
        acid_synth_render_drums(s, &p->dsrc[nxt], CH);
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (pl->voice_core[k] == 1) {
            acid_synth_render_voice(s, k, p->vbuf[k][nxt], CH);
        }
    }
    p->cur = nxt;
}

// Песня кусками по CH: цельный путь (render_slot + render_with_lr) и раздельный (slot1/layers/src/side/rev).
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
        acid_synth_render_layer(&b, 0, ly, CH);
        acid_synth_render_layer(&b, 1, ly1, CH);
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

// Вариант B: любая раскладка (16 вариантов голосов x 2 ударки) даёт тот же звук, бит в бит.
static void pipeline_song_run(const acid_demo_song_t *song, int chunks, const acid_split_t *plan, float *l, float *r)
{
    static acid_midi_event_t ev[96];
    static pipe_t p;
    acid_synth_init(&b, SR);
    acid_synth_set_knob(&b, 8, 15, 127);
    pipe_init(&p);
    acid_demo_init(&db, song);
    for (int k = 0; k < chunks; k++) {
        int n = acid_demo_events(&db, ev, 96);
        for (int i = 0; i < n; i++) {
            acid_synth_midi(&b, &ev[i]);
        }
        pipe_chunk(&b, &p, plan, l + k * CH, r + k * CH);
    }
}

static int pipeline_plans_same(const acid_demo_song_t *song, int chunks)
{
    static float l0[MAXC * CH], r0[MAXC * CH], l1[MAXC * CH], r1[MAXC * CH];
    CHECK(chunks <= MAXC);
    acid_split_t base = plan_of(0, 1);
    pipeline_song_run(song, chunks, &base, l0, r0);
    int same = 1;
    for (int drums = 0; drums < 2; drums++) {
        for (int mask = 0; mask < 1 << ACID_VOICES; mask++) {
            acid_split_t p = plan_of(mask, drums);
            pipeline_song_run(song, chunks, &p, l1, r1);
            same &= memcmp(l0, l1, (size_t)chunks * CH * sizeof(float)) == 0;
            same &= memcmp(r0, r1, (size_t)chunks * CH * sizeof(float)) == 0;
        }
    }
    return same;
}

TEST(test_split_layout_demo_bit_exact) { CHECK(pipeline_plans_same(&acid_demo_song, 120)); }
TEST(test_split_layout_stress_bit_exact) { CHECK(pipeline_plans_same(&acid_stress_song, 24)); }

// Шумовые модели Plaits (17, 22, 23) на разных голосах: у каждого голоса свой TLS RNG, порядок ядер
// и голосов не меняет ни одного сэмпла.
static void noise_init(acid_synth_t *s)
{
    acid_synth_init(s, SR);
    acid_synth_notes_off(s);
    acid_synth_set_knob(s, 6, 1, 18);               // voice0: модель 17
    acid_synth_set_knob(s, 7, 1, 23);               // voice1: модель 22
    acid_synth_set_knob(s, ACID_PAGE_LAYER1, 1, 24); // voice2: модель 23
    acid_synth_set_route(s, 3, ACID_ROUTE_OWN, 3);
    acid_synth_set_knob(s, ACID_PAGE_LAYER1 + 1, 1, 18);
    for (int k = 0; k < 16; k++) { // уход старых типов и приход новых
        acid_synth_flush_switches(s);
        static float l[CH], r[CH];
        acid_synth_render_lr(s, l, r, CH);
    }
    acid_midi_event_t on0 = {.type = ACID_MIDI_NOTE_ON, .ch = 4, .d1 = 45, .d2 = 110};
    acid_midi_event_t on1 = {.type = ACID_MIDI_NOTE_ON, .ch = 5, .d1 = 52, .d2 = 110};
    acid_midi_event_t on2 = {.type = ACID_MIDI_NOTE_ON, .ch = 6, .d1 = 57, .d2 = 110};
    acid_midi_event_t on3 = {.type = ACID_MIDI_NOTE_ON, .ch = 7, .d1 = 64, .d2 = 110};
    acid_synth_midi(s, &on0);
    acid_synth_midi(s, &on1);
    acid_synth_midi(s, &on2);
    acid_synth_midi(s, &on3);
}

TEST(test_split_noise_rng_bit_exact)
{
    acid_split_t p0 = plan_of(0, 1), p1 = plan_of(0xF, 0);
    static pipe_t pa, pb;
    static float la[64 * CH], ra[64 * CH], lb[64 * CH], rb[64 * CH];
    noise_init(&a);
    noise_init(&b);
    CHECK(a.voice[0].type == 18 && a.voice[1].type == 23 && a.voice[2].type == 24 && a.voice[3].type == 18);
    pipe_init(&pa);
    pipe_init(&pb);
    for (int k = 0; k < 64; k++) {
        pipe_chunk(&a, &pa, &p0, la + k * CH, ra + k * CH);
        pipe_chunk(&b, &pb, &p1, lb + k * CH, rb + k * CH);
    }
    CHECK(memcmp(la, lb, sizeof la) == 0 && memcmp(ra, rb, sizeof ra) == 0);
    double energy = 0.0;
    for (int i = 0; i < 64 * CH; i++) {
        energy += (double)la[i] * la[i] + (double)ra[i] * ra[i];
    }
    CHECK(energy > 0.01); // модели реально звучат, а не тишина
}

// Весь набор типов 0..26: цельный рендер и конвейер с раскладкой по ядрам дают один и тот же звук
// (со сдвигом конвейера на один кусок). Шумовые 18/23/24 тоже тут.
static void configure_type(acid_synth_t *s, int t)
{
    acid_synth_init(s, SR);
    acid_synth_notes_off(s);
    acid_synth_set_route(s, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_route(s, 3, ACID_ROUTE_OWN, 3);
    for (int k = 0; k < ACID_VOICES; k++) {
        int page = k < 2 ? 6 + k : ACID_PAGE_LAYER1 + (k - 2);
        acid_synth_set_knob(s, page, 1, t);
    }
}

static void petri_table(acid_synth_t *s)
{
    static acid_petri_frame_t pf;
    memset(&pf, 0, sizeof pf);
    for (int i = 0; i < ACID_PETRI_TABLE; i++) {
        pf.tab[i] = (int16_t)(8000 * sinf(6.2831853f * i / ACID_PETRI_TABLE));
    }
    acid_synth_petri(s, &pf);
}

static int type_pipeline_equiv(int t)
{
    static acid_synth_t qa, qb; // отдельные от a/b, чтобы стенд типов не влиял на соседние тесты
    static pipe_t p;
    static float la[24 * CH], ra[24 * CH], lb[25 * CH], rb[25 * CH];
    acid_split_t plan = plan_of(0xA, 0);
    configure_type(&qa, t);
    configure_type(&qb, t);
    pipe_init(&p);
    static float tl[CH], tr[CH];
    for (int k = 0; k < 18; k++) { // уход и приход типа
        acid_synth_render_lr(&qa, tl, tr, CH);
        pipe_chunk(&qb, &p, &plan, tl, tr);
    }
    if (t == ACID_TYPE_PETRI) {
        petri_table(&qa);
        petri_table(&qb);
    }
    static const uint8_t ch[4] = {4, 5, 6, 7};
    static const uint8_t note[4] = {45, 52, 57, 64};
    for (int k = 0; k < 4; k++) {
        acid_midi_event_t ev = {.type = ACID_MIDI_NOTE_ON, .ch = ch[k], .d1 = note[k], .d2 = 110};
        acid_synth_midi(&qa, &ev);
        acid_synth_midi(&qb, &ev);
    }
    for (int k = 0; k < 24; k++) {
        acid_synth_render_lr(&qa, la + k * CH, ra + k * CH, CH);
    }
    for (int k = 0; k <= 24; k++) {
        pipe_chunk(&qb, &p, &plan, lb + k * CH, rb + k * CH);
    }
    int same = memcmp(la, lb + CH, sizeof la) == 0 && memcmp(ra, rb + CH, sizeof ra) == 0;
    if (!same) {
        printf("  type %d mismatch\n", t);
    }
    return same;
}

TEST(test_split_all_types_pipeline_bit_exact)
{
    int ok = 1;
    for (int t = 0; t <= ACID_TYPE_POLY_EP; t++) {
        int r = type_pipeline_equiv(t);
        if (!r) {
            printf("  pipeline type %d FAILED\n", t);
        }
        ok &= r;
    }
    CHECK(ok);
}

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
    same &= memcmp(a.auto_half, b.auto_half, sizeof a.auto_half) == 0;
    same &= a.voice[2].type == b.voice[2].type && a.voice[3].type == b.voice[3].type;
    return same;
}

// voice[1] меняет тип на модель 22 с перегрузом 127, пока voice[2] включён и звучит.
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
        acid_synth_midi(s, &n4); // voice0 и voice2 (маршрут по умолчанию LAYER S1)
        acid_synth_midi(s, &n5); // voice1
        acid_synth_midi(s, &n7); // voice3 по своей дорожке
    }
    int same = 1;
    double energy = 0.0;
    for (int k = 0; k < 12; k++) { // прогрев: слои выходят из OFF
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

    acid_synth_set_knob(&a, 7, 1, 22);
    acid_synth_set_knob(&a, 7, 13, 127);
    acid_synth_set_knob(&b, 7, 1, 22);
    acid_synth_set_knob(&b, 7, 13, 127);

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
    CHECK(a.voice[2].type == 21 && a.voice[2].nheld > 0);
    CHECK(a.voice[3].type == 21 && a.voice[3].half == b.voice[3].half);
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

// Выбор раскладки: bin-packing max(c0, c1) с запасом на переключение и базовой раскладкой при равенстве.
TEST(test_split_choose)
{
    acid_sched_cost_t c;
    memset(&c, 0, sizeof c);
    c.side = 5;
    c.drums = 10;
    c.rev = 5;
    c.fx = 10;
    for (int k = 0; k < ACID_VOICES; k++) {
        c.voice_us[k] = 100;
    }
    acid_split_t p = acid_sched_choose(NULL, &c);
    int n0 = 0, n1 = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        (p.voice_core[k] ? n1++ : n0++);
    }
    CHECK(n0 == 2 && n1 == 2); // четыре равных голоса делятся пополам

    // Ударка тяжёлая, ядро 1 занято эффектами: перенос ударки на ядро 0 выгоден.
    memset(&c, 0, sizeof c);
    c.fx = 100;
    c.side = 10;
    c.drums = 80;
    p = acid_sched_choose(NULL, &c);
    CHECK(p.drums_core == 0);

    // Всё молчит: остаётся базовая раскладка (voice0 на ядре 1, остальные на 0, ударка на 1).
    memset(&c, 0, sizeof c);
    p = acid_sched_choose(NULL, &c);
    CHECK(p.voice_core[0] == 1 && p.voice_core[1] == 0 && p.voice_core[2] == 0 && p.voice_core[3] == 0 &&
          p.drums_core == 1);
}

// Защита от запаздывания замера: note-on на спящем голосе - планировщик берёт табличную цену.
TEST(test_sched_note_on_table_fallback)
{
    static acid_synth_t s;
    memset(&s, 0, sizeof s);
    for (int k = 0; k < ACID_VOICES; k++) {
        memset(s.voice[k].knob, KNOB_NONE, sizeof s.voice[k].knob);
        s.voice[k].type = s.voice[k].sel_type = ACID_TYPE_OFF;
        s.voice[k].pend_note = -1;
        s.route[k] = (acid_voice_route_t){ACID_ROUTE_OWN, (uint8_t)k};
    }
    s.voice[0].type = s.voice[0].sel_type = 21; // MODAL: 537 мкс/блок -> 179 мкс/кусок
    s.voice[0].nheld = 1;
    s.voice[1].type = s.voice[1].sel_type = 0; // 303: 49 мкс/кусок
    s.voice[1].nheld = 1;
    acid_sched_cost_t c;
    memset(&c, 0, sizeof c);
    c.fx = 200; // ядро 1 занято эффектами
    acid_split_t p = acid_sched_choose(&s, &c);
    // Без табличной цены голос 0 буден "бесплатным" и остался бы на ядре 1; с табличной - уезжает на 0.
    CHECK(p.voice_core[0] == 0);
    // Как только измерение уже есть и больше таблицы, берётся оно.
    c.voice_us[0] = 10;
    p = acid_sched_choose(&s, &c);
    CHECK(p.voice_core[0] == 0);
    s.voice[0].nheld = 0; // голос спит: табличная цена не применяется
    c.voice_us[0] = 0;
    c.fx = 200;
    p = acid_sched_choose(&s, &c);
    // voice1 303 активен (49), база: w0=49, w1=200 -> при равенстве с переносом voice0 (0) остаётся база.
    CHECK(p.voice_core[0] == 1);
}

// Цена слота планировщика: таблица моделей, 303/PETRI/DRAW и надбавка за активный перегруз.
TEST(test_sched_slot_cost)
{
    acid_voice_t v;
    memset(&v, 0, sizeof v);
    memset(v.knob, KNOB_NONE, sizeof v.knob);
    CHECK(ACID_CORE0_ECO_US == 1650);
    CHECK(DRIVE_COST_US == 260);
    CHECK(PETRI_COST_US == 267);
    CHECK(DRAW_COST_US == 288);
    CHECK(POLY_VA_COST_US == 392);
    CHECK(POLY_EP_COST_US == 382);
    CHECK(PLAITS_COST_US[0] == 334 && PLAITS_COST_US[20] == 537 && PLAITS_COST_US[23] == 132);

    v.type = v.sel_type = 0;
    CHECK(acid_sched_slot_cost_us(&v) == ACID_303_COST_US);
    CHECK(acid_sched_slot_cost_us(&v) == 133);
    CHECK(acid_sched_table_chunk_us(&v) == (ACID_303_COST_US + 1) / 3);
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
    v.type = v.sel_type = 0;
    v.drv.drive = 1;
    CHECK(acid_sched_slot_cost_us(&v) == 133 + DRIVE_COST_US);
    v.drv.drive = 0;
    v.type = 0;
    v.sel_type = 21;
    v.knob[21][DRIVE_ENC] = 100;
    CHECK(acid_sched_slot_cost_us(&v) == 537 + DRIVE_COST_US);
    v.knob[21][DRIVE_ENC] = 0;
    CHECK(acid_sched_slot_cost_us(&v) == 537);
    v.knob[21][DRIVE_ENC] = KNOB_NONE;
    CHECK(acid_sched_slot_cost_us(&v) == 537);
    v.type = v.sel_type = ACID_TYPE_POLY_VA;
    CHECK(acid_sched_slot_cost_us(&v) == POLY_VA_COST_US);
    v.type = v.sel_type = ACID_TYPE_POLY_EP;
    CHECK(acid_sched_slot_cost_us(&v) == POLY_EP_COST_US);
    v.type = v.sel_type = ACID_TYPE_OFF;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.type = v.sel_type = ACID_TYPES;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
    v.type = v.sel_type = -1;
    CHECK(acid_sched_slot_cost_us(&v) == 0);
}

static void sched_slot_set(acid_voice_t *v, int type, int drive)
{
    memset(v, 0, sizeof *v);
    memset(v->knob, KNOB_NONE, sizeof v->knob);
    v->type = v->sel_type = type;
    v->drv.drive = drive ? 1 : 0;
}

static void eco_reset(acid_synth_t *s, const int routes[4])
{
    memset(s, 0, sizeof *s);
    for (int k = 0; k < ACID_VOICES; k++) {
        sched_slot_set(&s->voice[k], ACID_TYPE_OFF, 0);
        s->voice[k].pend_note = -1;
        s->route[k] = (acid_voice_route_t){(uint8_t)routes[k], (uint8_t)k};
    }
}

// Единый Auto-Eco: приоритет LAYER -> DUO -> POLY -> OWN, POLY-группа целиком, гистерезис возврата.
TEST(test_eco_idle_models)
{
    static acid_synth_t s;
    const int own[] = {0, 0, 0, 0};
    eco_reset(&s, own);
    for (int k = 0; k < 4; k++) {
        sched_slot_set(&s.voice[k], 21, 0);
        s.voice[k].pend_note = -1;
        s.sched_us[k] = k ? 5 : 136;
    }
    s.voice[0].nheld = 1;
    s.sched_fx_us = 180;
    s.sched_side_us = s.sched_drums_us = 90;
    s.sched_rev_us = 60;
    s.sched_ev_us = 40;
    acid_sched_auto_eco(&s);
    for (int k = 0; k < 4; k++) CHECK(!s.auto_half[k]);
    for (int k = 1; k < 4; k++) s.voice[k].nheld = 1;
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] || s.auto_half[1] || s.auto_half[2] || s.auto_half[3]);
}

TEST(test_sched_auto_eco)
{
    static acid_synth_t s;
    const int MODAL = 21;

    // Четыре тяжёлых голоса + эффекты на ядре 1: без Auto-Eco критический путь выше порога.
    const int def_routes[4] = {ACID_ROUTE_OWN, ACID_ROUTE_OWN, ACID_ROUTE_LAYER, ACID_ROUTE_LAYER};
    eco_reset(&s, def_routes);
    for (int k = 0; k < ACID_VOICES; k++) {
        sched_slot_set(&s.voice[k], 5, 1);
    }
    s.sched_fx_us = 200;
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 0 && s.auto_half[1] == 0 && s.auto_half[2] == 1 && s.auto_half[3] == 0);

    // Гистерезис: нагрузка упала, но частота возвращается только после ACID_ECO_HOLD вызовов.
    s.sched_fx_us = 0;
    for (int i = 0; i < ACID_ECO_HOLD - 1; i++) {
        acid_sched_auto_eco(&s);
    }
    CHECK(s.auto_half[2] == 1);
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[2] == 0 && s.auto_half[0] == 0 && s.auto_half[1] == 0 && s.auto_half[3] == 0);

    // POLY-группа: лидер и все ведомые понижаются/повышаются целиком, промежуточного состояния нет.
    const int poly_routes[4] = {ACID_ROUTE_OWN, ACID_ROUTE_POLY, ACID_ROUTE_POLY, ACID_ROUTE_POLY};
    eco_reset(&s, poly_routes);
    for (int k = 1; k < ACID_VOICES; k++) {
        s.route[k].target = 0;
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        sched_slot_set(&s.voice[k], MODAL, 1);
    }
    s.sched_fx_us = 100;
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 1 && s.auto_half[1] == 1 && s.auto_half[2] == 1 && s.auto_half[3] == 1);

    // Приоритет LAYER раньше OWN: LAYER-голос уходит на 24 кГц, OWN остаётся на 48 кГц.
    const int lay_routes[4] = {ACID_ROUTE_OWN, ACID_ROUTE_OWN, ACID_ROUTE_LAYER, ACID_ROUTE_OWN};
    eco_reset(&s, lay_routes);
    s.route[2].target = 0;
    sched_slot_set(&s.voice[0], MODAL, 1);
    sched_slot_set(&s.voice[1], MODAL, 1);
    sched_slot_set(&s.voice[2], MODAL, 1);
    s.sched_fx_us = 400;
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[2] == 1 && s.auto_half[0] == 0 && s.auto_half[1] == 0);

    // Цена в эквиваленте 48 кГц: у голоса на половинной частоте измерение 280 мкс/кусок = 560 на 48 кГц,
    // поэтому на полной частоте он не помещается под порог возврата и остаётся пониженным.
    memset(&s, 0, sizeof s);
    for (int k = 0; k < ACID_VOICES; k++) {
        sched_slot_set(&s.voice[k], ACID_TYPE_OFF, 0);
        s.route[k] = (acid_voice_route_t){ACID_ROUTE_OWN, (uint8_t)k};
    }
    sched_slot_set(&s.voice[0], 0, 0); // 303, табличная цена мала
    s.auto_half[0] = 1;
    s.sched_us[0] = 280;
    for (int i = 0; i < ACID_ECO_HOLD + 4; i++) {
        acid_sched_auto_eco(&s);
    }
    CHECK(s.auto_half[0] == 1);
    s.sched_us[0] = 100; // 100 * 2 = 200 <= ACID_ECO_LOW_US: можно вернуть
    for (int i = 0; i < ACID_ECO_HOLD - 1; i++) {
        acid_sched_auto_eco(&s);
    }
    CHECK(s.auto_half[0] == 1);
    acid_sched_auto_eco(&s);
    CHECK(s.auto_half[0] == 0);
}

// Проверяем все 32 распределения независимо от быстрого планировщика, включая равные цены.
TEST(exact_split_cost)
{
    uint32_t seed = 49;
    for (int i = 0; i < 8192; i++) {
        int cost[9];
        for (int k = 0; k < 9; k++) {
            seed = seed * 1664525u + 1013904223u;
            cost[k] = (seed >> 24) % (i < 4096 ? 9 : 256);
        }
        acid_sched_cost_t c = {{cost[0], cost[1], cost[2], cost[3]},cost[4],cost[5],cost[6],cost[7],cost[8]};
        int best = 100000, base = 0;
        acid_split_t want = plan_of(1,1);
        for (int j = 0; j < 32; j++) {
            acid_split_t p = plan_of(j / 2, j % 2);
            int work[2] = {c.side, c.rev + c.fx};
            work[p.drums_core] += c.drums;
            for (int k = 0; k < 4; k++) work[p.voice_core[k]] += c.voice_us[k];
            int t = c.ev + (work[0] > work[1] ? work[0] : work[1]);
            if (j == 3) base = t;
            if (t < best) {
                best = t;
                want = p;
            }
        }
        if (best + 12 > base) want = plan_of(1,1);
        acid_split_t got = acid_sched_choose(NULL, &c);
        CHECK(!memcmp(&got,&want,sizeof got));
    }
}

int main(void)
{
    RUN(exact_split_cost);
    RUN(test_sched_slot_cost);
    RUN(test_split_choose);
    RUN(test_sched_note_on_table_fallback);
    RUN(test_eco_idle_models);
    RUN(test_sched_auto_eco);
    RUN(test_split_demo_bit_exact);
    RUN(test_split_stress_bit_exact);
    RUN(test_split_layout_demo_bit_exact);
    RUN(test_split_layout_stress_bit_exact);
    RUN(test_split_noise_rng_bit_exact);
    RUN(test_split_all_types_pipeline_bit_exact);
    RUN(test_split_type_switch_layer_active);
    RUN(test_split_clock_now_advances);
    TEST_MAIN_END();
}
