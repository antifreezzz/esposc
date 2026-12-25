// Карта физических органов управления. Все переходы и обмен вне блокировки LVGL.
// При отрисовке обновляем только изменившиеся подписи и цвета.
#include "ui_lid.h"
#include "pl_view.h"
#include "pl_seq_ui.h"
#include "ui_priv.h"
#include "link.h"
#include "pl_drum.h"
#include "nvs.h"
#include "esp_attr.h"
#include <stdio.h>
#include <string.h>

enum {
    CLOSED,
    QUICK,
    HOME,
    KEYS,
    KEY,
    ENC,
    ACTION,
    LIST,
    PAGES,
    TARGETS,
    RANGE,
    HOLD,
    TEMPLATE,
    COPY_PAGE,
    COPY_KEY,
    CONFIRM,
    LEARN,
    HOLD_KEYS, HOLD_EDIT,
    PROFILES,
    SELECT_VOICE, MAP_ONLY
};
enum { DEST_TURN, DEST_PUSH, DEST_KEY, DEST_PARAM, DEST_LEARN, DEST_HOLD };
enum { REPLACE, RESET, LOAD_PROFILE, SAVE_PROFILE };
enum { TOP = 46, ROW = 76, BOTTOM = 426, CELLS = 15 };
static const char *const families[] = {"OFF",      "MUTE", "SOLO",    "SCENE", "PATTERN", "DRUM",   "NOTE",  "TARGET",
                                       "KEY PAGE", "BANK", "CONTROL", "HOLD",  "SET",     "TOGGLE", "SCREEN"};
static const char *const sys[] = {"-", "BPM", "BANK", "OCTAVE", "VELOCITY", "MORPH"};
static const char *const notes[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const errors[] = {"", "N/A", "EXT CLOCK", "EMPTY SCENE", "USE SEQ / LIVE", "LOCK FULL"};
static const int targets[] = {LC_FOLLOW, LC_BUS, LC_SCREEN, LC_SYSTEM, 0,  1,  2,  3,  4,  5,  6,  7,  10, 11, 8, 9,
                              12,        13,     14,        28,        29, 15, 16, 17, 18, 19, 20, 24, 25, 26, 27};
static const int actions[] = {LC_MUTE,     LC_SOLO, LC_SCENE, LC_PAT,  LC_DRUM, LC_NOTE,   LC_TARGET, LC_CTL,
                              LC_KEY_PAGE, LC_BANK, LC_NAV,   LC_HOLD, LC_SET,  LC_TOGGLE, LC_OFF};

typedef struct {
    char label[48], detail[26];
    uint32_t color;
} tile_t;
static EXT_RAM_BSS_ATTR tile_t cells[CELLS + 6];
static EXT_RAM_BSS_ATTR pl_lid_config_t cfg, undo, work, hold_wire;
static pl_lid_hold_t hold_map;
static struct {
    pl_lid_state_t state;
    pl_lid_cmd_t context;
    uint32_t last_rx, last_send, lease, context_ms, toast;
    int seen, rev, part, pending, nav, mode, offset, confirm;
    int k, i, slot, kind, dest, group, prev, copy, has_undo, failed, armed, selected;
    int page, bank, lo, hi;
    uint8_t manual, hits, cursor_seq;
    int hold_mode;
    pl_lid_target_t hold_edit[LC_ENCS];
    uint32_t button_since;
    pl_lid_key_t key;
    pl_lid_banks_t banks;
    pl_lid_target_t learn;
    lv_obj_t *box, *hint, *hint_text;
    char title[48];
    uint32_t visible, shown;
    int changed;
} u;

static int load(const char *key, pl_lid_config_t *out)
{
    size_t n = sizeof *out;
    nvs_handle_t h;
    if (nvs_open("controls", NVS_READONLY, &h) != ESP_OK) return 0;
    int ok = nvs_get_blob(h, key, out, &n) == ESP_OK && n == sizeof *out && pl_lid_valid(out);
    nvs_close(h);
    return ok;
}

static int save(const char *key, const pl_lid_config_t *src)
{
    nvs_handle_t h;
    if (!pl_lid_valid(src) || nvs_open("controls", NVS_READWRITE, &h) != ESP_OK) return 0;
    int ok = nvs_set_blob(h, key, src, sizeof *src) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

const pl_lid_state_t *ul_state(void) { return &u.state; }

int ul_fresh(uint32_t ms) { return u.seen && ms-u.last_rx<750; }

int ul_hits(void) { return u.hits; }

void ul_toggle_hits(void)
{
    nvs_handle_t h;
    if (nvs_open("controls", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_u8(h,"seq_hits",!u.hits) == ESP_OK && nvs_commit(h) == ESP_OK) u.hits = !u.hits;
        nvs_close(h);
    }
}

void ul_cmd(int op, int value)
{
    if (op == LC_AUTO) {
        u.manual = !value;
        nvs_handle_t h;
        if (nvs_open("controls",NVS_READWRITE,&h) == ESP_OK) {
            if (nvs_set_u8(h,"manual",u.manual) == ESP_OK) nvs_commit(h);
            nvs_close(h);
        }
    }
    pl_lid_cmd_t c = {.op = op, .arg = value};
    link_raw(PL_LID_CMD, &c, sizeof c);
}

static void sync_start(void)
{
    if (u.hold_mode) pl_lid_hold_apply(&hold_wire, &cfg, &hold_map);
    u.rev = (u.pending ? u.rev : u.state.rev) % 255 + 1;
    u.part = 0;
    u.pending = 1;
    u.last_send = 0;
}

static int capture(void)
{
    return u.mode >= HOME && u.mode <= PROFILES;
}
static void show(int mode)
{
    int old = capture();
    u.mode = mode;
    u.offset = 0;
    u.failed = 0;
    if (old != capture()) ul_cmd(LC_CAPTURE, capture());
}

static void edit_hold(int key)
{
    u.k = key;
    memcpy(u.hold_edit, hold_map.turn[key], sizeof u.hold_edit);
    show(HOLD_EDIT);
}

static void save_hold(void)
{
    pl_lid_hold_t next = hold_map;
    memcpy(next.turn[u.k], u.hold_edit, sizeof u.hold_edit);
    nvs_handle_t h;
    u.failed = 1;
    if (!pl_lid_hold_valid(&next) || nvs_open("controls", NVS_READWRITE, &h) != ESP_OK) return;
    int ok = nvs_set_blob(h, "hold_v1", &next, sizeof next) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) return;
    hold_map = next;
    if (u.hold_mode) sync_start();
    show(HOLD_KEYS);
}

static void commit(void)
{
    if (!save("active", &work)) {
        u.failed = 1;
        return;
    }
    undo = cfg;
    u.has_undo = 1;
    cfg = work;
    sync_start();
    show(HOME);
}

static int group_page(int page)
{
    return page >= PL_USER_FIRST && page < PL_USER_FIRST + PL_USER_PAGES;
}

static const char *group_name(int page)
{
    switch (page) {
    case LC_FOLLOW:
        return "VOICE *";
    case LC_BUS:
        return "MIX *";
    case LC_SYSTEM:
        return "SYSTEM";
    case LC_SCREEN:
        return "SCREEN *";
    }
    const char *name = pl_view_page_name(page);
    return name ? name : "-";
}

static void target_label(const pl_model_t *m, pl_lid_target_t t, int track, char *buf, size_t n)
{
    if (t.page == LC_STEP && t.enc == LC_CURSOR) {
        snprintf(buf,n,"STEP");
        return;
    }
    if (t.page == LC_STEP && t.enc >= 1 && t.enc <= 3) {
        const char *names[] = {"NOTE","ACC","HITS","VEL","ROLL","VAR"};
        snprintf(buf,n,"%s",names[t.enc - 1 + (track == 4 ? 3 : 0)]);
        return;
    }
    if (!pl_lid_target_ok(t)) {
        snprintf(buf, n, "-");
        return;
    }
    int pg = t.page, e = t.enc;
    if (pg == LC_SYSTEM) {
        snprintf(buf, n, "%s", sys[e]);
        return;
    }
    if (pg == LC_SCREEN) {
        snprintf(buf, n, "SCREEN %d", e);
        return;
    }
    if (pg == LC_BUS) {
        snprintf(buf, n, "* %s", e == 1 ? "GAIN" : e == 2 ? "PAN" : "SEND");
        return;
    }
    if (pg == LC_FOLLOW) pg = u.state.voice < 2 ? 6 + u.state.voice : 8 + u.state.voice;
    if (group_page(pg)) {
        snprintf(buf, n, "U%d / %02d", pg - PL_USER_FIRST + 1, e);
        return;
    }
    const uint8_t *raw = pl_model_raw(m, pg);
    const char *label = raw ? pl_knob_label(pg, e, raw) : NULL;
    snprintf(buf, n, "%s%.16s", t.page == LC_FOLLOW ? "* " : "", label ? label : "N/A");
}

static void target_name(const pl_model_t *m, pl_lid_target_t t, char *buf, size_t n)
{
    target_label(m, t, LC_NONE, buf, n);
}

void ul_knob_text(const pl_model_t *m, int i, char *out, size_t size)
{
    pl_lid_target_t t = u.state.turn[i];
    char name[24];
    target_label(m, t, u.state.focus[i].track, name, sizeof name);
    if (t.page == LC_STEP && t.enc >= 1 && t.enc <= 3) {
        pl_lid_focus_t f = u.state.focus[i];
        int track = f.track, step = f.step, dr = f.drum;
        int value = 0;
        if (track < 4 && m->seq[track].edit < PL_SEQ_PATS) {
            int v = m->seq[track].pat[m->seq[track].edit][step];
            value = t.enc == 1 ? ((v+1)&15) : t.enc == 2 ? !!(v & PL_SEQ_ACC) : pl_seq_hits(v);
        } else if (track == 4 && step < PL_DSEQ_STEPS && dr < PL_DSEQ_DRUMS && m->dseq.edit < PL_DSEQ_PATS) {
            int v = m->dseq.pat[m->dseq.edit][dr][step];
            value = t.enc == 1 ? pl_dseq_step_lv(v) : t.enc == 2 ? pl_dseq_step_roll(v) : pl_dseq_step_sub(v);
        }
        snprintf(out,size,"E%d #%d %.5s %d",i+1,step+1,name,value);
    } else if (t.page == LC_STEP && t.enc == LC_CURSOR) {
        snprintf(out,size,"E%d STEP %d",i+1,u.state.focus[i].step+1);
    } else if (!pl_lid_target_ok(t) || t.page >= LC_FOLLOW) {
        snprintf(out,size,"E%d %.12s",i+1,name);
    } else {
        pl_cell_t cell;
        pl_view_cell(m,t.page,t.enc,&cell);
        snprintf(out,size,"E%d %.10s %d",i+1,name,cell.v);
    }
}

static const char *track(int i)
{
    static const char *const voices[] = {"V1", "V2", "V3", "V4"};
    return i < 4 ? voices[i] : pl_drum_name(i - 4);
}

static void action_name(const pl_model_t *m, pl_lid_action_t a, char *buf, size_t n)
{
    int id = a.id;
    switch (a.kind) {
    case LC_MUTE:
    case LC_SOLO:
        snprintf(buf, n, "%s %s", a.kind == LC_MUTE ? "M" : "S", track(id));
        break;
    case LC_SCENE:
        snprintf(buf, n, "SCENE %d", id + 1);
        break;
    case LC_PAT:
        snprintf(buf, n, "PAT %c", 'A' + id);
        break;
    case LC_DRUM:
        snprintf(buf, n, "%s", pl_lid_drum[id]);
        break;
    case LC_NOTE:
        snprintf(buf, n, "%s%d", notes[id], u.state.octave);
        break;
    case LC_TARGET:
        snprintf(buf, n, "TO %s", id == 4 ? "DRUMS" : track(id));
        break;
    case LC_KEY_PAGE:
        snprintf(buf, n, "%s", pl_lid_page[id]);
        break;
    case LC_BANK:
        snprintf(buf, n, "E %s", pl_lid_bank[id]);
        break;
    case LC_CTL:
        snprintf(buf, n, "%s", pl_lid_control[id]);
        break;
    case LC_NAV:
        snprintf(buf, n, "GO %s", pl_ia_group_name(id));
        break;
    case LC_SET:
    case LC_TOGGLE:
    case LC_HOLD:
        if (id == 8 && a.enc == 9 && a.hi >= 1 && a.hi <= 4)
            snprintf(buf, n, "ST 1/%u", 1u << (a.hi + 1));
        else
            target_name(m, (pl_lid_target_t){id, a.enc}, buf, n);
        break;
    default:
        snprintf(buf, n, "-");
        break;
    }
}

static void choose(int id)
{
    u.k = id < 12 ? id : -1;
    if (u.k >= 0)
        u.key = cfg.key[u.page][id];
    else {
        u.i = id - 12;
        u.banks = cfg.banks;
    }
    show(u.k >= 0 ? KEY : ENC);
}

static pl_lid_action_t *action(void)
{
    return u.k >= 0 ? &u.key.action : &u.banks.click[u.i];
}
static void range_begin(pl_lid_target_t t)
{
    pl_lid_action_t *a = action();
    if (a->id != t.page || a->enc != t.enc || a->kind < LC_HOLD || a->kind > LC_TOGGLE)
        *a = (pl_lid_action_t){u.kind, t.page, t.enc, 0, 127};
    a->kind = u.kind;
    u.selected = 1;
    show(RANGE);
}

static void learned(int id)
{
    choose(id);
    if (u.k >= 0) {
        u.kind = LC_HOLD;
        range_begin(u.learn);
    } else
        u.banks.turn[u.bank][u.i] = u.learn;
}

void ul_map(void) { show(MAP_ONLY); }

void ul_open(int edit)
{
    u.page = u.state.page;
    u.bank = u.state.bank;
    show(edit ? HOME : u.hold_mode ? MAP_ONLY : QUICK);
}

void ul_learn(int page, int enc)
{
    pl_lid_target_t t = {page, enc};
    if (!pl_lid_target_ok(t)) return;
    u.page = u.state.page;
    u.bank = u.state.bank;
    u.learn = t;
    show(LEARN);
}

int ul_active(void)
{
    return u.mode != CLOSED;
}
int ul_nav(void)
{
    int n = u.nav;
    u.nav = -1;
    return n;
}
const char *ul_page(void)
{
    if (u.pending) return "SYNC";
    return u.hold_mode ? "HOLD" : pl_lid_page[u.state.page];
}

void ul_receive(pl_model_t *m, const uint8_t *payload, uint32_t ms)
{
    pl_lid_state_t st;
    memcpy(&st, payload, sizeof st);
    if (st.page >= LC_PAGES || st.layer > LC_MENU || st.bank >= LC_BANKS || st.voice >= 4 || st.target > 4 ||
        st.next > LC_PARTS || st.changed > 3 || st.octave > 7 || st.nav >= PL_GROUPS)
        return;
    int first = !u.seen || ms - u.last_rx > 1500;
    if (u.seen && pl_lid_revision(&st) != pl_lid_revision(&u.state) &&
        (first || !pl_model_lid_edits(m, &u.state, &st))) {
        link_raw(PL_HELLO, NULL, 0);
        pl_model_hello_sent(m, ms);
    }
    if (first || (!st.rev && !u.pending)) {
        u.state = st;
        u.pending = 0;
        u.context_ms = ms - 900;
        sync_start();
    }
    if (st.rev == u.rev && u.pending) {
        if (u.part != st.next) u.last_send = 0;
        u.part = st.next;
        if (st.next == LC_PARTS) u.pending = 0;
    }
    if (!first && st.nav_seq != u.state.nav_seq && !ul_active()) u.nav = st.nav;
    if (!first && st.pat_seq != u.state.pat_seq) {
        for (int i = 0; i < 4; i++)
            if (st.pat[i] < 8) m->seq[i].edit = st.pat[i];
        if (st.pat[4] < 8) m->dseq.edit = st.pat[4];
    }
    if (!first && st.morph != u.state.morph && st.morph <= 8 && upf_morph() == u.context.arg) {
        upf_set_morph(st.morph);
        u.context.arg = st.morph;
    }
    if (!first && st.bpm != u.state.bpm) pl_model_seq_bpm(m, st.bpm);
    if (st.buttons != u.state.buttons) u.button_since = ms;
    if (st.serial != u.state.serial) {
        if (st.capture && st.input > 0 && st.input <= 15) {
            if (u.mode == HOLD_KEYS && st.input <= LC_KEYS)
                edit_hold(st.input - 1);
            else if (u.mode == LEARN)
                learned(st.input - 1);
            else if (u.mode == HOME || u.mode == KEYS)
                choose(st.input - 1);
        } else if (!ul_active()) {
            u.toast = ms + 950;
            if (st.changed) m->toast_until_ms = 0;
        }
    }
    u.state = st;
    u.seen = 1;
    u.last_rx = ms;
}

void ul_step(const pl_model_t *m, uint32_t ms, pl_lid_cmd_t context)
{
    if (!m->have || !u.seen || ms - u.last_rx > 1200) return;
    if (u.pending && (!u.last_send || ms - u.last_send >= 150)) {
        pl_lid_part_t part;
        pl_lid_pack(&part, u.hold_mode ? &hold_wire : &cfg, u.rev, u.part);
        link_raw(PL_LID_PART, &part, sizeof part);
        u.last_send = ms;
    }
    if (ms - u.lease >= 300 && (capture() || u.state.capture)) {
        ul_cmd(LC_CAPTURE, capture());
        u.lease = ms;
    }
    if (context.op == LC_NONE) return;
    int moved = u.cursor_seq != u.state.cursor_seq;
    u.cursor_seq = u.state.cursor_seq;
    // Новый номер при смене экрана или шаге с тача. Ответ от старого экрана игнорируем.
    context.cursor_id = u.context.cursor_id;
    if (context.step != u.context.step || context.track != u.context.track ||
        memcmp(context.screen,u.context.screen,sizeof context.screen)) {
        context.cursor_id++;
    } else if (moved && context.cursor_id == u.state.cursor_id &&
               context.screen[2].page == LC_STEP && context.screen[2].enc == LC_CURSOR) {
        us_cursor(u.state.cursor_step);
        context.step = u.state.cursor_step;
    }
    if (u.manual) context.follow = 2;
    context.op = LC_CONTEXT;
    context.arg = upf_morph();
    if (memcmp(&context,&u.context,sizeof context) || ms - u.context_ms >= 900) {
        u.context = context;
        link_raw(PL_LID_CMD, &u.context, sizeof u.context);
        u.context_ms = ms;
    }
}

// Один объект для всей сетки. LVGL читает снимок подписей, обновляемый
// только под его блокировкой, а не изменяемое состояние редактора.
static void draw_tiles(lv_event_t *ev)
{
    lv_layer_t *layer = lv_event_get_layer(ev);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 9;
    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.align = LV_TEXT_ALIGN_CENTER;
    text.text_local = 1;
    for (int i = 0; i < 21; i++) {
        if (!(u.shown & (1u << i))) continue;
        int x = i % 3 * 160, y = TOP + i / 3 * ROW, w = 160, h = ROW;
        if (i >= 18) {
            y = BOTTOM;
            h = 480 - BOTTOM;
        } else if (i >= 15) {
            y = 0;
            h = TOP;
            x = i == 15 ? 0 : i == 16 ? 90 : 390;
            w = i == 16 ? 300 : 90;
        }
        const tile_t *t = &cells[i];
        lv_area_t box = {x + 3, y + 3, x + w - 4, y + h - 4};
        f.color = lv_color_hex(t->color == C_TEXT ? C_TILE : ui_mix(C_TILE, t->color, 40));
        lv_draw_fill(layer, &f, &box);
        int detail = !!t->detail[0];
        lv_area_t a = {x + 5, y + h / 2 - (detail ? 23 : 12), x + w - 6, y + h - 4};
        text.font = strlen(t->label) > 13 && i != 16 ? &bc_17 : &bc_22;
        text.text = t->label;
        text.color = lv_color_hex(t->color);
        lv_draw_label(layer, &text, &a);
        if (detail) {
            a.y1 = y + h / 2 + 5;
            text.text = t->detail;
            text.font = &bc_17;
            text.color = lv_color_hex(C_DIM);
            lv_draw_label(layer, &text, &a);
        }
    }
}

void ul_build(lv_obj_t *screen)
{
    u.nav = -1;
    u.state.solo = LC_NONE;
    u.state.octave = 3;
    if (!load("active", &cfg)) pl_lid_init(&cfg);
    hold_map = pl_lid_hold_default;
    nvs_handle_t h;
    if (nvs_open("controls",NVS_READONLY,&h) == ESP_OK) {
        nvs_get_u8(h,"manual",&u.manual);
        nvs_get_u8(h,"seq_hits",&u.hits);
        pl_lid_hold_t saved;
        size_t size = sizeof saved;
        if (nvs_get_blob(h, "hold_v1", &saved, &size) == ESP_OK && size == sizeof saved &&
            pl_lid_hold_valid(&saved)) hold_map = saved;
        nvs_close(h);
    }
    u.box = ui_box(screen, 0, 0, 480, 480, C_BG);
    lv_obj_add_event_cb(u.box, draw_tiles, LV_EVENT_DRAW_MAIN, NULL);
    u.hint = ui_box(screen, 6, 348, 468, 80, C_TOAST);
    lv_obj_set_style_radius(u.hint, 12, 0);
    u.hint_text = ui_label(u.hint, &bc_17, C_TEXT);
    lv_obj_center(u.hint_text);
    lv_obj_set_style_text_align(u.hint_text, LV_TEXT_ALIGN_CENTER, 0);
    ui_show(u.hint, 0);
    ui_show(u.box, 0);
}

static void tile(int i, const char *label, const char *detail, uint32_t color)
{
    tile_t *t = &cells[i];
    u.visible |= 1u << i;
    if (!detail) detail = "";
    if (t->color == color && !strcmp(t->label, label) && !strcmp(t->detail, detail)) return;
    snprintf(t->label, sizeof t->label, "%s", label);
    snprintf(t->detail, sizeof t->detail, "%s", detail);
    t->color = color;
    u.changed = 1;
}
static void item(int i, const char *s)
{
    tile(i, s, NULL, C_TEXT);
}
static void start_target(int dest)
{
    u.dest = dest;
    show(PAGES);
}
static int count(void)
{
    if (u.mode == PAGES) return sizeof targets / sizeof *targets;
    if (u.mode == LIST) {
        static const uint8_t n[] = {0, 12, 12, 8, 8, 16, 12, 5, 8, 6, LC_CONTROLS, 0, 0, 0, PL_GROUPS};
        return n[u.kind];
    }
    return CELLS;
}

static void target_chosen(pl_lid_target_t t)
{
    switch (u.dest) {
    case DEST_HOLD:
        u.hold_edit[u.slot] = t;
        show(HOLD_EDIT);
        return;
    case DEST_LEARN:
        u.learn = t;
        show(LEARN);
        return;
    case DEST_TURN:
        u.banks.turn[u.bank][u.i] = t;
        break;
    case DEST_PUSH:
        u.banks.push[u.i] = t;
        break;
    case DEST_KEY:
        u.key.turn[u.slot] = t;
        break;
    case DEST_PARAM:
        range_begin(t);
        return;
    }
    show(u.k >= 0 ? KEY : ENC);
}

static int at(int x, int y)
{
    if (x < 0 || y < 0 || x >= 480 || y >= 480) return -1;
    if (y < TOP) return x < 90 ? 15 : x >= 390 ? 17 : 16;
    if (y >= BOTTOM) return 18 + x / 160;
    return (y - TOP) / ROW * 3 + x / 160;
}

static const char *profile_key(int n)
{
    static const char *const keys[] = {"set1", "set2", "set3", "set4"};
    return keys[n];
}

static void back(void)
{
    switch (u.mode) {
    case QUICK:
    case HOME:
        show(CLOSED);
        break;
    case LIST:
        show(ACTION);
        break;
    case TARGETS:
        show(PAGES);
        break;
    case RANGE:
    case ACTION:
    case HOLD:
    case COPY_KEY:
        show(u.k >= 0 ? KEY : ENC);
        break;
    case PAGES:
        show(u.dest == DEST_HOLD ? HOLD_EDIT : u.dest == DEST_LEARN ? HOME : u.k >= 0 ? KEY : ENC);
        break;
    case HOLD_EDIT:
        show(HOLD_KEYS);
        break;
    case HOLD_KEYS:
        show(MAP_ONLY);
        break;
    case SELECT_VOICE:
        show(QUICK);
        break;
    default:
        show(HOME);
        break;
    }
}

static void confirm(int op, int i)
{
    u.confirm = op;
    u.copy = i;
    show(CONFIRM);
}

static void confirmed(void)
{
    if (u.confirm == SAVE_PROFILE) {
        if (!save(profile_key(u.copy), &cfg))
            u.failed = 1;
        else
            show(PROFILES);
        return;
    }
    if (u.confirm == LOAD_PROFILE) {
        if (!load(profile_key(u.copy), &work)) {
            u.failed = 1;
            return;
        }
    } else if (u.confirm == RESET)
        pl_lid_init(&work);
    else if (u.prev == TEMPLATE) {
        pl_lid_init(&work);
        pl_lid_key_t row[LC_KEYS];
        memcpy(row, work.key[u.copy], sizeof row);
        work = cfg;
        memcpy(work.key[u.page], row, sizeof row);
    } else {
        work = cfg;
        memcpy(work.key[u.page], cfg.key[u.copy], sizeof work.key[0]);
    }
    commit();
}

static int possible(int kind)
{
    return u.k >= 0 || (kind != LC_HOLD && kind != LC_NOTE);
}

static int destination_ok(int group)
{
    return !(group == LC_SYSTEM && (u.dest == DEST_PARAM || u.dest == DEST_LEARN));
}

static int range_delta(int i)
{
    static const int d[] = {-16, -4, -1, 1, 4, 16};
    return d[i - 6];
}

void ul_tap(int x, int y, int x1, int y1)
{
    int i = at(x, y);
    if (i < 0 || i != at(x1, y1)) return;
    if (u.mode == MAP_ONLY) {
        if (i == 18) {
            if (!u.pending && !u.state.keys && !u.state.keys_hi && !u.state.buttons) {
                u.hold_mode = !u.hold_mode;
                u.toast = 0;
                sync_start();
            }
        } else if (i == 19) {
            show(HOLD_KEYS);
        } else if (i == 20 && !u.hold_mode) {
            u.page = u.state.page;
            u.bank = u.state.bank;
            show(QUICK);
        } else if (u.hold_mode && i < LC_KEYS) {
            edit_hold(i);
        } else {
            show(CLOSED);
        }
        return;
    }
    if (i == 15) {
        if (u.mode == QUICK) show(MAP_ONLY);
        else back();
        return;
    }
    if (u.mode == QUICK && i == 19) {
        show(HOME);
        return;
    }
    if (u.mode == QUICK && i == 18) {
        ul_cmd(LC_PIN,1);
        return;
    }
    if (u.mode == QUICK && i == 20) {
        ul_cmd(LC_PIN,2);
        return;
    }
    if (i == 17) {
        show(CLOSED);
        return;
    }
    if (i == 16) return;
    if (u.mode == HOLD_EDIT && i == 20) {
        save_hold();
        return;
    }
    if (i == 18 && u.offset) {
        u.offset -= CELLS;
        return;
    }
    if (i == 20 && u.offset + CELLS < count()) {
        u.offset += CELLS;
        return;
    }
    if ((u.mode == KEY || u.mode == ENC) && i == 20) {
        work = cfg;
        if (u.mode == KEY)
            work.key[u.page][u.k] = u.key;
        else
            work.banks = u.banks;
        commit();
        return;
    }
    if (i == 19 && u.mode == PAGES && u.dest != DEST_LEARN && u.dest != DEST_PARAM) {
        target_chosen((pl_lid_target_t){0});
        return;
    }
    if (i >= CELLS || i + u.offset >= count()) return;
    int j = i + u.offset;
    switch (u.mode) {
    case HOLD_KEYS:
        if (i < LC_KEYS) edit_hold(i);
        break;
    case HOLD_EDIT:
        if (i < LC_ENCS) {
            u.slot = i;
            start_target(DEST_HOLD);
        } else if (i == 3) {
            memcpy(u.hold_edit, pl_lid_hold_default.turn[u.k], sizeof u.hold_edit);
        } else if (i == 4) {
            memset(u.hold_edit, 0, sizeof u.hold_edit);
        }
        break;
    case QUICK:
        if (i < 8) {
            ul_cmd(LC_SELECT, i);
            show(CLOSED);
        } else if (i == 8)
            show(SELECT_VOICE);
        else {
            ul_cmd(LC_SELECT_BANK, i - 9);
            show(CLOSED);
        }
        break;
    case SELECT_VOICE:
        if (i < 5) {
            ul_cmd(LC_SELECT_TARGET, i);
            show(CLOSED);
        }
        break;
    case HOME:
        if (i < 3)
            choose(12 + i);
        else if (i == 3)
            show(KEYS);
        else if (i == 4)
            start_target(DEST_LEARN);
        else if (i == 5)
            show(QUICK);
        else if (i == 6)
            show(TEMPLATE);
        else if (i == 7)
            show(COPY_PAGE);
        else if (i == 8)
            show(PROFILES);
        else if (i == 9 && u.has_undo) {
            work = undo;
            commit();
        } else if (i == 10) {
            work = cfg;
            work.banks.start_page = u.page;
            work.banks.start_bank = u.bank;
            commit();
        } else if (i == 11)
            confirm(RESET, 0);
        else if (i == 12)
            u.page = (u.page + 1) % LC_PAGES;
        else if (i == 13)
            u.bank = (u.bank + 1) % LC_BANKS;
        else if (i == 14)
            ul_cmd(LC_CANCEL, 0);
        break;
    case KEYS:
        if (i < 12) choose(i);
        break;
    case KEY:
        if (i == 0)
            show(ACTION);
        else if (i == 1 && action()->kind >= LC_HOLD && action()->kind <= LC_TOGGLE) {
            u.kind = action()->kind;
            u.selected = 1;
            show(RANGE);
        } else if (i == 2)
            show(COPY_KEY);
        else if (i >= 3 && i <= 5) {
            u.slot = i - 3;
            start_target(DEST_KEY);
        } else if (i == 6)
            memset(&u.key, 0, sizeof u.key);
        else if (i == 7)
            memset(u.key.turn, 0, sizeof u.key.turn);
        else if (i == 8)
            u.key.action = (pl_lid_action_t){LC_HOLD, 12, 12, 0, 1};
        else if (i >= 9 && i <= 12)
            u.key.action = (pl_lid_action_t){LC_HOLD, 8, 9, 0, i - 8};
        else if (i == 13)
            u.key.action = (pl_lid_action_t){LC_TOGGLE, 12, 1, 0, 1};
        else if (i == 14)
            u.key.action = (pl_lid_action_t){LC_SET, 0, 11, 0, 64};
        break;
    case ENC:
        if (i == 0)
            start_target(DEST_TURN);
        else if (i == 1)
            show(ACTION);
        else if (i == 2)
            show(HOLD);
        else if (i == 3)
            start_target(DEST_PUSH);
        break;
    case HOLD:
        if (i <= 9) {
            u.banks.hold[u.i] = i == 9 ? LC_NONE : i;
            show(ENC);
        }
        break;
    case ACTION:
        u.kind = actions[i];
        if (!possible(u.kind)) return;
        if (u.kind == LC_OFF) {
            *action() = (pl_lid_action_t){0};
            show(u.k >= 0 ? KEY : ENC);
        } else if (u.kind >= LC_HOLD && u.kind <= LC_TOGGLE)
            start_target(DEST_PARAM);
        else
            show(LIST);
        break;
    case LIST:
        *action() = (pl_lid_action_t){.kind = u.kind, .id = j};
        show(u.k >= 0 ? KEY : ENC);
        break;
    case PAGES:
        u.group = targets[j];
        if (destination_ok(u.group)) show(TARGETS);
        break;
    case TARGETS: {
        pl_lid_target_t t = {u.group, i + 1};
        if (pl_lid_target_ok(t)) target_chosen(t);
        break;
    }
    case RANGE: {
        pl_lid_action_t *a = action();
        if (i < 3 && possible(i + LC_HOLD)) {
            a->kind = LC_HOLD + i;
            u.selected = 1;
        } else if (i == 3 && a->kind == LC_TOGGLE)
            u.selected = 0;
        else if (i == 4)
            u.selected = 1;
        else if (i >= 6 && i <= 13) {
            uint8_t *v = u.selected ? &a->hi : &a->lo;
            int n = i == 12 ? u.lo : i == 13 ? u.hi : *v + range_delta(i);
            *v = n < u.lo ? u.lo : n > u.hi ? u.hi : n;
        } else if (i == 14)
            show(u.k >= 0 ? KEY : ENC);
        break;
    }
    case COPY_KEY:
        if (i < 12) {
            u.key = cfg.key[u.page][i];
            show(KEY);
        }
        break;
    case COPY_PAGE:
    case TEMPLATE:
        if (i < 8) {
            u.prev = u.mode;
            confirm(REPLACE, i);
        }
        break;
    case CONFIRM:
        if (i == 4) confirmed();
        break;
    case PROFILES:
        if (i < 8) confirm(i % 2 ? SAVE_PROFILE : LOAD_PROFILE, i / 2);
        break;
    case LEARN:
        learned(i);
        break;
    }
}

static void heading(const char *s)
{
    snprintf(u.title, sizeof u.title, "%s", s);
}

static void draw_key(const pl_model_t *m, int i, const pl_lid_key_t *k)
{
    char id[16], label[32];
    snprintf(id, sizeof id, "K%02d", i + 1);
    action_name(m, k->action, label, sizeof label);
    int color = C_TEXT;
    if (k->action.kind == LC_MUTE && ((u.state.muted | (u.state.muted_hi << 8)) & (1u << k->action.id))) color = C_BAD;
    if (k->action.kind == LC_SOLO && u.state.solo == k->action.id) color = C_OK;
    tile(i, label, id, color);
}

static void draw_target(const pl_model_t *m, int i, const char *label, pl_lid_target_t t)
{
    char name[32];
    target_label(m, t, i >= 12 && i < 15 ? u.state.focus[i-12].track : LC_NONE, name, sizeof name);
    tile(i, label, name, t.enc ? C_BSP : C_DIM);
}

static void draw_range(const pl_model_t *m)
{
    pl_lid_action_t *a = action();
    char name[32];
    target_name(m, (pl_lid_target_t){a->id, a->enc}, name, sizeof name);
    heading(name);
    int p = a->id;
    if (p == LC_FOLLOW) p = u.state.voice < 2 ? 6 + u.state.voice : 8 + u.state.voice;
    const uint8_t *raw = pl_model_raw(m, p);
    u.lo = 0;
    u.hi = 127;
    if (raw) pl_knob_range(p, a->enc, raw, &u.lo, &u.hi);
    if (a->hi > u.hi) a->hi = u.hi;
    if (a->hi < u.lo) a->hi = u.lo;
    if (a->lo > u.hi) a->lo = u.hi;
    if (a->lo < u.lo) a->lo = u.lo;
    for (int i = 0; i < 3; i++)
        if (possible(LC_HOLD + i)) tile(i, families[LC_HOLD + i], NULL, a->kind == LC_HOLD + i ? C_ACCENT : C_TEXT);
    for (int i = 0; i < 2; i++)
        if (i || a->kind == LC_TOGGLE) {
            int v = i ? a->hi : a->lo;
            snprintf(name, sizeof name, "%d", v);
            tile(3 + i, name, i ? "VALUE" : "LOW", u.selected == i ? C_OK : C_TEXT);
        }
    for (int i = 6; i < 12; i++) {
        snprintf(name, sizeof name, "%+d", range_delta(i));
        item(i, name);
    }
    item(12, "MIN");
    item(13, "MAX");
    tile(14, "DONE", NULL, C_OK);
}

static const char *hold_name(int key)
{
    static const char *const names[LC_KEYS] = {
        "V1 MIX", "V2 MIX", "V3 MIX", "V4 MIX", "V1 SOUND", "V2 SOUND",
        "V3 SOUND", "V4 SOUND", "FILTER", "DELAY", "REVERB", "MASTER"
    };
    return memcmp(hold_map.turn[key], pl_lid_hold_default.turn[key], sizeof hold_map.turn[key])
        ? "CUSTOM" : names[key];
}

static void draw_hold_key(int key, int pressed)
{
    char id[16];
    snprintf(id, sizeof id, "K%02d", key + 1);
    tile(key, hold_name(key), id, pressed ? C_ACCENT : C_TEXT);
}

static void draw_page(const pl_model_t *m)
{
    char b[40], d[32];
    const char *pg = pl_lid_page[u.page], *bank = pl_lid_bank[u.bank];
    switch (u.mode) {
    case HOLD_KEYS:
        heading("HOLD / PICK KEY");
        for (int k = 0; k < LC_KEYS; k++) draw_hold_key(k, 0);
        break;
    case HOLD_EDIT:
        snprintf(u.title, sizeof u.title, "HOLD / K%02d", u.k + 1);
        for (int e = 0; e < LC_ENCS; e++) {
            pl_lid_target_t t = u.hold_edit[e];
            snprintf(b, sizeof b, "E%d  %.12s", e + 1, t.enc ? group_name(t.page) : "PASS");
            draw_target(m, e, b, t);
        }
        item(3, "DEFAULT");
        item(4, "CLEAR");
        break;
    case QUICK:
        heading("KEYS / ENCODERS");
        tile(18,"PIN KEYS",NULL,u.state.pins & 1 ? C_OK : C_TEXT);
        tile(19, "CONTROLS", NULL, C_ACCENT);
        tile(20,"PIN KNOBS",NULL,u.state.pins & 2 ? C_OK : C_TEXT);
        for (int i = 0; i < 8; i++)
            tile(i, pl_lid_page[i], "KEYS", u.state.page == i ? C_ACCENT : C_TEXT);
        tile(8, u.state.target == 4 ? "DRUMS" : track(u.state.voice), "TARGET", C_MOD);
        for (int i = 0; i < 6; i++)
            tile(i + 9, pl_lid_bank[i], "KNOBS", !u.state.automatic && u.state.bank == i ? C_BSP : C_TEXT);
        break;
    case SELECT_VOICE:
        heading("TARGET");
        for (int i = 0; i < 5; i++)
            item(i, i == 4 ? "DRUMS" : track(i));
        break;
    case HOME:
        snprintf(u.title, sizeof u.title, "CONTROLS  /  %s  /  %s", pg, bank);
        for (int i = 0; i < 3; i++) {
            snprintf(b, sizeof b, "ENC %d", i + 1);
            draw_target(m, i, b, cfg.banks.turn[u.bank][i]);
        }
        item(3, "KEYS");
        tile(4, "LEARN", NULL, C_ACCENT);
        item(5, "SWITCH");
        item(6, "TEMPLATE");
        item(7, "COPY PAGE");
        item(8, "PROFILES");
        if (u.has_undo) item(9, "UNDO");
        item(10, "SET START");
        tile(11, "RESET", NULL, C_BAD);
        tile(12, pg, "EDIT PAGE +", C_ACCENT);
        tile(13, bank, "EDIT BANK +", C_BSP);
        tile(14, "CLEAR M/S", "MUTE / SOLO", C_DIM);
        break;
    case KEYS:
    case COPY_KEY:
    case LEARN:
        if (u.mode == LEARN)
            target_name(m, u.learn, u.title, sizeof u.title);
        else
            heading(u.mode == KEYS ? pg : "COPY FROM KEY");
        for (int i = 0; i < 12; i++)
            draw_key(m, i, &cfg.key[u.page][i]);
        if (u.mode == LEARN)
            for (int i = 0; i < 3; i++) {
                snprintf(b, sizeof b, "ENC %d", i + 1);
                item(i + 12, b);
            }
        break;
    case KEY:
        snprintf(u.title, sizeof u.title, "%s  /  K%02d", pg, u.k + 1);
        action_name(m, u.key.action, b, sizeof b);
        tile(0, "ACTION", b, C_ACCENT);
        if (u.key.action.kind >= LC_HOLD && u.key.action.kind <= LC_TOGGLE) {
            snprintf(d, sizeof d, "%u / %u", u.key.action.lo, u.key.action.hi);
            tile(1, families[u.key.action.kind], d, C_OK);
        }
        item(2, "COPY FROM");
        for (int i = 0; i < 3; i++) {
            snprintf(b, sizeof b, "+ ENC %d", i + 1);
            draw_target(m, i + 3, b, u.key.turn[i]);
        }
        item(6, "CLEAR KEY");
        item(7, "NO KNOBS");
        tile(8, "FILL", "GRIDS", C_OK);
        for (int i = 9; i <= 12; i++) {
            snprintf(b, sizeof b, "1/%d", 1 << (i - 7));
            tile(i, b, "STUTTER", C_OK);
        }
        tile(13, "ON / OFF", "GRIDS", C_OK);
        tile(14, "CENTER", "DJ FILTER", C_OK);
        break;
    case ENC: {
        snprintf(u.title, sizeof u.title, "%s  /  ENC %d", bank, u.i + 1);
        draw_target(m, 0, "TURN", u.banks.turn[u.bank][u.i]);
        action_name(m, u.banks.click[u.i], b, sizeof b);
        tile(1, "CLICK", b, C_ACCENT);
        int h = u.banks.hold[u.i];
        tile(2, "HOLD", h < 8 ? pl_lid_page[h] : h == LC_MENU ? "MENU" : "OFF", C_ACCENT);
        draw_target(m, 3, "PRESS + TURN", u.banks.push[u.i]);
        break;
    }
    case HOLD:
        heading("TEMPORARY KEYS");
        for (int i = 0; i < 8; i++)
            item(i, pl_lid_page[i]);
        item(8, "MENU");
        item(9, "OFF");
        break;
    case ACTION:
        heading("ACTION");
        for (int i = 0; i < 15; i++)
            if (possible(actions[i])) item(i, families[actions[i]]);
        break;
    case LIST:
        heading(families[u.kind]);
        for (int i = 0; i < 15 && i + u.offset < count(); i++) {
            action_name(m, (pl_lid_action_t){.kind = u.kind, .id = i + u.offset}, b, sizeof b);
            item(i, b);
        }
        break;
    case PAGES:
        heading("PARAMETER GROUP");
        for (int i = 0; i < 15 && i + u.offset < count(); i++) {
            int p = targets[i + u.offset];
            if (destination_ok(p)) item(i, group_name(p));
        }
        break;
    case TARGETS:
        heading(group_name(u.group));
        for (int i = 0; i < 15; i++) {
            pl_lid_target_t t = {u.group, i + 1};
            if (pl_lid_target_ok(t)) {
                target_name(m, t, b, sizeof b);
                item(i, b);
            }
        }
        break;
    case RANGE:
        draw_range(m);
        break;
    case TEMPLATE:
    case COPY_PAGE:
        snprintf(u.title, sizeof u.title, "%s > %s", u.mode == TEMPLATE ? "TEMPLATE" : "COPY PAGE", pg);
        for (int i = 0; i < 8; i++)
            item(i, pl_lid_page[i]);
        break;
    case PROFILES:
        heading("PROFILES");
        for (int i = 0; i < 8; i++) {
            snprintf(b, sizeof b, "%s  %d", i % 2 ? "SAVE" : "LOAD", i / 2 + 1);
            item(i, b);
        }
        break;
    case CONFIRM:
        if (u.confirm == REPLACE)
            snprintf(u.title, sizeof u.title, "%s > %s ?", pl_lid_page[u.copy], pg);
        else if (u.confirm == RESET)
            heading("RESET CONTROLS ?");
        else
            snprintf(u.title, sizeof u.title, "%s PROFILE %d ?", u.confirm == SAVE_PROFILE ? "SAVE" : "LOAD",
                     u.copy + 1);
        tile(4, "CONFIRM", NULL, C_BAD);
        break;
    }
}

static int feedback(uint32_t ms)
{
    if (ul_active() || !u.seen || ms - u.last_rx >= 1200) return LC_QUIET;
    return pl_lid_feedback(&u.state, u.toast && (int32_t)(u.toast - ms) > 0, ms - u.button_since);
}

int ul_preview(uint32_t ms)
{
    return feedback(ms) == LC_PREVIEW;
}

int ul_readout(const pl_model_t *m, uint32_t ms, char *name, size_t n, char *value, size_t v)
{
    if (feedback(ms) != LC_READOUT) {
        int bits = u.state.keys | (u.state.keys_hi << 8);
        if (!u.hold_mode || !bits || feedback(ms) != LC_HINT) return 0;
        int k = __builtin_ctz((unsigned)bits);
        if (bits & (bits - 1)) snprintf(name, n, "HOLD  /  MULTI");
        else snprintf(name, n, "K%02d  %s", k + 1, hold_name(k));
        char labels[3][24];
        for (int i = 0; i < 3; i++) target_label(m, u.state.turn[i], u.state.focus[i].track, labels[i], sizeof labels[i]);
        snprintf(value, v, "%.4s  %.4s  %.4s", labels[0], labels[1], labels[2]);
        return 1;
    }
    const pl_lid_state_t *s = &u.state;
    int enc = s->changed ? s->changed : s->input - LC_KEYS;
    char label[24];
    target_label(m, s->readout, s->readout_track, label, sizeof label);
    snprintf(name, n, "E%d  %s", enc, label);
    if (s->error && s->error <= LC_LOCK_FULL)
        snprintf(value, v, "%s", errors[s->error]);
    else
        snprintf(value, v, "%u", s->readout.page == LC_STEP && s->readout.enc == LC_CURSOR && !s->value ? 256u : (unsigned)s->value);
    return 1;
}

void ul_draw(const pl_model_t *m, uint32_t ms)
{
    const pl_lid_state_t *s = &u.state;
    int mode = feedback(ms);
    int hint = mode == LC_HINT && !u.hold_mode, preview = mode == LC_PREVIEW;
    ui_show(u.hint, hint);
    ui_show(u.box, ul_active() || preview);
    if (hint) {
        char b[192], name[3][24], text[32];
        for (int i = 0; i < 3; i++)
            target_label(m, s->turn[i], s->focus[i].track, name[i], sizeof name[i]);
        snprintf(text, sizeof text, "V%d", s->voice + 1);
        if (s->error && s->error <= LC_LOCK_FULL)
            snprintf(text, sizeof text, "%s", errors[s->error]);
        else if (s->input > 0 && s->input <= 12) {
            pl_lid_action_t a =
                s->layer == LC_MENU ? pl_lid_menu(s->input - 1) : cfg.key[s->layer][s->input - 1].action;
            action_name(m, a, text, sizeof text);
            if (a.kind == LC_MUTE || a.kind == LC_SOLO) {
                int on = a.kind == LC_MUTE ? ((s->muted | (s->muted_hi << 8)) >> a.id) & 1 : s->solo == a.id;
                snprintf(text, sizeof text, "%s %s %s", a.kind == LC_MUTE ? "MUTE" : "SOLO", track(a.id),
                         on ? "ON" : "OFF");
            }
        }
        snprintf(b, sizeof b, "%s  /  %s     %s\n1 %.13s   2 %.13s   3 %.13s",
                 s->layer == LC_MENU ? "MENU" : pl_lid_page[s->layer], pl_lid_bank[s->bank], text, name[0], name[1],
                 name[2]);
        ui_text(u.hint_text, b);
    }
    if (!ul_active() && !preview) return;
    u.visible = 0;
    if (preview || u.mode == MAP_ONLY) {
        int bits = s->keys | (s->keys_hi << 8);
        for (int i = 0; i < 12; i++) {
            if (u.hold_mode) {
                draw_hold_key(i, (bits >> i) & 1);
                continue;
            }
            pl_lid_action_t a = s->layer == LC_MENU ? pl_lid_menu(i) : cfg.key[s->layer][i].action;
            char name[32], id[16];
            snprintf(id, sizeof id, "K%02d", i + 1);
            action_name(m, a, name, sizeof name);
            int off = a.kind == LC_MUTE && ((s->muted | (s->muted_hi << 8)) & (1u << a.id));
            tile(i, name, id, (bits >> i) & 1 ? C_ACCENT : off ? C_BAD : C_TEXT);
        }
        for (int i = 0; i < LC_ENCS; i++) {
            if (u.hold_mode) {
                char text[40];
                ul_knob_text(m, i, text, sizeof text);
                tile(i + 12, text, NULL, C_BSP);
            } else {
                draw_target(m, i + 12, i == 0 ? "E1" : i == 1 ? "E2" : "E3", s->turn[i]);
            }
        }
        if (u.mode == MAP_ONLY) {
            item(17, "CLOSE");
            const char *toggle = u.pending ? "SYNC" : bits || s->buttons ? "RELEASE" :
                                 u.hold_mode ? "HOLD ON" : "HOLD OFF";
            tile(18, toggle, NULL, u.pending ? C_WARN : u.hold_mode ? C_OK : C_TEXT);
            item(19, "EDIT HOLD");
            item(20, u.hold_mode ? "CLOSE" : "LAYOUTS");
        }
        tile(16, u.pending ? "SYNC" : u.hold_mode ? "HOLD / E1 E2 E3" :
                 s->layer == LC_MENU ? "KEYS / KNOBS" : pl_lid_page[s->layer], NULL, C_ACCENT);
    } else {

        draw_page(m);
        item(15, u.mode == QUICK ? "MAP" : "BACK");
        tile(16, u.failed ? "SAVE / LOAD ERROR" : u.title, NULL, u.failed ? C_BAD : C_TEXT);
        item(17, "CLOSE");
        if (u.mode == KEY || u.mode == ENC || u.mode == HOLD_EDIT) tile(20, "SAVE", NULL, C_OK);
        if (u.offset) item(18, "PREV");
        if (u.offset + CELLS < count()) item(20, "NEXT");
        if (u.mode == PAGES && u.dest != DEST_LEARN && u.dest != DEST_PARAM) item(19, "OFF");
        if (u.mode == HOME || u.mode == LEARN || u.mode == KEYS || u.mode == HOLD_KEYS) {
            int online = u.seen && ms - u.last_rx < 1200;
            const char *status = !online       ? "NO SYNTH"
                                 : u.pending   ? "SYNC"
                                 : !s->online  ? "NO LID"
                                 : !s->capture ? "WAIT"
                                               : "PRESS KEY";
            tile(19, status, NULL, s->capture && online ? C_OK : C_WARN);
        }
    }
    if (u.visible != u.shown || u.changed) {
        u.shown = u.visible;
        u.changed = 0;
        lv_obj_invalidate(u.box);
    }
}
