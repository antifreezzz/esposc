#include "acid_sched.h"

#include <string.h>

// Измеренная стоимость типов синтеза на ESP32-S3 (мкс на блок 96 сэмплов): 303 и 24 модели Plaits.
const uint16_t PLAITS_COST_US[24] = {334, 245, 326, 316, 319, 392, 292, 149, 178, 179, 214, 266,
                                     314, 311, 297, 111, 239, 174, 325, 344, 537, 213, 211, 132};

int acid_sched_slot_cost_us(const acid_voice_t *v)
{
    int t = v->sel_type;
    if (t < 0 || t >= ACID_TYPES) {
        return 0;
    }
    int c = t == 0 ? ACID_303_COST_US
            : t == ACID_TYPE_PETRI ? PETRI_COST_US
            : t == ACID_TYPE_DRAW ? DRAW_COST_US
            : t == ACID_TYPE_POLY_VA ? POLY_VA_COST_US
            : t == ACID_TYPE_POLY_EP ? POLY_EP_COST_US
                                    : PLAITS_COST_US[t - 1];
    int drv = (t == v->type) ? (v->drv.drive > 0) : (v->knob[t][DRIVE_ENC] != KNOB_NONE && v->knob[t][DRIVE_ENC] > 0);
    return c + (drv ? DRIVE_COST_US : 0);
}

// Пересчет цены блока 96 сэмплов 48 кГц в цену куска 32 сэмпла (округление к ближайшему).
int acid_sched_table_chunk_us(const acid_voice_t *v)
{
    return (acid_sched_slot_cost_us(v) + 1) / 3;
}

// Приоритет слоёв V3/V4 (k = 0/1): своя дорожка > DUO > POLY > LAYER, при равной роли V3 выше V4.
int acid_sched_layer_prio(const acid_synth_t *s, int k)
{
    int m = s->route[ACID_SLOTS + k].mode;
    int role = m == ACID_ROUTE_OWN ? 4 : m == ACID_ROUTE_DUO ? 2 : m == ACID_ROUTE_POLY ? 1 : 0;
    return role + (k == 0 ? 1 : 0);
}

#define ACID_SPLIT_MARGIN 12 // мкс за кусок: смена раскладки должна выигрывать заметно

// Критический путь раскладки: ядро 1 просыпается на событиях, поэтому ev входит в оба пути.
static int split_crit(const acid_sched_cost_t *c, const int eff[ACID_VOICES], const acid_split_t *p)
{
    int w0 = c->side + (p->drums_core == 0 ? c->drums : 0);
    int w1 = c->fx + c->rev + (p->drums_core == 1 ? c->drums : 0);
    for (int k = 0; k < ACID_VOICES; k++) {
        if (p->voice_core[k] == 0) {
            w0 += eff[k];
        } else {
            w1 += eff[k];
        }
    }
    return c->ev + (w0 > w1 ? w0 : w1);
}

static const acid_split_t SPLIT_BASE = {{1, 0, 0, 0}, 1};

// Размещение на ядре 1 задаётся маской голосов и битом ударки. Один раз считаем суммы
// подмножеств. Сохраняем исходный порядок обхода и предпочтение SPLIT_BASE при равенстве.
static int split_min_crit(const acid_sched_cost_t *c, const int eff[ACID_VOICES], acid_split_t *out)
{
    enum { MASKS = 1 << ACID_VOICES };
    int sum[MASKS];
    sum[0] = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        int bit = 1 << k;
        for (int i = 0; i < bit; i++) sum[bit + i] = sum[i] + eff[k];
    }
    int best = split_crit(c, eff, &SPLIT_BASE) - c->ev;
    int mask = 1, drums = 1;
    int all0 = c->side + sum[MASKS - 1];
    int fixed1 = c->fx + c->rev;
    for (int i = 0; i < MASKS; i++) {
        int w0 = all0 - sum[i], w1 = fixed1 + sum[i];
        // Ударка выгоднее на менее занятом ядре. При равенстве выбираем ядро 0.
        int d = w0 > w1 && c->drums > 0;
        if (d) w1 += c->drums;
        else w0 += c->drums;
        int crit = w0 > w1 ? w0 : w1;
        if (crit < best) {
            best = crit;
            mask = i;
            drums = d;
        }
    }
    if (out) {
        for (int k = 0; k < ACID_VOICES; k++) out->voice_core[k] = (mask >> k) & 1;
        out->drums_core = drums;
    }
    return c->ev + best;
}

// После отпускания цена хвоста уже видна в замере. Выбранный тип сам
// по себе не повод бронировать весь бюджет (особенно для POLY на 6 нот).
static int reserve_us(const acid_voice_t *v)
{
    if (!v->nheld && v->pend_note < 0 && !v->fade && !v->switch_pending) return 0;
    int price = acid_sched_table_chunk_us(v);
    if (v->type == v->sel_type && (v->type == ACID_TYPE_POLY_VA || v->type == ACID_TYPE_POLY_EP)) {
        int n = v->type == ACID_TYPE_POLY_VA ? acid_poly_va_voices_active(&v->poly.va)
                                             : acid_poly_ep_voices_active(&v->poly.ep);
        // Плата: ~90 мкс за первую ноту, до 65 за каждую следующую, блок 96.
        if (n > 0 && n < 6) price = (100 + 65 * (n - 1) + (v->drv.drive ? DRIVE_COST_US : 0) + 1) / 3;
    }
    // S3, мкс за 32: LP24 на сумме +12, FAT/DIODE +23..25.
    // На 303 и PETRI они заменяют штатную лестницу.
    int filter = v->shape.raw[SH_FILTER];
    if (filter) {
        int replaces = v->sel_type == 0 || v->sel_type == ACID_TYPE_PETRI;
        if (filter >= SH_LADDER) price += replaces ? 12 : 26;
        else if (!replaces) price += 14;
    }
    return price;
}

// Цена голоса для планировщика: max(измеренной, табличной) на note-on/активном движке.
static int voice_sched_cost(const acid_synth_t *s, int k, int measured)
{
    int cost = measured;
    if (s) {
        const acid_voice_t *v = &s->voice[k];
        int tc = reserve_us(v);
        if (tc) {
            if (v->half || (k < ACID_VOICES && s->auto_half[k])) {
                tc = (tc + 1) / 2;
            }
            if (tc > cost) {
                cost = tc;
            }
        }
    }
    return cost;
}

acid_split_t acid_sched_choose(const acid_synth_t *s, const acid_sched_cost_t *c)
{
    int eff[ACID_VOICES];
    for (int k = 0; k < ACID_VOICES; k++) {
        eff[k] = voice_sched_cost(s, k, c->voice_us[k]);
    }
    acid_split_t best;
    int best_crit = split_min_crit(c, eff, &best);
    int base_crit = split_crit(c, eff, &SPLIT_BASE);
    // Смена владельца должна выигрывать заметно, иначе остаёмся на базовой раскладке.
    return best_crit + ACID_SPLIT_MARGIN <= base_crit ? best : SPLIT_BASE;
}

// Единицы Auto-Eco: одиночный голос или вся POLY-группа (лидер + ведомые) целиком.
typedef struct {
    int mask;
    int role; // 0 LAYER, 1 DUO, 2 POLY, 3 OWN: чем меньше, тем раньше уходит на 24 кГц
    int cost;
} eco_unit_t;

static int role_of(acid_synth_t *s, int k)
{
    int m = s->route[k].mode;
    return m == ACID_ROUTE_OWN ? 3 : m == ACID_ROUTE_POLY ? 2 : m == ACID_ROUTE_DUO ? 1 : 0;
}

static int build_units(acid_synth_t *s, const int cost48[ACID_VOICES], eco_unit_t units[ACID_VOICES])
{
    int used = 0, n = 0;
    for (int l = 0; l < ACID_VOICES; l++) {
        if (s->route[l].mode != ACID_ROUTE_OWN) {
            continue;
        }
        int mask = 0;
        for (int k = 0; k < ACID_VOICES; k++) {
            if (k != l && s->route[k].mode == ACID_ROUTE_POLY && s->route[k].target == l) {
                mask |= 1 << k;
            }
        }
        if (!mask) {
            continue;
        }
        mask |= 1 << l;
        int cost = 0;
        for (int k = 0; k < ACID_VOICES; k++) {
            if (mask & (1 << k)) {
                cost += cost48[k];
            }
        }
        units[n++] = (eco_unit_t){mask, 2, cost}; // лидер с ведомыми POLY целиком - роль POLY
        used |= mask;
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (used & (1 << k)) {
            continue;
        }
        units[n++] = (eco_unit_t){1 << k, role_of(s, k), cost48[k]};
    }
    // Сортировка: сначала низкий приоритет (LAYER -> DUO -> POLY -> OWN), среди равных - дороже.
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            int swap = units[j].role < units[i].role ||
                       (units[j].role == units[i].role && units[j].cost > units[i].cost);
            if (swap) {
                eco_unit_t t = units[i];
                units[i] = units[j];
                units[j] = t;
            }
        }
    }
    return n;
}

static int eco_pred(const acid_sched_cost_t *c, const int cost48[ACID_VOICES], int mask)
{
    int eff[ACID_VOICES];
    for (int k = 0; k < ACID_VOICES; k++) {
        int v = cost48[k];
        if (mask & (1 << k)) {
            v = (v + 1) / 2;
        }
        eff[k] = v;
    }
    return split_min_crit(c, eff, NULL);
}

void acid_sched_auto_eco(acid_synth_t *s)
{
    // Цена голоса в эквиваленте 48 кГц: измерение на половинной частоте вдвое ниже -> * 2.
    int cost48[ACID_VOICES];
    int mask = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        int t = reserve_us(&s->voice[k]);
        int meas = s->sched_us[k];
        int m48 = s->auto_half[k] ? meas * 2 : meas;
        cost48[k] = t > m48 ? t : m48;
        if (s->auto_half[k]) {
            mask |= 1 << k;
        }
    }
    acid_sched_cost_t c = {
        .drums = s->sched_drums_us,
        .side = s->sched_side_us,
        .rev = s->sched_rev_us,
        .ev = s->sched_ev_us,
        .fx = s->sched_fx_us,
    };
    int pred = eco_pred(&c, cost48, mask);
    if (!mask && pred <= ACID_ECO_HIGH_US) {
        s->eco_calm = 0;
        return;
    }
    eco_unit_t units[ACID_VOICES];
    int n = build_units(s, cost48, units);
    int old = mask;
    if (pred > ACID_ECO_HIGH_US) {
        for (int i = 0; i < n; i++) {
            // Почти спящий слот не окупит переключение частоты.
            if (units[i].cost <= 6 || (units[i].mask & ~mask) == 0) {
                continue;
            }
            mask |= units[i].mask;
            if (eco_pred(&c, cost48, mask) <= ACID_ECO_HIGH_US) {
                break;
            }
        }
        if (mask != old) {
            s->eco_calm = 0;
        }
    } else if (mask != 0) {
        // Гистерезис: возврат на 48 кГц только после удержания ниже ACID_ECO_LOW_US и одним голосом/группой.
        int restore = -1;
        for (int i = n - 1; i >= 0; i--) {
            if ((units[i].mask & mask) == 0) {
                continue;
            }
            int cand = mask & ~units[i].mask;
            if (eco_pred(&c, cost48, cand) <= ACID_ECO_LOW_US) {
                restore = i;
                break;
            }
        }
        if (restore < 0) {
            s->eco_calm = 0;
        } else if (s->eco_calm < 0xFFFF) {
            s->eco_calm++;
            if (s->eco_calm >= ACID_ECO_HOLD) {
                mask &= ~units[restore].mask;
                s->eco_calm = 0;
            }
        }
    } else {
        s->eco_calm = 0;
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        s->auto_half[k] = (uint8_t)((mask >> k) & 1);
    }
}
