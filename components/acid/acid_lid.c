#include "acid_lid.h"
#include "acid_router.h"
#include "pl_labels.h"
#include <string.h>

static int clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}
static int voice_page(int v)
{
    return v < 2 ? PL_PAGE_SYNTH1 + v : PL_PAGE_LAYER1 + v - 2;
}
static int same(pl_lid_target_t a, pl_lid_target_t b)
{
    return a.page == b.page && a.enc == b.enc;
}
static int page_voice(int p)
{
    if (p == 6 || p == 7) return p - 6;
    if (p == 10 || p == 11) return p - 8;
    return -1;
}

static int custom(int p)
{
    return p >= PL_USER_FIRST && p < PL_USER_FIRST + PL_USER_PAGES;
}
static int mod(int p)
{
    return p >= PL_PAGE_MOD1 && p < PL_PAGE_MOD1 + PL_MOD_PAGES;
}

static pl_lid_target_t resolve(const acid_lid_t *l, pl_lid_target_t t)
{
    if (!pl_lid_target_ok(t)) return (pl_lid_target_t){0};
    if (t.page == LC_SCREEN) t = l->screen[t.enc - 1];
    if (t.page == LC_FOLLOW) t.page = voice_page(l->state.voice);
    if (t.page == LC_BUS) {
        t.page = PL_PAGE_BUS;
        t.enc += l->state.voice * 3;
    }
    return t;
}

static void refresh(acid_lid_t *l)
{
    pl_lid_state_t *s = &l->state;
    s->layer = s->page;
    if (l->button && !l->turned && l->cfg.banks.hold[l->button - 1] != LC_NONE)
        s->layer = l->cfg.banks.hold[l->button - 1];
    s->buttons = l->button ? 1u << (l->button - 1) : 0;
    unsigned keys = 0;
    for (int i = 0; i < 3; i++)
        s->turn[i] = resolve(l, l->cfg.banks.turn[s->bank][i]);
    for (int j = 0; j < l->count; j++) {
        int k = l->order[j];
        keys |= 1u << k;
        const pl_lid_key_t *b = &l->press[k].key;
        for (int i = 0; i < 3; i++)
            if (b->turn[i].enc) s->turn[i] = b->turn[i];
    }
    if (l->button && l->turned) s->turn[l->button - 1] = resolve(l, l->cfg.banks.push[l->button - 1]);
    s->keys = keys;
    s->keys_hi = keys >> 8;
    s->muted = l->mute;
    s->muted_hi = l->mute >> 8;
    l->s->lid_mute = s->solo == LC_NONE ? l->mute : (0xfff ^ (1u << s->solo));
    l->dirty = 1;
}

void acid_lid_init(acid_lid_t *l, acid_synth_t *s, acid_link_t *link, acid_seq_t *q, acid_dseq_t *d, acid_scene_t *sc)
{
    memset(l, 0, sizeof *l);
    l->s = s;
    l->link = link;
    l->seq = q;
    l->drums = d;
    l->scene = sc;
    l->state.solo = LC_NONE;
    l->state.velocity = 100;
    l->state.octave = 3;
    l->last = 1;
    pl_lid_init(&l->cfg);
    refresh(l);
}

static int read_value(acid_lid_t *l, pl_lid_target_t t)
{
    if (custom(t.page)) return acid_custom_value(l->link->custom, l->s, t.page - PL_USER_FIRST, t.enc);
    if (mod(t.page)) return acid_mod_knob(l->link->mod, t.page - PL_PAGE_MOD1, t.enc);
    return acid_synth_user_knob(l->s, t.page, t.enc);
}

static int bounds(acid_lid_t *l, pl_lid_target_t t, int *lo, int *hi)
{
    if (!pl_lid_target_ok(t) || t.page >= LC_FOLLOW) return 0;
    if (custom(t.page)) {
        int u = t.page - PL_USER_FIRST;
        const acid_custom_t *c = l->link->custom;
        if (!acid_custom_count(c, u, t.enc)) return 0;
        if (acid_custom_is_alias(c, u, t.enc)) {
            const acid_target_t *a = &c->t[u][t.enc][0];
            t = (pl_lid_target_t){a->page, a->enc};
        } else {
            *lo = 0;
            *hi = 127;
            return 1;
        }
    }
    uint8_t raw[PL_KNOBS] = {0};
    raw[1] = read_value(l, (pl_lid_target_t){t.page, 1});
    if (mod(t.page)) raw[2] = acid_mod_knob(l->link->mod, t.page - PL_PAGE_MOD1, 2);
    if (!pl_knob_label(t.page, t.enc, raw)) return 0;
    pl_knob_range(t.page, t.enc, raw, lo, hi);
    return 1;
}

static void set(acid_lid_t *l, pl_lid_target_t t, int val)
{
    acid_link_ev_t ev;
    if (acid_link_panel_set(l->link, l->s, t.page, t.enc, val, &ev) && l->report) {
        l->report(&ev);
        while (acid_link_take(l->link, &ev))
            l->report(&ev);
    }
}

// Для HOLD макро разворачивается в отдельные цели. У каждой свой исходный уровень.
// Удаление из середины стека передаёт исходный уровень следующему удержанию.
static void hold_one(acid_lid_t *l, acid_lid_press_t *p, pl_lid_target_t t, int v)
{
    int lo, hi;
    if (!bounds(l, t, &lo, &hi)) return;
    // MIX, FX и BUS могут адресовать одну физическую ручку.
    int mirror;
    int e = acid_synth_bus_pair(t.page, t.enc, &mirror);
    if (e > 0 && mirror == PL_PAGE_BUS) t = (pl_lid_target_t){mirror, e};
    int voice = page_voice(t.page);
    if (voice >= 0 && l->s->route[voice].mode == ACID_ROUTE_POLY) {
        voice = l->s->route[voice].target;
        t.page = voice_page(voice);
    }
    int j = 0;
    while (j < p->n && !same(p->tmp[j].target, t))
        j++;
    if (j == p->n) {
        p->tmp[j].target = t;
        p->tmp[j].type = voice >= 0 ? l->s->voice[voice].sel_type : LC_NONE;
        p->tmp[j].base = read_value(l, t);
        p->n++;
        l->temporary++;
    }
    set(l, t, clamp(v, lo, hi));
    p->tmp[j].value = read_value(l, t);
}

static void restore(acid_lid_t *l, acid_lid_press_t *p, int index)
{
    for (int j = 0; j < p->n; j++) {
        l->temporary--;
        pl_lid_target_t t = p->tmp[j].target;
        int found = 0;
        for (int i = index + 1; i < l->count && !found; i++) {
            acid_lid_press_t *next = &l->press[l->order[i]];
            for (int k = 0; k < next->n; k++)
                if (same(t, next->tmp[k].target) && next->tmp[k].type == p->tmp[j].type) {
                    if (next->tmp[k].base == p->tmp[j].value) next->tmp[k].base = p->tmp[j].base;
                    found = 1;
                    break;
                }
        }
        // Более свежую правку панели, сцены или BSP сохраняем.
        if (found) continue;
        int voice = page_voice(t.page);
        int type = p->tmp[j].type;
        if (voice >= 0 && type < ACID_TYPE_OFF && l->s->voice[voice].sel_type != type) {
            // На панели уже другой движок. Вернуть только память прежнего.
            uint8_t *saved = &l->s->voice[voice].knob[type][t.enc];
            if (*saved == p->tmp[j].value) *saved = p->tmp[j].base;
        } else if (read_value(l, t) == p->tmp[j].value)
            set(l, t, p->tmp[j].base);
    }
    p->n = 0;
}

static void parameter(acid_lid_t *l, acid_lid_press_t *p, pl_lid_action_t a)
{
    pl_lid_target_t t = resolve(l, (pl_lid_target_t){a.id, a.enc});
    int lo, hi;
    if (!bounds(l, t, &lo, &hi)) {
        l->state.error = LC_UNAVAILABLE;
        return;
    }
    int v = clamp(a.hi, lo, hi);
    if (a.kind == LC_TOGGLE && read_value(l, t) == v) v = clamp(a.lo, lo, hi);
    if (a.kind != LC_HOLD)
        set(l, t, v);
    else if (custom(t.page)) {
        int u = t.page - PL_USER_FIRST;
        const acid_custom_t *c = l->link->custom;
        int n = acid_custom_count(c, u, t.enc);
        for (int j = 0; j < n; j++) {
            const acid_target_t *dst = &c->t[u][t.enc][j];
            hold_one(l, p, (pl_lid_target_t){dst->page, dst->enc}, acid_custom_map(dst, v));
        }
    } else
        hold_one(l, p, t, v);
}

static void page(acid_lid_t *l, int i)
{
    if (i != l->state.page) {
        l->last = l->state.page;
        l->state.page = i;
    }
}

static void tempo(acid_lid_t *l, int v)
{
    if (l->ext) {
        l->state.error = LC_EXT;
        return;
    }
    acid_seq_set_bpm(l->seq, clamp(v, 60, 200));
    l->seq_save = 1;
}

static void control(acid_lid_t *l, int id, uint32_t ms)
{
    pl_lid_state_t *s = &l->state;
    switch (id) {
    case LC_NEXT:
        for (int i = 1; i <= 4; i++) {
            int v = (s->voice + i) % 4;
            if (l->s->voice[v].sel_type != ACID_TYPE_OFF && l->s->route[v].mode == ACID_ROUTE_OWN) {
                s->target = s->voice = v;
                break;
            }
        }
        break;
    case LC_LAST:
        page(l, l->last);
        break;
    case LC_TAP:
        if (l->tapped && ms - l->tapped >= 250 && ms - l->tapped <= 1200)
            tempo(l, (60000 + (ms - l->tapped) / 2) / (ms - l->tapped));
        l->tapped = ms;
        break;
    case LC_OCT_DOWN:
        if (s->octave) s->octave--;
        break;
    case LC_OCT_UP:
        if (s->octave < 7) s->octave++;
        break;
    case LC_PANIC:
        acid_synth_notes_off(l->s);
        break;
    case LC_PLAY:
    case LC_START:
    case LC_STOP: {
        if (!l->s->seq && !l->s->dseq) {
            s->error = LC_NO_SEQ;
            break;
        }
        int run = l->drums->run;
        for (int i = 0; i < 4; i++)
            run |= l->seq->t[i].run;
        int on = id == LC_PLAY ? !run : id == LC_START;
        for (int i = 0; i < 4; i++)
            acid_synth_seq_run(l->s, i, on);
        acid_synth_dseq_run(l->s, on);
        l->seq_save = l->dseq_save = 1;
        break;
    }
    }
}

static void fire(acid_lid_t *l, acid_lid_press_t *p, pl_lid_action_t a, uint32_t ms)
{
    pl_lid_state_t *s = &l->state;
    acid_synth_t *synth = l->s;
    int id = a.id;
    switch (a.kind) {
    case LC_MUTE:
        l->mute ^= 1u << id;
        break;
    case LC_SOLO:
        s->solo = s->solo == id ? LC_NONE : id;
        break;
    case LC_SCENE:
        if (!acid_scene_recall(l->scene, id, s->morph)) s->error = LC_EMPTY;
        break;
    case LC_PAT:
        if (s->target == 4) {
            acid_dseq_set_edit(l->drums, id);
            l->drums->live_pat = id + 1;
            l->dseq_save = 1;
        } else {
            acid_seq_set_edit(l->seq, s->target, id);
            l->seq->t[s->target].live_pat = id + 1;
            l->seq_save = 1;
        }
        s->pat[s->target] = id;
        s->pat_seq++;
        break;
    case LC_TARGET:
        s->target = id;
        if (id < 4) s->voice = id;
        break;
    case LC_DRUM: {
        acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch = 1, .d1 = pl_lid_midi[id], .d2 = s->velocity};
        acid_synth_midi(synth, &e);
        break;
    }
    case LC_NOTE:
        if (!p || synth->voice[s->voice].sel_type == ACID_TYPE_OFF || synth->route[s->voice].mode != ACID_ROUTE_OWN) {
            s->error = LC_UNAVAILABLE;
            break;
        }
        p->voice = s->voice;
        p->note = (s->octave + 1) * 12 + id;
        synth->lid_held[p->voice][p->note >> 5] |= 1u << (p->note & 31);
        acid_router_note_mask_ex(synth, p->voice, 1, p->note, s->velocity, 1);
        break;
    case LC_KEY_PAGE:
        page(l, id);
        break;
    case LC_BANK:
        s->bank = id;
        break;
    case LC_CTL:
        control(l, id, ms);
        break;
    case LC_NAV:
        s->nav = id;
        s->nav_seq++;
        break;
    case LC_HOLD:
    case LC_SET:
    case LC_TOGGLE:
        parameter(l, p, a);
        break;
    }
}

static void key_up(acid_lid_t *l, int k, int cancel, uint32_t ms)
{
    acid_lid_press_t *p = &l->press[k];
    if (!p->down) return;
    int index = 0;
    while (index < l->count && l->order[index] != k)
        index++;
    if (index >= l->count) return;
    if (p->pending && !p->used && !cancel) fire(l, p, p->key.action, ms);
    restore(l, p, index);
    p->down = 0;
    memmove(l->order + index, l->order + index + 1, l->count - index - 1);
    l->count--;
    if (p->note) {
        for (int i = 0; i < l->count; i++) {
            const acid_lid_press_t *other = &l->press[l->order[i]];
            if (other->note == p->note && other->voice == p->voice) return;
        }
        int v = p->voice, n = p->note;
        l->s->lid_held[v][n >> 5] &= ~(1u << (n & 31));
        if (!acid_router_bsp_held(l->s, v, n) && (!l->s->seq || l->seq->t[v].sounding != n))
            acid_router_note_mask_ex(l->s, v, 0, n, 0, 1);
    }
}

static void key_down(acid_lid_t *l, int k, uint32_t ms)
{
    acid_lid_press_t *p = &l->press[k];
    if (p->down) return;
    *p = (acid_lid_press_t){.down = 1};
    l->order[l->count++] = k;
    if (l->button) l->used = 1;
    int layer = l->state.layer;
    if (layer == LC_MENU)
        p->key.action = pl_lid_menu(k);
    else
        p->key = l->cfg.key[layer][k];
    int kind = p->key.action.kind;
    for (int i = 0; i < 3; i++) {
        pl_lid_target_t *t = &p->key.turn[i];
        if (t->enc) {
            *t = resolve(l, *t);
            if (kind != LC_NOTE && kind != LC_DRUM && kind != LC_HOLD) p->pending = 1;
        }
    }
    if (p->pending && p->key.action.kind >= LC_SET && p->key.action.kind <= LC_TOGGLE) {
        pl_lid_target_t t = resolve(l, (pl_lid_target_t){p->key.action.id, p->key.action.enc});
        p->key.action.id = t.page;
        p->key.action.enc = t.enc;
    }
    if (!p->pending) fire(l, p, p->key.action, ms);
}

static void turn(acid_lid_t *l, int i, int delta, uint32_t ms)
{
    pl_lid_state_t *s = &l->state;
    if (l->button) {
        l->used = 1;
        if (l->button == i + 1) l->turned = 1;
        refresh(l);
    }
    for (int j = 0; j < l->count; j++)
        l->press[l->order[j]].used = 1;
    pl_lid_target_t t = s->turn[i];
    int v = 0;
    if (t.page == LC_SYSTEM) {
        switch (t.enc) {
        case LC_BPM:
            tempo(l, l->seq->bpm + delta);
            v = l->seq->bpm;
            break;
        case LC_MASTER_BANK:
            v = s->bank = clamp(s->bank + delta, 0, LC_BANKS - 1);
            break;
        case LC_OCT:
            v = s->octave = clamp(s->octave + delta, 0, 7);
            break;
        case LC_VEL:
            v = s->velocity = clamp(s->velocity + delta, 1, 127);
            break;
        case LC_MORPH:
            v = s->morph = clamp(s->morph + delta, 0, 8);
            break;
        }
    } else {
        int lo, hi;
        if (!bounds(l, t, &lo, &hi)) {
            s->error = LC_UNAVAILABLE;
            return;
        }
        // Первый щелчок и смена направления всегда точные, ускоряем только плавные ручки.
        int dir = delta > 0 ? 1 : -1;
        uint32_t dt = ms - l->last_turn[i];
        if (lo == 0 && hi == 127 && same(l->previous[i], t) && dir == l->direction[i]) {
            if (dt < 24)
                delta *= 4;
            else if (dt < 56)
                delta *= 2;
        }
        l->last_turn[i] = ms;
        l->direction[i] = dir;
        l->previous[i] = t;
        v = read_value(l, t);
        acid_link_t *a = l->link;
        if (a->hold_step >= 0 && a->seq && t.page == voice_page(a->hold_synth)) {
            acid_seq_lock_t locks[ACID_SEQ_LOCKS_PER_STEP];
            int n = acid_seq_step_locks(a->seq, a->hold_synth, a->hold_pat, a->hold_step, locks);
            for (int j = 0; j < n; j++)
                if (locks[j].enc == t.enc) v = locks[j].val;
            v = clamp(v + delta, lo, hi);
            if (!acid_link_set_lock(a, t.enc, v)) s->error = LC_LOCK_FULL;
        } else {
            v = clamp(v + delta, lo, hi);
            set(l, t, v);
        }
    }
    s->changed = i + 1;
    s->value = v;
}

void acid_lid_input(acid_lid_t *l, int kind, int id, int value, uint32_t ms)
{
    if (kind < 1 || kind > 3 || id < 1 || id > (kind == 1 ? 12 : 3)) return;
    pl_lid_state_t *s = &l->state;
    if (s->capture) {
        if (value) {
            s->input = kind == 1 ? id : id + 12;
            s->serial++;
            l->dirty = 1;
        }
        return;
    }
    int k = id - 1;
    if (value) {
        s->changed = 0;
        s->error = LC_OK;
        s->input = kind == 1 ? id : id + 12;
        s->serial++;
    }
    if (kind == 1) {
        if (value)
            key_down(l, k, ms);
        else
            key_up(l, k, 0, ms);
    } else if (kind == 2) {
        if (value && !l->button) {
            l->button = id;
            l->since = ms;
            l->used = l->turned = 0;
        } else if (!value && l->button == id) {
            l->button = 0;
            if (!l->used && ms - l->since < 350) fire(l, NULL, l->cfg.banks.click[k], ms);
        }
    } else if (value)
        turn(l, k, value, ms);
    refresh(l);
}

void acid_lid_sync(acid_lid_t *l, unsigned keys, unsigned buttons)
{
    // Восстанавливаем только потерянные отпускания. Снимок не создаёт ударов и кликов.
    int n = l->count, b = l->button;
    for (int k = 0; k < LC_KEYS; k++)
        if (l->press[k].down && !(keys & (1u << k))) key_up(l, k, 1, 0);
    if (b && !(buttons & (1u << (b - 1)))) l->button = 0;
    if (l->count != n || l->button != b) refresh(l);
}

void acid_lid_release(acid_lid_t *l)
{
    acid_lid_sync(l, 0, 0);
    l->mute = 0;
    l->state.solo = LC_NONE;
    refresh(l);
}

void acid_lid_cmd(acid_lid_t *l, const pl_lid_cmd_t *c, uint32_t ms)
{
    switch (c->op) {
    case LC_SELECT:
        if (c->arg < LC_PAGES) page(l, c->arg);
        break;
    case LC_SELECT_BANK:
        if (c->arg < LC_BANKS) l->state.bank = c->arg;
        break;
    case LC_SELECT_TARGET:
        if (c->arg < 5) l->state.target = c->arg;
        if (c->arg < 4) l->state.voice = c->arg;
        break;
    case LC_CAPTURE:
        if (c->arg && !l->state.capture) acid_lid_sync(l, 0, 0);
        l->state.capture = !!c->arg;
        l->lease = ms;
        break;
    case LC_CONTEXT:
        if (c->arg <= 8) l->state.morph = c->arg;
        for (int i = 0; i < 3; i++) {
            pl_lid_target_t t = c->screen[i];
            l->screen[i] = t.page < LC_FOLLOW && pl_lid_target_ok(t) ? t : (pl_lid_target_t){0};
        }
        break;
    case LC_CANCEL:
        acid_lid_release(l);
        break;
    }
    refresh(l);
}

void acid_lid_tick(acid_lid_t *l, uint32_t ms)
{
    if (l->state.capture && ms - l->lease >= 1200) {
        l->state.capture = 0;
        refresh(l);
    }
}
