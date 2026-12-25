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
    l->focus_pinned = 0;
    unsigned keys = 0;
    for (int j = 0; j < l->count; j++) keys |= 1u << l->order[j];
    for (int i = 0; i < LC_ENCS; i++) {
        const pl_lid_cmd_t *ctx = &l->context;
        pl_lid_target_t t = s->automatic ? l->screen[i] : resolve(l, l->cfg.banks.turn[s->bank][i]);
        if (s->pins & 2) {
            ctx = &l->pinned_context;
            t = l->pinned[i];
        }
        // SCREEN под клавишей следует за открытым экраном. E PIN относится только к базовой цели.
        for (int j = l->count - 1; j >= 0; j--) {
            pl_lid_target_t key = l->press[l->order[j]].key.turn[i];
            if (!key.enc) continue;
            t = key.page == LC_SCREEN ? resolve(l, key) : key;
            ctx = &l->context;
            break;
        }
        if (l->button == i + 1 && l->turned) {
            t = resolve(l, l->cfg.banks.push[i]);
            ctx = &l->context;
        }
        if (ctx == &l->pinned_context) l->focus_pinned |= 1u << i;
        s->focus[i] = (pl_lid_focus_t){ctx->track, ctx->drum, ctx->step};
        if (t.page == LC_STEP && ctx->track < 4 && l->link->hold_step >= 0 &&
            ctx->track == l->link->hold_synth)
            t = (pl_lid_target_t){voice_page(ctx->track), t.enc == LC_CURSOR ? 4 : t.enc + 1};
        s->turn[i] = t;
    }
    s->keys = keys;
    s->keys_hi = keys >> 8;
    s->muted = l->mute;
    s->muted_hi = l->mute >> 8;
    l->s->lid_mute = s->solo == 12 ? 15 : s->solo != LC_NONE ? (0xfff ^ (1u << s->solo)) :
                     l->mute | (s->drum_mute ? 0xff0 : 0);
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

// Выбор паттерна меняет edit сразу. Сохраняем исходную пару до latch,
// чтобы повторное нажатие отменяло всю очередь, включая заменённые запросы.
static void launch(acid_lid_t *l, int i, int id)
{
    if (i >= 5 || id > 9) return;
    acid_seq_track_t *t = i < 4 ? &l->seq->t[i] : NULL;
    acid_dseq_t *d = l->drums;
    acid_launch_t *q = t ? &t->queue : &d->queue;
    uint8_t *edit = t ? &t->edit : &d->edit;
    uint8_t *live = t ? &t->live_pat : &d->live_pat;
    if (id == 9 || q->next == id + 1) {
        if (!q->next) return;
        *edit = q->edit;
        *live = q->live;
        q->next = 0;
    } else {
        if (!q->next) {
            q->edit = *edit;
            q->live = *live;
        }
        if (id < 8) *edit = id;
        *live = id == 8 ? 0 : id + 1;
        q->next = (t ? t->run : d->run) ? id + 1 : 0;
    }
    if (t) l->seq_save = 1;
    else l->dseq_save = 1;
    l->state.pat[i] = *edit;
    l->state.pat_seq++;
}

static void snapshot(acid_lid_t *l)
{
    if (l->temporary || l->scene->returning || l->state.snap == 2) {
        l->state.error = LC_UNAVAILABLE;
        l->state.serial++;
        return;
    }
    acid_scene_snap(l->scene, l->s, l->link->custom);
    l->point.scene = l->scene->cur;
    l->point.mute = l->mute;
    l->point.drum_mute = l->state.drum_mute;
    l->point.solo = l->state.solo;
    for (int i = 0; i < 5; i++) {
        acid_seq_track_t *t = i < 4 ? &l->seq->t[i] : NULL;
        acid_dseq_t *d = l->drums;
        acid_launch_t q = t ? t->queue : d->queue;
        l->point.edit[i] = q.next ? q.edit : t ? t->edit : d->edit;
        l->point.live[i] = q.next ? q.live : t ? t->live_pat : d->live_pat;
    }
    l->state.snap = 1;
}

static void restore_point(acid_lid_t *l)
{
    // Удерживаемые модификаторы не меняют звук сами по себе. Оставляем их порядок и цели.
    unsigned held = 0;
    for (int k = 0; k < LC_KEYS; k++)
        if (l->press[k].down && l->press[k].key.action.kind == LC_OFF) held |= 1u << k;
    acid_lid_sync(l, held, 0);
    l->state.snap = 1;
    l->mute = l->point.mute;
    l->state.drum_mute = l->point.drum_mute;
    l->state.solo = l->point.solo;
    l->scene->cur = l->point.scene;
    acid_scene_return(l->scene);
    for (int i = 0; i < 4; i++) {
        acid_seq_track_t *t = &l->seq->t[i];
        t->edit = l->point.edit[i];
        t->live_pat = l->point.live[i];
        acid_seq_relatch(t);
    }
    l->drums->edit = l->point.edit[4];
    l->drums->live_pat = l->point.live[4];
    acid_dseq_relatch(l->drums);
    l->seq_save = l->dseq_save = 1;
    l->state.pat_seq++;
    refresh(l);
}

static void follow(acid_lid_t *l, int parts)
{
    const pl_lid_cmd_t *c = &l->context;
    pl_lid_state_t *s = &l->state;
    if (c->follow != 1 || s->manual) return;
    if ((parts & 1) && !(s->pins & 1)) {
        if (c->layout < LC_PAGES) page(l, c->layout);
        if (c->track < 5) s->target = c->track;
        if (c->track < 4) s->voice = c->track;
    }
    if ((parts & 2) && !(s->pins & 2)) s->automatic = 1;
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
        launch(l, s->target, id);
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
        s->automatic = 0;
        s->pins &= ~2;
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
            if (t->page != LC_SCREEN) *t = resolve(l, *t);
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

// Выбранный шаг задаёт панель. При PIN фиксируем также дорожку и барабан.
static int edit_step(acid_lid_t *l, int i_enc, int enc, int delta)
{
    pl_lid_state_t *s = &l->state;
    const pl_lid_focus_t *c = &s->focus[i_enc];
    int i = c->track, step = c->step, drum = c->drum, pat, val, v;
    if (i < 4) {
        acid_seq_track_t *t = &l->seq->t[i];
        pat = t->edit;
        v = t->pat[pat][step];
        if (enc == 1) {
            val = clamp(((v & 15) == 15 ? 0 : (v & 15) + 1) + delta, 0, 15);
            v = (v & ~15) | (val ? val - 1 : ACID_SEQ_REST);
        } else if (enc == 2) {
            val = delta > 0;
            v = (v & ~ACID_SEQ_ACC) | (val ? ACID_SEQ_ACC : 0);
        } else {
            val = clamp(acid_seq_hits(v) + delta, 1, 3);
            v = (v & ~(ACID_SEQ_SLIDE | ACID_SEQ_RTG)) | (val >= 2 ? ACID_SEQ_RTG : 0) |
                (val == 3 ? ACID_SEQ_SLIDE : 0);
        }
        acid_seq_set_step(l->seq,i,pat,step,v);
        l->seq_save = 1;
    } else if (i == 4 && drum < ACID_DSEQ_DRUMS && step < ACID_DSEQ_STEPS) {
        pat = l->drums->edit;
        v = l->drums->pat[pat][drum][step];
        int lv = acid_dseq_step_lv(v), roll = acid_dseq_step_roll(v), sub = acid_dseq_step_sub(v);
        if (enc == 1) val = lv = clamp(lv + delta,0,3);
        else if (enc == 2) val = roll = clamp(roll + delta,0,2);
        else val = sub = clamp(sub + delta,0,drum >= 3 && drum <= 5 ? 2 : 0);
        v = acid_dseq_make_step(lv,sub,roll);
        acid_dseq_set_step(l->drums,pat,drum,step,v);
        l->dseq_save = 1;
    } else return 0;
    s->edits[s->step_seq % LC_EDITS] = (pl_lid_edit_t){i, pat, step, drum, v};
    if (!++s->step_seq) s->step_hi++;
    return val;
}

static void turn(acid_lid_t *l, int i, int delta, uint32_t ms)
{
    pl_lid_state_t *s = &l->state;
    if (l->button) {
        l->used = 1;
        if (l->button == i + 1) l->turned = 1;
    }
    for (int j = 0; j < l->count; j++)
        l->press[l->order[j]].used = 1;
    refresh(l);
    pl_lid_target_t t = s->turn[i];
    s->readout = t;
    s->readout_track = s->focus[i].track;
    int v = 0;
    if (t.page == LC_STEP && t.enc == LC_CURSOR && s->focus[i].track < 4) {
        // Следующее событие E1/E2 может прийти до ответа панели.
        pl_lid_cmd_t *ctx = &l->context;
        if (l->focus_pinned & (1u << i)) ctx = &l->pinned_context;
        acid_seq_track_t *track = &l->seq->t[ctx->track];
        int len = track->len[track->edit];
        if (len < 1 || len > ACID_SEQ_STEPS) return;
        ctx->step = ((ctx->step + delta) % len + len) % len;
        if (l->context.track == ctx->track) {
            l->context.step = ctx->step;
            s->cursor_id = l->context.cursor_id;
            s->cursor_step = ctx->step;
            s->cursor_seq++;
        }
        v = ctx->step + 1;
    } else if (t.page == LC_STEP) {
        v = edit_step(l,i,t.enc,delta);
    } else if (t.page == LC_SYSTEM) {
        switch (t.enc) {
        case LC_BPM:
            tempo(l, l->seq->bpm + delta);
            v = l->seq->bpm;
            break;
        case LC_MASTER_BANK:
            s->automatic = 0;
            s->pins &= ~2;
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

void acid_lid_part(acid_lid_t *l, pl_lid_sync_t *rx, const pl_lid_part_t *part, uint32_t ms)
{
    if (pl_lid_accept(rx, part)) {
        acid_lid_sync(l, 0, 0);
        l->cfg = rx->next;
        if (!l->installed) {
            l->installed = 1;
            l->state.page = l->cfg.banks.start_page;
            l->state.bank = l->cfg.banks.start_bank;
            follow(l, 3);
        }
        l->syncing = 0;
        refresh(l);
    } else if (rx->count && rx->count < LC_PARTS) {
        // До подтверждения карты прежние команды не исполняем. При потере панели есть тайм-аут.
        if (!l->syncing) acid_lid_sync(l, 0, 0);
        l->syncing = 1;
        l->sync_ms = ms;
    }
    l->state.rev = rx->rev;
    l->state.next = rx->count;
    l->dirty = 1;
}

void acid_lid_input(acid_lid_t *l, int kind, int id, int value, uint32_t ms)
{
    if (kind < 1 || kind > 3 || id < 1 || id > (kind == 1 ? 12 : 3)) return;
    pl_lid_state_t *s = &l->state;
    if (s->game.active) {
        pl_game_pad_t *p=&s->game;
        int k=id-1;
        if (kind==1) {
            uint8_t *keys=&p->keys[k/8];
            unsigned mask=1u<<(k%8);
            if (value && !(*keys & mask)) p->press[k]++;
            if (value) *keys|=mask;
            else *keys&=~mask;
        } else if (kind==3) {
            p->fx[k]=clamp(p->fx[k]+value*3,0,100);
        }
        l->dirty=1;
        return;
    }
    if (s->capture) {
        if (value) {
            s->input = kind == 1 ? id : id + 12;
            s->serial++;
            l->dirty = 1;
        }
        return;
    }
    if (l->syncing) return;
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
    if (l->state.game.active) {
        pl_game_pad_t *p=&l->state.game;
        p->keys[0]=keys;
        p->keys[1]=(keys>>8)&15;
        l->dirty=1;
        return;
    }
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
    l->state.drum_mute = 0;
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
        if (c->arg < LC_BANKS) {
            l->state.bank = c->arg;
            l->state.automatic = 0;
            l->state.pins &= ~2;
        }
        break;
    case LC_SELECT_TARGET:
        if (c->arg < 5) l->state.target = c->arg;
        if (c->arg < 4) l->state.voice = c->arg;
        break;
    case LC_GAME:
        if (c->arg) {
            if (!l->state.game.active) {
                acid_lid_sync(l,0,0);
                l->state.capture=0;
                l->state.game=(pl_game_pad_t){.active=1,.fx={25,18,85}};
            }
            l->sound=c->sound;
            l->game_ms=ms;
        } else {
            l->state.game.active=0;
            l->state.game.keys[0]=l->state.game.keys[1]=0;
            l->sound=(pl_game_sound_t){0};
        }
        l->dirty=1;
        return;
    case LC_CAPTURE:
        if (c->arg && !l->state.capture) acid_lid_sync(l, 0, 0);
        l->state.capture = !!c->arg;
        l->lease = ms;
        break;
    case LC_PIN:
        if (c->arg == 1 || c->arg == 2) {
            l->state.pins ^= c->arg;
            if (c->arg == 2 && (l->state.pins & 2)) {
                l->pinned_context = l->context;
                for (int i = 0; i < 3; i++)
                    l->pinned[i] = l->state.automatic ? l->screen[i] :
                                   resolve(l,l->cfg.banks.turn[l->state.bank][i]);
            }
            follow(l,c->arg);
        }
        break;
    case LC_AUTO:
        l->state.manual = !c->arg;
        if (l->state.manual) {
            page(l,l->cfg.banks.start_page);
            l->state.bank = l->cfg.banks.start_bank;
        }
        l->state.pins = l->state.automatic = 0;
        follow(l,3);
        break;
    case LC_LAUNCH:
        launch(l,c->arg / 10,c->arg % 10);
        break;
    case LC_MUTE_TRACK:
        if (c->arg == 4) l->state.drum_mute ^= 1;
        else if (c->arg < 4) l->mute ^= 1u << c->arg;
        break;
    case LC_SOLO_TRACK:
        if (c->arg <= 4) {
            int id = c->arg == 4 ? 12 : c->arg;
            l->state.solo = l->state.solo == id ? LC_NONE : id;
        }
        break;
    case LC_SNAP:
        if (!l->state.snap || c->arg) snapshot(l);
        break;
    case LC_RETURN:
        if (l->state.snap == 1) {
            l->point.phase = l->s->tonal.phase;
            l->state.snap = 2;
        }
        break;
    case LC_CONTEXT: {
        int changed = c->layout != l->context.layout || c->track != l->context.track ||
                      c->follow != l->context.follow;
        int knobs = changed || memcmp(c->screen,l->context.screen,sizeof c->screen);
        if (c->follow == 2 && !l->state.manual) {
            l->state.manual = 1;
            l->state.automatic = 0;
        } else if (c->follow == 1 && l->context.follow == 2) {
            l->state.manual = 0;
        }
        int keep = !knobs && c->cursor_id == l->context.cursor_id &&
                   c->screen[2].page == LC_STEP && c->screen[2].enc == LC_CURSOR;
        uint8_t step = l->context.step;
        l->context = *c;
        if (keep) l->context.step = step;
        if (c->arg <= 8) l->state.morph = c->arg;
        for (int i = 0; i < 3; i++) {
            pl_lid_target_t t = c->screen[i];
            int valid = (t.page < LC_FOLLOW && pl_lid_target_ok(t)) ||
                        (t.page == LC_STEP && t.enc >= 1 && ((t.enc <= 3 && c->track < 5) ||
                         (t.enc == LC_CURSOR && c->track < 4)));
            l->screen[i] = valid ? t : (pl_lid_target_t){0};
        }
        follow(l,changed | (knobs ? 2 : 0));
        break;
    }
    case LC_CANCEL:
        acid_lid_release(l);
        break;
    }
    refresh(l);
}

// До выдачи нот сильной доли: шаг 1 должен принадлежать уже восстановленному паттерну.
void acid_lid_before_clock(acid_lid_t *l)
{
    if (l->state.snap == 2 && (l->s->tonal.armed || l->s->tonal.phase == ACID_TONAL_BAR-1))
        restore_point(l);
}

void acid_lid_tick(acid_lid_t *l, uint32_t ms)
{
    if (l->state.snap == 2) {
        int run = l->drums->run;
        for (int i = 0; i < 4; i++) run |= l->seq->t[i].run;
        if (!run || (!l->s->seq && !l->s->dseq) || l->s->tonal.phase < l->point.phase) restore_point(l);
        l->point.phase = l->s->tonal.phase;
    }
    if (l->state.game.active && ms-l->game_ms>=1200)
        acid_lid_cmd(l,&(pl_lid_cmd_t){.op=LC_GAME},ms);
    if (l->syncing && ms - l->sync_ms >= 1200) l->syncing = 0;
    if (l->state.capture && ms - l->lease >= 1200) {
        l->state.capture = 0;
        refresh(l);
    }
}
