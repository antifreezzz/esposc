// Слои синтов: второй голос на нотах своего синта, страницы 10-11 (на BSP 16-17), громкость FX 13-14.
#include <math.h>
#include <string.h>

#include "acid.h"
#include "acid_router.h"
#include "test.h"

#define SR 48000.0f
#define N 9600 // 0.2 с

static acid_synth_t a, b; // a - без слоя, b - со слоем
static float la[N], ra[N], lb[N], rb[N];

static void init2(void)
{
    acid_synth_init(&a, SR);
    acid_synth_init(&b, SR);
}

static void both_note(int ch, int on, int note)
{
    acid_midi_event_t e = {(uint8_t)(on ? ACID_MIDI_NOTE_ON : ACID_MIDI_NOTE_OFF), (uint8_t)ch, (uint8_t)note, 90};
    acid_synth_midi(&a, &e);
    acid_synth_midi(&b, &e);
}

static void render2(void)
{
    acid_synth_render_lr(&a, la, ra, N);
    acid_synth_render_lr(&b, lb, rb, N);
}

static float max_diff(void)
{
    float d = 0.0f;
    for (int i = 0; i < N; i++) {
        float x = fabsf(lb[i] - la[i]) + fabsf(rb[i] - ra[i]);
        d = x > d ? x : d;
    }
    return d;
}

TEST(test_layer_off_by_default)
{
    init2();
    CHECK(acid_synth_knob(&a, ACID_PAGE_LAYER1, 1) == ACID_TYPE_OFF);
    CHECK(acid_synth_knob(&a, ACID_PAGE_LAYER1 + 1, 1) == ACID_TYPE_OFF);
    acid_synth_set_knob(&b, 8, 12, 127); // громкость выключенного слоя ничего не меняет
    both_note(4, 1, 45);
    render2();
    CHECK(max_diff() == 0.0f);
}

TEST(test_layer_plays_parent_notes)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);  // слой синта 1 - 303
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 9, 76); // TRANS +12
    both_note(4, 1, 45);                              // A2, 110 Гц: слой на 220
    render2();
    render2();
    CHECK(max_diff() > 0.05f); // слой слышен
    CHECK(fabsf(exp2f(b.voice[2].pitch_log2) - 220.0f) < 0.5f); // на октаву выше синта
    CHECK(fabsf(exp2f(b.voice[0].pitch_log2) - 110.0f) < 0.5f);
    both_note(4, 0, 45);
    for (int k = 0; k < 3; k++) {
        render2();
    }
    CHECK(max_diff() < 1e-3f);
}

TEST(test_layer2_rendered_apart)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1 + 1, 1, 0);
    both_note(5, 1, 57);
    static float ly[ACID_SPLIT_MAX];
    float e = 0.0f;
    for (int k = 0; k < 100; k++) {
        acid_synth_flush_switches(&b);
        acid_synth_render_layer(&b, 1, ly, ACID_SPLIT_MAX);
        for (int i = 0; i < ACID_SPLIT_MAX; i++) {
            e += fabsf(ly[i]);
        }
    }
    CHECK(e > 1.0f); // слой 2 считается отдельно (ядро 0)
}

// Оба слоя - на ядре 0: слой синта 1 отдельным буфером (сводится в шину синта 1), в render_src его нет.
TEST(test_layer1_rendered_apart)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    both_note(4, 1, 45);
    static acid_synth_src_t sa, sb;
    static float ly[ACID_SPLIT_MAX];
    float d = 0.0f, e = 0.0f;
    for (int k = 0; k < 100; k++) {
        acid_synth_flush_switches(&b);
        acid_synth_render_layer(&b, 0, ly, ACID_SPLIT_MAX);
        acid_synth_render_src(&a, &sa, ACID_SPLIT_MAX);
        acid_synth_render_src(&b, &sb, ACID_SPLIT_MAX);
        for (int i = 0; i < ACID_SPLIT_MAX; i++) {
            d += fabsf(sb.y[i] - sa.y[i]);
            e += fabsf(ly[i]);
        }
    }
    CHECK(d == 0.0f);
    CHECK(e > 1.0f);
}

TEST(test_layer_type_switch_no_click)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    both_note(4, 1, 45);
    static const int types[] = {21, ACID_TYPE_OFF, 7, 0};
    float jump = 0.0f, prev = 0.0f;
    for (int t = 0; t < 5; t++) {
        render2();
        for (int i = 0; i < N; i++) {
            float d = lb[i] - la[i];
            jump = fabsf(d - prev) > jump ? fabsf(d - prev) : jump;
            prev = d;
        }
        if (t < 4) {
            acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, types[t]);
        }
    }
    CHECK(jump < 0.2f);
}

TEST(test_layer_gain_fx13)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, ACID_PAGE_BUS, 7, 0); // V3 GAIN в шине BUS
    both_note(4, 1, 45);
    render2();
    CHECK(max_diff() < 1e-6f);
    CHECK(acid_synth_knob(&b, ACID_PAGE_BUS, 7) == 0 && acid_synth_knob(&a, ACID_PAGE_BUS, 7) == 85);
    CHECK(acid_synth_knob(&b, 8, 12) == 0); // старая ручка FX V3 VOL убрана
}

TEST(test_layer_follows_tonal)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, 9, 1, 1);  // слой тональности включён
    acid_synth_set_knob(&b, 9, 8, 67); // шаг 1: +3
    acid_midi_event_t e = {ACID_MIDI_NOTE_ON, 4, 45, 90};
    acid_synth_midi(&b, &e);
    CHECK(b.voice[2].target_log2 == b.voice[0].target_log2);
    CHECK(fabsf(b.voice[0].target_log2 - log2f(acid_midi_to_hz(48))) < 1e-5f);
}

TEST(test_layer_knob_page_readback)
{
    init2();
    acid_synth_set_knob(&a, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&a, ACID_PAGE_LAYER1, 2, 33);
    CHECK(acid_synth_knob(&a, ACID_PAGE_LAYER1, 1) == 0 && acid_synth_knob(&a, ACID_PAGE_LAYER1, 2) == 33);
    CHECK(acid_synth_knob(&a, 6, 2) != 33); // у синта своя память
    acid_synth_set_knob(&a, 6, 1, ACID_TYPE_OFF); // OFF доступен на всех голосах
    CHECK(acid_synth_knob(&a, 6, 1) == ACID_TYPE_OFF);
}

// Память ручек прежней версии 2 отвергается чисто: текущая схема v13.
TEST(test_blob_v2_imported)
{
    init2();
    acid_synth_set_knob(&a, 6, 2, 11);
    acid_synth_set_knob(&a, 7, 1, 3);
    static uint8_t v2[4 + ACID_SLOTS * (1 + 25 * ACID_KNOBS) + ACID_TONAL_KNOBS];
    uint8_t *p = v2;
    memcpy(p, "AS5\x02", 4);
    p += 4;
    for (int k = 0; k < ACID_SLOTS; k++) {
        *p++ = (uint8_t)a.voice[k].sel_type;
        memcpy(p, a.voice[k].knob, 25 * ACID_KNOBS);
        p += 25 * ACID_KNOBS;
    }
    memcpy(p, a.tonal.knob, ACID_TONAL_KNOBS);
    CHECK(acid_synth_import(&b, v2, sizeof v2) == 0);
}

TEST(test_blob_v3_roundtrip)
{
    init2();
    acid_synth_set_knob(&a, ACID_PAGE_LAYER1 + 1, 1, 7);
    acid_synth_set_knob(&a, ACID_PAGE_LAYER1 + 1, 3, 99);
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&a, blob, sizeof blob) == ACID_SYNTH_BLOB);
    CHECK(blob[0] == 'A' && blob[3] == 13);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    CHECK(acid_synth_knob(&b, ACID_PAGE_LAYER1 + 1, 1) == 7 && acid_synth_knob(&b, ACID_PAGE_LAYER1 + 1, 3) == 99);
    CHECK(acid_synth_knob(&b, ACID_PAGE_LAYER1, 1) == ACID_TYPE_OFF);
    blob[3] = 3; // прежняя версия отвергается
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 0);
}

static void load_n(acid_synth_t *s, float load, int n)
{
    for (int i = 0; i < n; i++) {
        acid_synth_set_load(s, load);
    }
}

TEST(test_guard_steps)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0); // ступени 2-3 - только когда есть слои
    load_n(&b, 1.0f, 30);
    CHECK(b.tight == 1); // сначала перкуссия и тарелки
    load_n(&b, 1.0f, ACID_LOAD_STEP);
    CHECK(b.tight == 2); // не помогло - слои на половинной частоте
    CHECK(b.voice[2].half == 0); // слой переходит на своём сэмпле
    acid_synth_render_layer(&b, 0, la, 1);
    CHECK(b.voice[2].half == 1);
    load_n(&b, 1.0f, ACID_LOAD_STEP);
    CHECK(b.tight == 3); // и это не помогло - слои молчат
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 2);
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 1);
    acid_synth_render_layer(&b, 0, la, 1);
    CHECK(b.voice[2].half == 0);
    load_n(&b, 0.5f, ACID_LOAD_CALM);
    CHECK(b.tight == 0);
}

// Слои уже на половинной частоте (Auto-Eco): ступени 2 нечего дать, с 1 сразу на 3.
TEST(test_guard_skips_half_when_knob_on)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    b.auto_half[ACID_SLOTS] = 1; // голос V3 уже понижен Auto-Eco
    load_n(&b, 1.0f, 30 + ACID_LOAD_STEP);
    CHECK(b.tight == 3);
}

// Среднее выше бюджета: урезанием перкуссии не спастись, слои сразу на половинную частоту, без ожидания
// ступени 1. Глушить - только если половинная частота не помогла, после того как среднее успело её увидеть.
TEST(test_guard_jumps_on_overrun)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    load_n(&b, 0.8f, 100);
    int n = 0;
    while (b.tight < 2 && n < 100) {
        acid_synth_set_load(&b, 1.4f);
        n++;
    }
    CHECK(b.tight == 2);
    CHECK(n <= 8);
    load_n(&b, 1.4f, ACID_LOAD_SETTLE - 2);
    CHECK(b.tight == 2);
    load_n(&b, 1.4f, 4);
    CHECK(b.tight == 3);
}

// Половинная частота помогла: среднее ниже порога - на ступени 2 и стоим, без глушения.
TEST(test_guard_half_helps)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    load_n(&b, 1.4f, 20);
    CHECK(b.tight == 2);
    load_n(&b, 0.82f, 10 * ACID_LOAD_CALM);
    CHECK(b.tight == 2);
}

// Слои вернулись и снова перегруз: в следующий раз ждём вдвое дольше, без качелей каждые полсекунды.
TEST(test_guard_backoff)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0); // ступень 2 - только когда есть что глушить
    load_n(&b, 1.4f, 20);
    CHECK(b.tight == 2);
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 1);
    load_n(&b, 1.4f, 20);
    CHECK(b.tight == 2);
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 2); // ждём дольше
    load_n(&b, 0.5f, ACID_LOAD_CALM);
    CHECK(b.tight == 1);
    load_n(&b, 0.5f, 2 * ACID_LOAD_CALM);
    CHECK(b.tight == 0);
    load_n(&b, 1.4f, 20); // после полного успокоения - снова с обычного ожидания
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 1);
}

// Слоёв нет: ступеням 2 и 3 нечего делать, перкуссия возвращается как раньше через 0.5 с.
TEST(test_guard_no_layers_stays_step1)
{
    init2();
    load_n(&a, 1.4f, 100);
    CHECK(a.tight == 1);
    load_n(&a, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(a.tight == 0);
}

// Выход слоя (b минус a) и его худший скачок между соседними сэмплами.
static float layer_jump(float *last_peak)
{
    render2();
    float jump = 0.0f, pk = 0.0f;
    for (int i = 1; i < N; i++) {
        float d0 = lb[i - 1] - la[i - 1], d1 = lb[i] - la[i];
        jump = fabsf(d1 - d0) > jump ? fabsf(d1 - d0) : jump;
        if (i > N - 480) {
            pk = fabsf(d1) > pk ? fabsf(d1) : pk;
        }
    }
    *last_peak = pk;
    return jump;
}

TEST(test_guard_ducks_layers)
{
    init2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 9, 76);
    both_note(4, 1, 45);
    float pk, base = layer_jump(&pk);
    CHECK(pk > 0.05f);
    load_n(&b, 1.0f, 30 + 2 * ACID_LOAD_STEP);
    CHECK(b.tight == 3);
    float j = layer_jump(&pk);
    CHECK(pk == 0.0f);          // слой затих и не считается
    CHECK(j < base + 0.05f);    // без щелчка
    load_n(&b, 0.5f, ACID_LOAD_CALM + 10);
    CHECK(b.tight == 2);
    j = layer_jump(&pk);
    CHECK(pk > 0.05f);          // вернулся
    CHECK(j < base + 0.05f);
}

// Слой включили посреди длинной ноты: он подхватывает её и отпускает вместе с синтом.
TEST(test_layer_on_mid_note)
{
    init2();
    both_note(4, 1, 45);
    render2();
    render2();
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_render_lr(&a, la, ra, 100); // отпускание сразу после включения слоя: время слоя - как у синта
    acid_synth_render_lr(&b, lb, rb, 100);
    CHECK(b.voice[2].nheld == 1 && b.voice[2].held[0] == 45);
    both_note(4, 0, 45);
    CHECK(b.voice[2].nheld == b.voice[0].nheld && b.voice[2].pend_note == b.voice[0].pend_note); // сразу, без дребезга
    for (int k = 0; k < 3; k++) {
        render2();
    }
    CHECK(b.voice[2].nheld == 0);
    CHECK(max_diff() < 1e-3f);
}

TEST(test_flexible_routing_api)
{
    init2();
    CHECK(acid_synth_route(&b, 2) == ACID_ROUTE_LAYER && acid_synth_route_target(&b, 2) == 0);
    CHECK(acid_synth_route(&b, 3) == ACID_ROUTE_LAYER && acid_synth_route_target(&b, 3) == 1);
    acid_synth_take_save(&b);
    acid_synth_set_route(&b, 2, ACID_ROUTE_OWN, 2);
    CHECK(acid_synth_route(&b, 2) == ACID_ROUTE_OWN && acid_synth_route_target(&b, 2) == 2);
    CHECK(acid_synth_take_save(&b) == 1);
    acid_synth_set_route(&b, 2, ACID_ROUTE_OWN, 2);
    CHECK(acid_synth_take_save(&b) == 0);
    acid_synth_set_route(&b, 3, ACID_ROUTE_DUO, 0);
    CHECK(acid_synth_route(&b, 3) == ACID_ROUTE_DUO && acid_synth_route_target(&b, 3) == 0);
    CHECK(acid_synth_take_save(&b) == 1);
    // Цепочки запрещены: цель LAYER/DUO/POLY обязана быть в OWN, и голос не может быть целью себе.
    acid_synth_set_route(&b, 3, ACID_ROUTE_LAYER, 3);
    CHECK(acid_synth_route(&b, 3) == ACID_ROUTE_DUO && acid_synth_route_target(&b, 3) == 0);
    acid_synth_set_route(&b, 1, ACID_ROUTE_LAYER, 3); // V2 -> V4, а V4 не OWN
    CHECK(acid_synth_route(&b, 1) == ACID_ROUTE_OWN);
    // Уход голоса из OWN переводит зависимых в OWN.
    acid_synth_set_route(&b, 0, ACID_ROUTE_LAYER, 1);
    CHECK(acid_synth_route(&b, 0) == ACID_ROUTE_LAYER && acid_synth_route_target(&b, 0) == 1);
    CHECK(acid_synth_route(&b, 2) == ACID_ROUTE_OWN && acid_synth_route_target(&b, 2) == 2);
    // POLY хранится как (mode, target).
    acid_synth_set_route(&b, 2, ACID_ROUTE_POLY, 3);
    CHECK(acid_synth_route(&b, 2) == ACID_ROUTE_POLY && acid_synth_route_target(&b, 2) == 3);
}
TEST(test_route_own_track)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_midi_event_t e = {ACID_MIDI_NOTE_ON, 6, 60, 90};
    acid_synth_midi(&b, &e);
    CHECK(b.voice[2].nheld == 1 && b.voice[0].nheld == 0);
    acid_midi_event_t off = {ACID_MIDI_NOTE_OFF, 6, 60, 0};
    acid_synth_midi(&b, &off);
}

TEST(test_own_track_enable_preserves_held)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_OWN, 2);
    CHECK(acid_synth_route(&b, 2) == ACID_ROUTE_OWN && acid_synth_route_target(&b, 2) == 2);

    // Нота на слоте 0 (канал 4)
    acid_midi_event_t e1 = {ACID_MIDI_NOTE_ON, 4, 45, 90};
    acid_synth_midi(&b, &e1);
    CHECK(b.voice[0].nheld == 1 && b.voice[0].held[0] == 45);

    // Нота на слое 0 через его собственный трек (канал 6)
    acid_midi_event_t e2 = {ACID_MIDI_NOTE_ON, 6, 60, 90};
    acid_synth_midi(&b, &e2);
    CHECK(b.voice[2].nheld == 1 && b.voice[2].held[0] == 60);

    // Слой пока выключен (ACID_TYPE_OFF)
    CHECK(b.voice[2].type == ACID_TYPE_OFF);

    // Включаем слой 0: не должен перезаписывать свои ноты нотами слота 0
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    CHECK(b.voice[2].nheld == 1 && b.voice[2].held[0] == 60);
    CHECK(b.voice[0].nheld == 1 && b.voice[0].held[0] == 45);
}

TEST(test_route_duo)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_DUO, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_midi_event_t e1 = {ACID_MIDI_NOTE_ON, 4, 36, 90};
    acid_synth_midi(&b, &e1);
    acid_midi_event_t e2 = {ACID_MIDI_NOTE_ON, 4, 48, 90};
    acid_synth_midi(&b, &e2);
    CHECK(b.voice[0].nheld == 1 && b.voice[2].nheld == 1);
}

// Роутер: своя дорожка слоя и собственный канал синта не пересекаются, bsp_held ведётся по нотам.
TEST(test_router_own_dispatch)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0); // слой 1 включён: время слоя идёт в рендере
    acid_router_midi_on(&b, 2, 60, 90);
    CHECK(b.voice[2].nheld == 1 && b.voice[2].held[0] == 60);
    CHECK(b.voice[0].nheld == 0 && b.voice[3].nheld == 0);
    CHECK(acid_router_bsp_held(&b, 2, 60) == 1);
    acid_synth_render_lr(&b, lb, rb, N);
    acid_router_midi_off(&b, 2, 60);
    CHECK(b.voice[2].nheld == 0 && b.voice[2].pend_note == -1);
    CHECK(acid_router_bsp_held(&b, 2, 60) == 0);

    acid_router_midi_on(&b, 0, 45, 90);
    CHECK(b.voice[0].nheld == 1 && b.voice[0].held[0] == 45);
    CHECK(b.voice[2].nheld == 0); // своя дорожка слоя не дублирует ноту синта
    CHECK(acid_router_bsp_held(&b, 0, 45) == 1);
    acid_synth_render_lr(&b, lb, rb, N);
    acid_router_midi_off(&b, 0, 45);
    CHECK(b.voice[0].nheld == 0 && acid_router_bsp_held(&b, 0, 45) == 0);
}

// Роутер: LAYER ведёт на указанный синт-цель, а не на свой индекс слоя.
TEST(test_router_layer_target_dispatch)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_LAYER, 1);
    acid_synth_set_route(&b, 3, ACID_ROUTE_LAYER, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1 + 1, 1, 0);
    acid_router_midi_on(&b, 0, 48, 90);
    CHECK(b.voice[0].nheld == 1 && b.voice[1].nheld == 0);
    CHECK(b.voice[2].nheld == 0 && b.voice[3].nheld == 1);
    acid_router_midi_on(&b, 1, 55, 90);
    CHECK(b.voice[1].nheld == 1 && b.voice[0].nheld == 1);
    CHECK(b.voice[2].nheld == 1 && b.voice[3].nheld == 1);
    acid_synth_render_lr(&b, lb, rb, N);
    acid_router_midi_off(&b, 0, 48);
    CHECK(b.voice[0].nheld == 0 && b.voice[1].nheld == 1);
    CHECK(b.voice[2].nheld == 1 && b.voice[3].nheld == 0);
    acid_router_midi_off(&b, 1, 55);
    CHECK(b.voice[1].nheld == 0 && b.voice[2].nheld == 0 && b.voice[3].nheld == 0);
}

// Роутер: DUO чередует голоса по кругу (slot, layer0, layer1), занятые пропускает.
TEST(test_router_duo_alternation)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_DUO, 0);
    acid_synth_set_route(&b, 3, ACID_ROUTE_DUO, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1 + 1, 1, 0);
    CHECK(b.duo_rr[0] == 0 && b.duo_last_voice[0] == -1);

    acid_router_midi_on(&b, 0, 36, 90);
    CHECK(b.voice[0].nheld == 1 && b.voice[2].nheld == 0 && b.voice[3].nheld == 0);
    CHECK(b.duo_rr[0] == 1 && b.duo_last_voice[0] == 0);
    acid_router_midi_on(&b, 0, 48, 90);
    CHECK(b.voice[0].nheld == 1 && b.voice[2].nheld == 1 && b.voice[3].nheld == 0);
    CHECK(b.duo_rr[0] == 2 && b.duo_last_voice[0] == 2);
    acid_router_midi_on(&b, 0, 55, 90);
    CHECK(b.voice[0].nheld == 1 && b.voice[2].nheld == 1 && b.voice[3].nheld == 1);
    CHECK(b.duo_rr[0] == 0 && b.duo_last_voice[0] == 3);
    acid_router_midi_on(&b, 0, 60, 90); // все заняты: берём голос по кругу
    CHECK(b.voice[0].nheld == 2 && b.duo_last_voice[0] == 0 && b.duo_rr[0] == 1);

    acid_synth_render_lr(&b, lb, rb, N);
    acid_router_midi_off(&b, 0, 36);
    acid_router_midi_off(&b, 0, 48);
    acid_router_midi_off(&b, 0, 55);
    acid_router_midi_off(&b, 0, 60);
    CHECK(b.voice[0].nheld == 0 && b.voice[2].nheld == 0 && b.voice[3].nheld == 0);
    for (int i = 0; i < 4; i++) {
        CHECK(b.bsp_held[0][i] == 0);
    }
}

// Отпускание по BSP/секвенсеру и паника снимают ноты во всех маршрутах без залипаний.
TEST(test_router_bsp_held_release_semantics)
{
    init2();
    acid_synth_set_route(&b, 2, ACID_ROUTE_LAYER, 0);
    acid_synth_set_route(&b, 3, ACID_ROUTE_OWN, 3);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&b, ACID_PAGE_LAYER1 + 1, 1, 0);
    acid_router_midi_on(&b, 0, 45, 90);
    acid_router_midi_on(&b, 3, 50, 90);
    CHECK(acid_router_bsp_held(&b, 0, 45) == 1 && acid_router_bsp_held(&b, 3, 50) == 1);
    CHECK(b.voice[0].nheld == 1 && b.voice[2].nheld == 1 && b.voice[3].nheld == 1);
    acid_synth_render_lr(&b, lb, rb, N);
    acid_router_midi_off(&b, 0, 45);
    acid_router_midi_off(&b, 3, 50);
    CHECK(acid_router_bsp_held(&b, 0, 45) == 0 && acid_router_bsp_held(&b, 3, 50) == 0);
    CHECK(b.voice[0].nheld == 0 && b.voice[2].nheld == 0 && b.voice[3].nheld == 0);
    CHECK(b.voice[0].pend_note == -1 && b.voice[2].pend_note == -1 && b.voice[3].pend_note == -1);

    acid_router_midi_on(&b, 1, 52, 90);
    acid_router_notes_off(&b);
    CHECK(b.voice[1].nheld == 0 && b.voice[3].nheld == 0 && acid_router_bsp_held(&b, 1, 52) == 0);
    for (int synth = 0; synth < ACID_SEQ_SYNTHS; synth++) {
        for (int i = 0; i < 4; i++) {
            CHECK(b.bsp_held[synth][i] == 0);
        }
    }
}

// Дрон поднимает ноту на всех четырёх голосах и отпускает её выключением.
TEST(test_router_drone_dispatch)
{
    init2();
    acid_router_set_drone(&b, 1);
    CHECK(b.drone == 1);
    CHECK(b.voice[0].nheld == 1 && b.voice[0].held[0] == ACID_DRONE_NOTE);
    CHECK(b.voice[1].nheld == 1 && b.voice[1].held[0] == ACID_DRONE_NOTE);
    CHECK(b.voice[2].nheld == 1 && b.voice[2].held[0] == ACID_DRONE_NOTE);
    CHECK(b.voice[3].nheld == 1 && b.voice[3].held[0] == ACID_DRONE_NOTE);
    acid_router_set_drone(&b, 0);
    CHECK(b.drone == 0);
    CHECK(b.voice[0].nheld == 0 && b.voice[1].nheld == 0 && b.voice[2].nheld == 0 && b.voice[3].nheld == 0);
}

int main(void)
{
    RUN(test_flexible_routing_api);
    RUN(test_route_own_track);
    RUN(test_own_track_enable_preserves_held);
    RUN(test_route_duo);
    RUN(test_router_own_dispatch);
    RUN(test_router_layer_target_dispatch);
    RUN(test_router_duo_alternation);
    RUN(test_router_bsp_held_release_semantics);
    RUN(test_router_drone_dispatch);
    RUN(test_layer1_rendered_apart);
    RUN(test_layer2_rendered_apart);

    RUN(test_guard_no_layers_stays_step1);
    RUN(test_guard_jumps_on_overrun);
    RUN(test_guard_skips_half_when_knob_on);
    RUN(test_guard_half_helps);
    RUN(test_guard_backoff);
    RUN(test_layer_on_mid_note);
    RUN(test_guard_steps);
    RUN(test_guard_ducks_layers);
    RUN(test_layer_off_by_default);
    RUN(test_layer_plays_parent_notes);
    RUN(test_layer_type_switch_no_click);
    RUN(test_layer_gain_fx13);
    RUN(test_layer_follows_tonal);
    RUN(test_layer_knob_page_readback);
    RUN(test_blob_v2_imported);
    RUN(test_blob_v3_roundtrip);
    TEST_MAIN_END();
}

