#include "acid_link.h"

#include <string.h>

#include "pl_mix.h"
#include "pl_proto.h"

_Static_assert(ACID_LINK_PAGES == PL_VIEW_PAGES, "view pages match between synth and panel");

#define POS_NONE 0xFF
#define TYPE_ENC 1 // энкодер 2 на страницах синтов - тип синтеза
#define PAGE_SYNTH1 6

void acid_link_init(acid_link_t *l)
{
    memset(l->bsp_pos, POS_NONE, sizeof l->bsp_pos);
    memset(l->held, 0, sizeof l->held);
    l->demo_muted = 0;
    l->snapshot_due = 0;
    l->user = -1;
    l->mix = -1;
    l->mod_page = -1;
    l->npend = l->pend_at = 0;
    l->custom_due = 0;
    l->mod_due = 0;
    l->step_n = 0;
    memset(l->defer_st, 0, sizeof l->defer_st);
    l->dq_head = l->dq_n = 0;
    l->seq = NULL;
    l->hold_synth = l->hold_pat = 0;
    l->hold_step = -1;
    l->lock_head = l->lock_n = l->seq_save = 0;
}

void acid_link_use_custom(acid_link_t *l, acid_custom_t *c)
{
    l->custom = c;
    l->user = -1;
}

void acid_link_use_mod(acid_link_t *l, acid_mod_t *m)
{
    l->mod = m;
    l->mod_page = -1;
}

void acid_link_use_seq(acid_link_t *l, acid_seq_t *q)
{
    l->seq = q;
}

void acid_link_seq_hold(acid_link_t *l, int synth, int pat, int step)
{
    if (synth < 0 || synth >= ACID_SEQ_SYNTHS || pat < 0 || pat >= ACID_SEQ_PATS || step < 0 || step >= ACID_SEQ_STEPS) {
        l->hold_step = -1;
        return;
    }
    l->hold_synth = (uint8_t)synth;
    l->hold_pat = (uint8_t)pat;
    l->hold_step = (uint8_t)step;
}

int acid_link_lock_take(acid_link_t *l, uint8_t *synth, uint8_t *pat, uint8_t *step, uint8_t *enc, uint8_t *val)
{
    if (!l->lock_n) {
        return 0;
    }
    acid_link_lock_ev_t ev = l->lock_q[l->lock_head];
    l->lock_head = (uint8_t)((l->lock_head + 1) % ACID_LINK_LOCKS);
    l->lock_n--;
    if (synth) *synth = ev.synth;
    if (pat) *pat = ev.pat;
    if (step) *step = ev.step;
    if (enc) *enc = ev.enc;
    if (val) *val = ev.val;
    return 1;
}

int acid_link_take_seq_save(acid_link_t *l)
{
    int r = l->seq_save;
    l->seq_save = 0;
    return r;
}

int acid_link_take(acid_link_t *l, acid_link_ev_t *out)
{
    if (l->pend_at >= l->npend) {
        return 0;
    }
    *out = l->pend[l->pend_at++];
    return 1;
}

int acid_link_page(const acid_link_t *l, const acid_synth_t *s)
{
    if (l->mod_page >= 0) {
        return ACID_PAGE_MOD1 + l->mod_page;
    }
    return l->mix >= 0 ? l->mix : l->user >= 0 ? ACID_USER_FIRST + l->user : s->page;
}

int acid_link_custom_edit(acid_link_t *l, int up, int enc, int idx, int page, int tenc, int lo, int hi)
{
    if (!l->custom || up < 0 || up >= ACID_USER_PAGES) {
        return 0;
    }
    int ok = acid_custom_edit(l->custom, up, enc, idx, page, tenc, lo, hi);
    l->custom_due |= (uint8_t)(1 << up); // и при отказе: у панели устаревшая картина, ей нужна правда
    return ok;
}

int acid_link_mod_edit(acid_link_t *l, const acid_synth_t *s, int k, int idx, int page, int enc)
{
    if (!l->mod || k < 0 || k >= ACID_MODS) {
        return 0;
    }
    l->mod_due |= (uint8_t)(1 << k); // и при отказе: панели нужна правда
    if (page != ACID_MOD_NONE && !acid_synth_knob_smooth(s, page, enc)) {
        return 0;
    }
    return acid_mod_target(l->mod, k, idx, page, enc);
}

static int is_user(const acid_link_t *l, int page)
{
    return l->custom && page >= ACID_USER_FIRST && page < ACID_USER_FIRST + ACID_USER_PAGES;
}

static int is_mod(const acid_link_t *l, int page)
{
    return l->mod && page >= ACID_PAGE_MOD1 && page < ACID_PAGE_MOD1 + ACID_MODS;
}

static int enc_of(int cc)
{
    for (int i = 0; i < ACID_KNOBS; i++) {
        if (acid_bsp_enc_cc[i] == cc) {
            return i;
        }
    }
    return -1;
}

static void type_check(acid_link_t *l, int page, int enc)
{
    if (enc == TYPE_ENC && (page == PAGE_SYNTH1 || page == PAGE_SYNTH1 + 1 || page == ACID_PAGE_LAYER1 ||
                            page == ACID_PAGE_LAYER1 + 1)) {
        l->snapshot_due = 1; // у каждого типа своя память ручек: вся страница новая
    }
}

// Значение ручки как на экране: у модулятора - его ручка, у своей страницы - значение слота.
static int is_sub(int page)
{
    return page == ACID_PAGE_REVERB || page == ACID_PAGE_PITCH || pl_is_shape(page);
}

static int knob_of(const acid_link_t *l, const acid_synth_t *s, int page, int enc)
{
    if (is_sub(page)) {
        return acid_synth_knob(s, page, enc);
    }
    if (page >= ACID_PAGE_MOD1) {
        return acid_mod_knob(l->mod, page - ACID_PAGE_MOD1, enc);
    }
    if (page >= ACID_USER_FIRST) {
        return acid_custom_value(l->custom, s, page - ACID_USER_FIRST, enc);
    }
    return acid_synth_user_knob(s, page, enc);
}

static int report(const acid_link_t *l, const acid_synth_t *s, int page, int enc, int src, acid_link_ev_t *out)
{
    *out = (acid_link_ev_t){
        .page = (uint8_t)page,
        .enc = (uint8_t)enc,
        .value = (uint8_t)knob_of(l, s, page, enc),
        .src = (uint8_t)src,
        .bsp_pos = l->bsp_pos[enc],
        .held = l->held[page][enc],
    };
    return 1;
}

static void defer_put(acid_link_t *l, int page, int enc, int v)
{
    int k = page * ACID_KNOBS + enc;
    if (l->defer_st[k] == 0) {
        l->defer_q[(l->dq_head + l->dq_n++) % ACID_LINK_DEFER] = (uint8_t)k;
    }
    l->defer_st[k] = 1;
    l->defer_v[k] = (uint8_t)v;
}

// Прямая правка ручки новее отложенной цели макро.
static void defer_cancel(acid_link_t *l, int page, int enc)
{
    int k = page * ACID_KNOBS + enc;
    if (page < ACID_PAGES && l->defer_st[k] == 1) {
        l->defer_st[k] = 2;
    }
}

// Слот своей страницы: псевдоним - прямо в цель (событие цели в pend), макро - своё значение сразу,
// цели в очередь шага связки.
static void user_apply(acid_link_t *l, acid_synth_t *s, int up, int enc, int v)
{
    acid_custom_t *c = l->custom;
    l->npend = l->pend_at = 0;
    int n = acid_custom_count(c, up, enc);
    if (acid_custom_is_alias(c, up, enc)) {
        const acid_target_t *t = &c->t[up][enc][0];
        defer_cancel(l, t->page, t->enc);
        acid_synth_set_knob(s, t->page, t->enc, v);
        // Цель - отражение поворота слота, не поворот на её странице: всплывашка остаётся за слотом.
        report(l, s, t->page, t->enc, ACID_SRC_PANEL, &l->pend[l->npend++]);
        return;
    }
    c->val[up][enc] = (uint8_t)v;
    c->save = 1;
    for (int i = 0; i < n; i++) {
        const acid_target_t *t = &c->t[up][enc][i];
        defer_put(l, t->page, t->enc, acid_custom_map(t, v));
    }
}

int acid_link_step(acid_link_t *l, acid_synth_t *s, acid_link_ev_t *out)
{
    l->npend = l->pend_at = 0;
    int got = 0;
    while (l->dq_n > 0 && got < ACID_LINK_PER_CHUNK) {
        int k = l->defer_q[l->dq_head];
        l->dq_head = (l->dq_head + 1) % ACID_LINK_DEFER;
        l->dq_n--;
        int st = l->defer_st[k];
        l->defer_st[k] = 0;
        if (st != 1) {
            continue;
        }
        int page = k / ACID_KNOBS, enc = k % ACID_KNOBS;
        acid_synth_set_knob(s, page, enc, l->defer_v[k]);
        report(l, s, page, enc, ACID_SRC_PANEL, got ? &l->pend[l->npend++] : out);
        got++;
    }
    l->step_n = got;
    return got > 0;
}

// Энкодер BSP на вкладке MIX: слот ведёт на штатную ручку, подхват - по ней, событие панели - её же
// (позиция BSP - энкодера слота).
static int mix_midi(acid_link_t *l, acid_synth_t *s, int enc, int v, int src, acid_link_ev_t *out)
{
    int page, tenc, prev = l->bsp_pos[enc], type = 0, route = 0;
    if (src == ACID_SRC_BSP) {
        l->bsp_pos[enc] = (uint8_t)v;
    }
    int voice = l->mix == PL_PAGE_MIX_V1   ? 0
                : l->mix == PL_PAGE_MIX_V2 ? 1
                : l->mix == PL_PAGE_MIX_V3 ? 2
                : l->mix == PL_PAGE_MIX_V4 ? 3
                                           : -1;
    if (voice >= 0) {
        int sp = voice < 2 ? PAGE_SYNTH1 + voice : ACID_PAGE_LAYER1 + voice - 2;
        type = acid_synth_knob(s, sp, TYPE_ENC);
        route = acid_synth_route(s, voice);
    }
    if (!pl_mix_target_route(l->mix, enc, type, route, &page, &tenc)) {
        return 0;
    }
    int go = 1;
    if (src == ACID_SRC_BSP && l->held[page][tenc]) {
        int target = acid_synth_user_knob(s, page, tenc);
        go = prev != POS_NONE && (prev - target) * (v - target) <= 0; // дошёл до значения ручки
        l->held[page][tenc] = (uint8_t)!go;
    }
    if (go) {
        defer_cancel(l, page, tenc);
        acid_synth_set_knob(s, page, tenc, v);
    }
    report(l, s, page, tenc, src, out);
    out->bsp_pos = l->bsp_pos[enc];
    return 1;
}

int acid_link_set_lock(acid_link_t *l, int enc, int val)
{
    if (!l->seq || l->hold_step < 0) return 0;
    if (acid_seq_set_lock(l->seq, l->hold_synth, l->hold_pat, l->hold_step, enc, val)) {
        l->seq_save = 1;
        acid_link_lock_ev_t item = {l->hold_synth, l->hold_pat, (uint8_t)l->hold_step, (uint8_t)enc, val};
        int found = -1;
        for (int i = 0; i < l->lock_n; i++) {
            int idx = (l->lock_head + i) % ACID_LINK_LOCKS;
            const acid_link_lock_ev_t *q = &l->lock_q[idx];
            if (q->synth == item.synth && q->pat == item.pat && q->step == item.step && q->enc == item.enc) {
                found = idx;
                break;
            }
        }
        if (found >= 0) {
            l->lock_q[found].val = item.val;
        } else {
            if (l->lock_n == ACID_LINK_LOCKS) {
                l->lock_head = (uint8_t)((l->lock_head + 1) % ACID_LINK_LOCKS);
                l->lock_n--;
            }
            l->lock_q[(l->lock_head + l->lock_n) % ACID_LINK_LOCKS] = item;
            l->lock_n++;
        }
        return 1;
    }
    return 0;
}

int acid_link_midi(acid_link_t *l, acid_synth_t *s, const acid_midi_event_t *ev, int src, acid_link_ev_t *out)
{
    int enc = ev->type == ACID_MIDI_CC ? enc_of(ev->d1) : -1;
    l->npend = l->pend_at = 0;
    if ((ev->type == ACID_MIDI_CC || ev->type == ACID_MIDI_KNOB) && src == ACID_SRC_DEMO && l->demo_muted) {
        return 0;
    }
    if (ev->type == ACID_MIDI_KNOB) {
        acid_synth_midi(s, ev);
        return report(l, s, ev->ch, ev->d1, src, out); // панели - как поворот ручки на её странице
    }
    if (src == ACID_SRC_BSP && ev->type == ACID_MIDI_CC && enc >= 2 && l->hold_step >= 0 && l->seq) {
        int tpage = l->hold_synth < 2 ? PAGE_SYNTH1 + l->hold_synth : ACID_PAGE_LAYER1 + l->hold_synth - 2;
        l->bsp_pos[enc] = ev->d2;
        if (ev->d2 != acid_synth_user_knob(s, tpage, enc)) {
            l->held[tpage][enc] = 1; // ручка на BSP ушла от базы: ждём подхвата после выхода из шага
        }
        acid_link_set_lock(l, enc, ev->d2);
        return report(l, s, tpage, enc, ACID_SRC_PANEL, out);
    }
    if (enc < 0) {
        acid_synth_midi(s, ev);
        return 0;
    }
    if (enc == 0) {
        acid_synth_midi(s, ev);
        int p = acid_page_from_bsp(ev->d2); // на экране BSP свои номера страниц
        if (is_mod(l, p)) {
            l->user = l->mix = -1;
            l->mod_page = p - ACID_PAGE_MOD1;
            if (src == ACID_SRC_BSP) l->hold_step = -1;
            *out = (acid_link_ev_t){.page = (uint8_t)p, .enc = 0, .value = (uint8_t)p, .src = (uint8_t)src};
            return 1;
        }
        if (is_user(l, p)) {
            l->mix = l->mod_page = -1;
            l->user = p - ACID_USER_FIRST; // синт её проигнорировал, штатная s->page прежняя
            if (src == ACID_SRC_BSP) l->hold_step = -1;
            *out = (acid_link_ev_t){.page = (uint8_t)p, .enc = 0, .value = (uint8_t)p, .src = (uint8_t)src};
            return 1;
        }
        if (p < 0 || p >= ACID_PAGES) {
            return 0; // не страница: синт её проигнорировал, экран не дёргаем
        }
        l->user = l->mix = l->mod_page = -1;
        if (src == ACID_SRC_BSP) l->hold_step = -1;
        *out = (acid_link_ev_t){.page = (uint8_t)s->page, .enc = 0, .value = (uint8_t)s->page, .src = (uint8_t)src};
        return 1;
    }
    if (l->mix >= 0) {
        return mix_midi(l, s, enc, ev->d2, src, out);
    }
    int page = acid_link_page(l, s);
    if (src == ACID_SRC_BSP) {
        int prev = l->bsp_pos[enc], v = ev->d2;
        l->bsp_pos[enc] = (uint8_t)v;
        if (l->held[page][enc]) {
            int target = knob_of(l, s, page, enc);
            if (prev == POS_NONE || (prev - target) * (v - target) > 0) {
                return report(l, s, page, enc, src, out); // ещё не дошёл: BSP молчит
            }
            l->held[page][enc] = 0;
        }
    }
    if (l->mod_page >= 0) {
        acid_mod_set(l->mod, l->mod_page, enc, ev->d2);
        return report(l, s, page, enc, src, out);
    }
    if (l->user >= 0) {
        user_apply(l, s, l->user, enc, ev->d2);
        return report(l, s, page, enc, src, out);
    }
    defer_cancel(l, page, enc);
    acid_synth_midi(s, ev);
    type_check(l, page, enc);
    return report(l, s, page, enc, src, out);
}

// Размер группы меняется в фазе событий одной командой. При отдельном SET
// выключение ведомого могло попасть раньше смены маршрута и выключить лидера.
int acid_link_poly_size(acid_synth_t *s, int leader, int count)
{
    if (count < 1) return 0;
    pl_voice_route_t route[PL_VOICES];
    uint8_t types[PL_VOICES];
    for (int k = 0; k < PL_VOICES; k++) {
        route[k] = (pl_voice_route_t){s->route[k].mode, s->route[k].target};
        types[k] = s->voice[k].sel_type;
    }
    int want = pl_poly_plan(route, types, leader, count);
    if (want < 0) return 0;
    int was = pl_poly_plan(route, types, leader, 0);
    for (int k = 0; k < PL_VOICES; k++) {
        if (!((was ^ want) & (1 << k))) continue;
        if (want & (1 << k)) acid_synth_set_route(s, k, ACID_ROUTE_POLY, leader);
        else {
            acid_synth_set_route(s, k, ACID_ROUTE_OWN, k);
            acid_synth_set_knob(s, k < 2 ? PAGE_SYNTH1 + k : ACID_PAGE_LAYER1 + k - 2, TYPE_ENC, ACID_TYPE_OFF);
        }
    }
    return 1;
}

int acid_link_panel_set(acid_link_t *l, acid_synth_t *s, int page, int enc, int v, acid_link_ev_t *out)
{
    if ((pl_is_shape(page) && !pl_shape_ok(enc, v)) || page < 0 ||
        (page >= ACID_PAGES && !is_sub(page) && !is_user(l, page) && !is_mod(l, page)) || enc <= 0 ||
        enc >= ACID_KNOBS || (page == ACID_PAGE_REVERB && enc > ACID_REVERB_KNOBS) ||
        (page == ACID_PAGE_PITCH && enc > ACID_PITCH_KNOBS) || v < 0 || v > 127) {
        return 0;
    }
    if (is_sub(page)) {
        l->npend = l->pend_at = 0;
        acid_synth_set_knob(s, page, enc, v);
    } else if (is_mod(l, page)) {
        l->npend = l->pend_at = 0;
        if (!acid_mod_set(l->mod, page - ACID_PAGE_MOD1, enc, v)) {
            return 0;
        }
    } else if (is_user(l, page)) {
        user_apply(l, s, page - ACID_USER_FIRST, enc, v);
    } else {
        l->npend = l->pend_at = 0;
        defer_cancel(l, page, enc);
        acid_synth_set_knob(s, page, enc, v);
    }
    l->held[page][enc] = 1;
    l->demo_muted = 1; // в live демо нет, флаг ни на что не влияет
    type_check(l, page, enc);
    return report(l, s, page, enc, ACID_SRC_PANEL, out);
}

int acid_link_panel_page(acid_link_t *l, acid_synth_t *s, int page, acid_link_ev_t *out)
{
    if (is_sub(page)) {
        return 0; // подэкраны не назначают ручки BSP
    }
    if (is_mod(l, page)) {
        l->mod_page = page - ACID_PAGE_MOD1;
        l->user = l->mix = -1;
        *out = (acid_link_ev_t){.page = (uint8_t)page, .enc = 0, .value = (uint8_t)page, .src = ACID_SRC_PANEL};
        return 1;
    }
    if (pl_mix_is(page)) {
        l->mix = page;
        l->user = l->mod_page = -1;
        *out = (acid_link_ev_t){.page = (uint8_t)page, .enc = 0, .value = (uint8_t)page, .src = ACID_SRC_PANEL};
        return 1;
    }
    if (is_user(l, page)) {
        l->user = page - ACID_USER_FIRST;
        l->mix = l->mod_page = -1;
        *out = (acid_link_ev_t){.page = (uint8_t)page, .enc = 0, .value = (uint8_t)page, .src = ACID_SRC_PANEL};
        return 1;
    }
    if (page < 0 || page >= ACID_PAGES) {
        return 0;
    }
    l->user = l->mix = l->mod_page = -1;
    s->page = page;
    *out = (acid_link_ev_t){.page = (uint8_t)page, .enc = 0, .value = (uint8_t)page, .src = ACID_SRC_PANEL};
    return 1;
}
