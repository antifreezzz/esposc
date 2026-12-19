#include "acid_sched.h"

// Измеренная стоимость типов синтеза на ESP32-S3 (мкс на блок 96 сэмплов): 303 и 24 модели Plaits.
const uint16_t PLAITS_COST_US[24] = {334, 245, 326, 316, 319, 392, 292, 149, 178, 179, 214, 266,
                                     314, 311, 297, 111, 239, 174, 325, 344, 537, 213, 211, 132};

int acid_sched_slot_cost_us(const acid_voice_t *v)
{
    int t = v->sel_type;
    if (t < 0 || t >= ACID_TYPES) {
        return 0;
    }
    if (t == ACID_TYPE_POLY_VA || t == ACID_TYPE_POLY_EP) {
        return 0; // заглушки до 4b/4c: движок молчит
    }
    int c = t == 0 ? ACID_303_COST_US : t == ACID_TYPE_PETRI ? PETRI_COST_US : t == ACID_TYPE_DRAW ? DRAW_COST_US
                                                                                      : PLAITS_COST_US[t - 1];
    int drv = (t == v->type) ? (v->drv.drive > 0) : (v->knob[t][DRIVE_ENC] != KNOB_NONE && v->knob[t][DRIVE_ENC] > 0);
    return c + (drv ? DRIVE_COST_US : 0);
}

// Приоритет защиты качества V3/V4: своя дорожка > DUO > POLY > слой, при равной роли V3 выше V4.
int acid_sched_layer_prio(const acid_synth_t *s, int k)
{
    int m = s->route[ACID_SLOTS + k].mode;
    int role = m == ACID_ROUTE_OWN ? 4 : m == ACID_ROUTE_DUO ? 2 : m == ACID_ROUTE_POLY ? 1 : 0;
    return role + (k == 0 ? 1 : 0);
}

void acid_sched_auto_eco(acid_synth_t *s)
{
    int c2 = acid_sched_slot_cost_us(&s->voice[1]);
    int c[ACID_SLOTS] = {acid_sched_slot_cost_us(&s->voice[ACID_SLOTS]), acid_sched_slot_cost_us(&s->voice[ACID_SLOTS + 1])};
    int lo = acid_sched_layer_prio(s, 0) <= acid_sched_layer_prio(s, 1) ? 0 : 1, hi = 1 - lo;
    uint8_t h[ACID_SLOTS] = {0, 0};
    int sum = c2 + c[0] + c[1];
    if (sum > ACID_CORE0_ECO_US && c[lo] > 0) {
        h[lo] = 1;
        sum -= c[lo] / 2;
    }
    if (sum > ACID_CORE0_ECO_US && c[hi] > 0) {
        h[hi] = 1;
    }
    s->auto_half[0] = h[0];
    s->auto_half[1] = h[1];
}

// Раскладка по ядрам: перебираем, что снять с нагруженного ядра, и берём вариант с меньшим худшим ядром.
// Буферы ударки (512 Б на кусок) читает смесь на ядре 1: если ударку унести на ядро 0, эти строки кэша
// едут между ядрами каждый кусок, и это дороже самой ударки (замер: stress +61 мкс на блок). Слои, наоборот,
// на ядре 1 только выигрывают: их буфер читает то же ядро.
#define ACID_SPLIT_MARGIN 12    // мкс за кусок: смена раскладки должна выигрывать заметно
#define ACID_SPLIT_DRUM_MOVE 50 // мкс за кусок: перенос буферов ударки на другое ядро

acid_split_t acid_split_choose(const acid_split_cost_t *c)
{
    const acid_split_t base = {0, 0, 0};
    // Ядро 0 просыпается только после фазы событий на ядре 1, поэтому в его время входит и ev.
    int c1_base = c->ev + c->v1 + c->fx + c->drums;
    int c0_base = c->ev + c->side + c->rev + c->slot1 + c->layer0 + c->layer1;
    int base_max = c1_base > c0_base ? c1_base : c0_base;
    acid_split_t best = base;
    int best_max = 0;
    int have = 0;
    for (int v = 1; v < 8; v++) {
        acid_split_t p = {(int8_t)(v & 1), (int8_t)((v >> 1) & 1), (int8_t)((v >> 2) & 1)};
        int c1 = c->ev + c->v1 + c->fx + (p.drums_c0 ? ACID_SPLIT_DRUM_MOVE : c->drums) +
                 (p.layer0_c1 ? c->layer0 : 0) + (p.layer1_c1 ? c->layer1 : 0);
        int c0 = c->ev + c->side + c->rev + c->slot1 + (p.layer0_c1 ? 0 : c->layer0) +
                 (p.layer1_c1 ? 0 : c->layer1) + (p.drums_c0 ? c->drums : 0);
        int m = c0 > c1 ? c0 : c1;
        if (!have || m < best_max) {
            best_max = m;
            best = p;
            have = 1;
        }
    }
    // Смена владельца участка должна выигрывать заметно, иначе остаёмся на базовой раскладке.
    return best_max + ACID_SPLIT_MARGIN <= base_max ? best : base;
}
