#include "pl_view.h"

#include <stdio.h>

#include "pl_mix.h"
#include "pl_mod.h"

#define USER_COLOR 0xe8dcc0

static int user_count(const pl_model_t *m, int up, int enc)
{
    int n = 0;
    while (n < PL_TARGETS && m->user_t[up][enc][n].pe != PL_NONE) {
        n++;
    }
    return n;
}

int pl_view_is_alias(const pl_model_t *m, int up, int enc)
{
    const pl_target_t *t = &m->user_t[up][enc][0];
    return user_count(m, up, enc) == 1 && t->lo == 0 && t->hi == 127;
}

int pl_view_target(const pl_model_t *m, int page, int enc, int i, int *tenc)
{
    int up = page - PL_USER_FIRST;
    if (up < 0 || up >= PL_USER_PAGES || !(m->user_have >> up & 1) || enc <= 0 || enc >= PL_KNOBS || i < 0 ||
        i >= user_count(m, up, enc)) {
        return -1;
    }
    *tenc = m->user_t[up][enc][i].pe & 15;
    return m->user_t[up][enc][i].pe >> 4;
}

// Откуда цели слота: одна страница - её имя и цвет, несколько - сколько их.
static void user_src(const pl_model_t *m, int up, int enc, pl_cell_t *c)
{
    int n = user_count(m, up, enc), pages = 0;
    for (int i = 0; i < n; i++) {
        int p = m->user_t[up][enc][i].pe >> 4, seen = 0;
        for (int j = 0; j < i; j++) {
            seen |= (m->user_t[up][enc][j].pe >> 4) == p;
        }
        pages += !seen;
    }
    int p0 = m->user_t[up][enc][0].pe >> 4;
    if (pages == 1 && p0 < PL_PAGES) {
        c->src = pl_page_name(p0);
        c->src_color = pl_page_color(p0);
        return;
    }
    snprintf(c->sbuf, sizeof c->sbuf, "%d PAGES", pages);
    c->src = c->sbuf;
    c->src_color = USER_COLOR;
}

int pl_view_mix(const pl_model_t *m, int page, int enc, int *tpage, int *tenc)
{
    if (pl_is_shape(page)) {
        int k = page - PL_SHAPE1;
        if (m->route[k].mode == PL_ROUTE_POLY) k = m->route[k].target;
        int sp = k < 2 ? PL_PAGE_SYNTH1 + k : PL_PAGE_LAYER1 + k - 2;
        int alias = pl_shape_alias(m->raw[sp][1], enc);
        *tpage = alias ? sp : PL_SHAPE1 + k;
        *tenc = alias ? alias : enc;
        return 1;
    }
    int v = page == PL_PAGE_MIX_V2 ? 1 : page == PL_PAGE_MIX_V3 ? 2 : page == PL_PAGE_MIX_V4 ? 3 : 0;
    int src_page = v < 2 ? PL_PAGE_SYNTH1 + v : PL_PAGE_LAYER1 + (v - 2);
    int route = m->route[v].mode;
    if (!pl_mix_target_route(page, enc, m->raw[src_page][1], route, tpage, tenc)) return 0;
    if (pl_is_shape(*tpage) && route == PL_ROUTE_POLY) *tpage = PL_SHAPE1 + m->route[v].target;
    return 1;
}

// Ячейка страницы модулятора: подписи и значения его ручек, под именем глубины - цель.
static void mod_cell(const pl_model_t *m, int page, int enc, pl_cell_t *c)
{
    int k = page - PL_PAGE_MOD1;
    const uint8_t *raw = m->mod_knob[k];
    c->label = pl_knob_label(page, enc, raw);
    if (!c->label) {
        return;
    }
    c->v = raw[enc];
    pl_knob_range(page, enc, raw, &c->lo, &c->hi);
    c->bipolar = pl_knob_bipolar(page, enc, raw);
    c->color = pl_knob_color(page, enc, raw);
    c->text = pl_value_text(page, enc, c->v, raw, c->vbuf);
    c->held = m->mod_held[k][enc];
    int i = enc - 9; // DEPTH 1..4
    if (i >= 0 && i < PL_MOD_TARGETS) {
        int tp = m->mod_t[k][i].page, te = m->mod_t[k][i].enc;
        if (tp != PL_NONE && pl_mod_can_target(m, tp, te)) {
            c->src = pl_knob_label(tp, te, m->raw[tp]);
            c->src_color = pl_page_color(tp);
        }
    }
}

// Действующее значение ручки под модуляцией, -1 - ручка не цель.
static int eff_of(const pl_model_t *m, int page, int enc)
{
    int n = 0;
    pl_mod_sum(m, page, enc, &n);
    return n ? pl_mod_effective(m, page, enc) : -1;
}

void pl_view_cell(const pl_model_t *m, int page, int enc, pl_cell_t *c)
{
    c->label = NULL;
    c->text = "";
    c->src = NULL;
    c->src_color = 0;
    c->v = c->lo = c->bipolar = c->held = 0;
    c->hi = 127;
    c->skip = -1;
    c->eff = -1;
    c->color = 0;
    if (pl_is_shape(page)) {
        int tp, te;
        pl_view_mix(m, page, enc, &tp, &te);
        if (!pl_is_shape(tp)) {
            pl_view_cell(m, tp, te, c);
            return;
        }
        page = tp;
    }
    if (page == PL_PAGE_REVERB || page == PL_PAGE_PITCH || pl_is_shape(page)) {
        const uint8_t *raw = pl_model_raw(m, page);
        c->label = pl_knob_label(page, enc, raw);
        if (!c->label) {
            return;
        }
        c->v = raw[enc];
        pl_knob_range(page, enc, raw, &c->lo, &c->hi);
        c->color = pl_knob_color(page, enc, raw);
        c->text = pl_value_text(page, enc, c->v, raw, c->vbuf);
        c->bipolar = pl_is_shape(page) && enc == SH_FINE;
        c->held = (pl_is_shape(page) ? m->shape_held[page - PL_SHAPE1] : page == PL_PAGE_PITCH ? m->pitch_held : m->reverb_held)[enc];
        return;
    }
    if (page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES) {
        mod_cell(m, page, enc, c);
        return;
    }
    int mp, me;
    if (pl_view_mix(m, page, enc, &mp, &me)) {
        pl_view_cell(m, mp, me, c); // ячейка цели как есть, под именем - её страница
        if (c->label) {
            c->src = pl_page_name(mp);
            c->src_color = pl_page_color(mp);
        }
        return;
    }
    if (page >= 0 && page < PL_PAGES) {
        const uint8_t *raw = m->raw[page];
        c->label = pl_knob_label(page, enc, raw);
        if (!c->label) {
            return;
        }
        c->v = raw[enc];
        pl_knob_range(page, enc, raw, &c->lo, &c->hi);
        c->skip = pl_knob_skip(page, enc, raw);
        c->bipolar = pl_knob_bipolar(page, enc, raw);
        c->color = pl_knob_color(page, enc, raw);
        c->text = pl_value_text(page, enc, c->v, raw, c->vbuf);
        c->held = m->held[page][enc];
        c->eff = eff_of(m, page, enc);
        return;
    }
    int up = page - PL_USER_FIRST;
    if (up < 0 || up >= PL_USER_PAGES || !(m->user_have >> up & 1) || enc <= 0 || enc >= PL_KNOBS) {
        return;
    }
    c->label = pl_slot_label(m->user_t[up][enc], m->raw, c->lbuf);
    if (!c->label) {
        return;
    }
    const pl_target_t *t = &m->user_t[up][enc][0];
    int tp = t->pe >> 4, te = t->pe & 15;
    c->held = m->user_held[up][enc];
    user_src(m, up, enc, c);
    if (pl_view_is_alias(m, up, enc)) {
        const uint8_t *raw = m->raw[tp];
        c->v = raw[te];
        c->bipolar = pl_knob_bipolar(tp, te, raw);
        c->color = pl_knob_color(tp, te, raw);
        c->text = pl_value_text(tp, te, c->v, raw, c->vbuf);
        c->eff = eff_of(m, tp, te);
        return;
    }
    c->v = m->user_val[up][enc];
    c->color = tp < PL_PAGES ? pl_knob_color(tp, te, m->raw[tp]) : USER_COLOR;
    snprintf(c->vbuf, sizeof c->vbuf, "%d", c->v);
    c->text = c->vbuf;
}

const char *pl_view_page_name(int page)
{
    if (page == PL_PAGE_REVERB || page == PL_PAGE_PITCH || pl_is_shape(page)) {
        return pl_page_name(page);
    }
    if (page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES) {
        return pl_page_name(page);
    }
    if (pl_mix_is(page)) {
        if (page == PL_PAGE_MIX_V3) {
            return "V3 MIX";
        }
        if (page == PL_PAGE_MIX_V4) {
            return "V4 MIX";
        }
        static const char *const MIX[PL_MIX_PAGES] = {"DRUMS MIX", "V1 MIX", "V2 MIX"};
        return MIX[page - PL_PAGE_MIX_DRUMS];
    }
    return page < PL_PAGES ? pl_page_name(page) : pl_user_name(page - PL_USER_FIRST);
}

uint32_t pl_view_page_color(int page)
{
    if (page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES) {
        return pl_page_color(page);
    }
    if (pl_mix_is(page)) {
        if (page == PL_PAGE_MIX_V3 || page == PL_PAGE_MIX_V4) {
            return pl_page_color(PL_PAGE_LAYER1 + page - PL_PAGE_MIX_V3);
        }
        return pl_page_color(page == PL_PAGE_MIX_DRUMS ? 1 : PL_PAGE_SYNTH1 + page - PL_PAGE_MIX_V1);
    }
    if (page >= PL_USER_FIRST && page < PL_USER_FIRST + PL_USER_PAGES) {
        return USER_COLOR;
    }
    return pl_page_color(page);
}

const char *pl_view_status(const pl_model_t *m, int linked)
{
    static const char *const NAMES[PL_DEMO_SONGS] = {"METAL", "ACID"};
    if (!linked) {
        return "NO LINK";
    }
    if (m->demo == PL_DEMO_DRONE) {
        return "DRONE";
    }
    if (m->demo == PL_DEMO_SEQ && !m->mode) {
        return "SEQ";
    }
    if (m->mode) {
        return "LIVE";
    }
    return m->demo >= 0 && m->demo < PL_DEMO_SONGS ? NAMES[m->demo] : "DEMO";
}

int pl_view_voice_actions(const pl_model_t *m, int page, const char *actions[4])
{
    int n = 0;
    if (!pl_mix_is(page)) actions[n++] = "SHAPE";
    if (!m || (!pl_view_draw(m, page) && !pl_view_dish(m, page))) actions[n++] = "ROUTE";
    if (m && pl_view_draw(m, page)) actions[n++] = "DRAW";
    else if (m && pl_view_dish(m, page)) actions[n++] = "DISH";
    actions[n++] = "PATCH";
    actions[n++] = "+MOD";
    return n;
}

int pl_view_dish(const pl_model_t *m, int page)
{
    int voice = page == PL_PAGE_SYNTH1 || page == PL_PAGE_SYNTH1 + 1 || page == PL_PAGE_LAYER1 ||
                page == PL_PAGE_LAYER1 + 1;
    return m->have && (page == PL_PAGE_PETRI || (voice && m->raw[page][1] == PL_TYPE_PETRI));
}

int pl_view_draw(const pl_model_t *m, int page)
{
    int voice = page == PL_PAGE_SYNTH1 || page == PL_PAGE_SYNTH1 + 1 || page == PL_PAGE_LAYER1 ||
                page == PL_PAGE_LAYER1 + 1;
    return m->have && voice && m->raw[page][1] == PL_TYPE_DRAW;
}

// Подэкран шины/маршрутов голоса: POLY VA/EP пока рисуются как обычные страницы синта.
