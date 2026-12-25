// Экран секвенсера: вид ТАКТ (тулбар, такты A-H, два яруса по 8 полос) и вид ПЕСНЯ (8 строк тактов с повтором).
// Полосы рисуются пальцем, кнопки срабатывают в начале касания, как на экране Grids.
#include <stdio.h>
#include <string.h>

#include "link.h"
#include "pl_labels.h"
#include "pl_mod.h"
#include "pl_pick.h"
#include "pl_seq_ui.h"
#include "ui_priv.h"
#include "ui_lid.h"

#define C_CELL 0x26221c
#define C_REST 0x5f574a
#define CELL_CHOICES (PL_SEQ_PATS + 1) // A-H и «пусто»
#define REP_CHOICES 16

enum { PICK_NONE, PICK_CELL, PICK_REP, PICK_SCALE, PICK_LEN, PICK_DIV, PICK_SETTINGS, PICK_BRUSH, PICK_VOICES, PICK_ROUTE1, PICK_ROUTE2, PICK_LOCK, PICK_LOCK_VALUE, PICK_COPY };

static const uint16_t LEN_CHOICES[] = {1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 24, 32, 48, 64, 96, 128, 256};
#define LEN_CHOICES_N (int)(sizeof LEN_CHOICES / sizeof LEN_CHOICES[0])

static struct {
    lv_obj_t *box, *tool, *tier[2], *song, *mark, *cell_mark, *pick;
    int synth, view, brush;
    int touch, id, arg, row;
    int page, follow;
    pl_seq_drag_t drag;
    int bpm0, bpm_drag; // темп в начале хода пальца; идёт ход
    int picking, pick_row, pick_cell;
    const pl_model_t *m; // для отрисовки: задаётся в us_draw под локом
    // нарисовано
    uint8_t drawn_pat[2][9], drawn_song[PL_SEQ_ROWS * (PL_SEQ_CELLS + 1)];
    uint8_t drawn_lock[2][8];
    int drawn_tool, drawn_tier_ok, drawn_song_ok, drawn_mark, drawn_cell_mark, drawn_pick;
    int drawn_page, drawn_follow, drawn_held_step;
    int lock_step, lock_enc, lock_full;
    int held_step; // шаг, удерживаемый кистью LOCK (-1 если нет)
    int focus, drawn_focus;
} g;

void us_cursor(int step)
{
    g.follow = 0;
    g.page = step / 16;
    g.focus = step % 16;
}

int us_step_index(void) { return g.page * 16 + g.focus; }


static int cur_pages(const pl_seq_dump_t *d)
{
    return d ? (d->len[d->edit] - 1) / 16 + 1 : 1;
}

static const char *const BRUSH[PL_SEQ_BRUSHES] = {"NOTE", "ACC", "SLIDE", "OCT", "RTG", "LOCK"};
// Лад такта: TONAL - со страницы 9, дальше лады её SCALE.
static const char *const SCALE[PL_SEQ_SCALES] = {"TONAL", "CHROM", "MAJOR", "MINOR", "DORIAN",
                                                 "PHRYG", "MIXO",  "HMIN",  "PENTA"};
static const char *const DIV[PL_SEQ_DIVS] = {"1/16", "1/32", "1/8", "1/4", "1/16T", "1/8T"};

static const pl_seq_dump_t *seq(const pl_model_t *m)
{
    return (m->seq_have >> g.synth & 1) ? &m->seq[g.synth] : NULL;
}

static uint32_t synth_color(void)
{
    return g.synth < 2 ? pl_page_color(PL_PAGE_SYNTH1 + g.synth) : pl_page_color(PL_PAGE_LAYER1 + (g.synth - 2));
}

static void route_tag(int mode, int target, char buf[12])
{
    static const char *const NAME[PL_ROUTES] = {"", "LYR", "DUO", "POLY"};
    if (mode <= PL_ROUTE_OWN || mode >= PL_ROUTES) {
        snprintf(buf, 12, "OWN");
    } else {
        snprintf(buf, 12, "%s V%d", NAME[mode], target + 1);
    }
}

typedef struct {
    uint8_t mode, target;
} route_opt_t;

// Варианты маршрута голоса: OWN и LAYER/DUO/POLY на каждый голос в OWN (кроме себя).
static int route_options(const pl_model_t *m, int voice, route_opt_t out[1 + 3 * PL_VOICES])
{
    int n = 0;
    out[n++] = (route_opt_t){PL_ROUTE_OWN, (uint8_t)voice};
    for (int t = 0; t < PL_VOICES; t++) {
        if (!m || t == voice || m->route[t].mode != PL_ROUTE_OWN) {
            continue;
        }
        out[n++] = (route_opt_t){PL_ROUTE_LAYER, (uint8_t)t};
        out[n++] = (route_opt_t){PL_ROUTE_DUO, (uint8_t)t};
        out[n++] = (route_opt_t){PL_ROUTE_POLY, (uint8_t)t};
    }
    return n;
}

static const struct {
    uint8_t mode3, target3, mode4, target4;
} PRESETS[4] = {
    {PL_ROUTE_LAYER, 0, PL_ROUTE_LAYER, 1},
    {PL_ROUTE_LAYER, 0, PL_ROUTE_OWN, 3},
    {PL_ROUTE_LAYER, 0, PL_ROUTE_LAYER, 0},
    {PL_ROUTE_OWN, 2, PL_ROUTE_OWN, 3},
};

static int route_preset_of(const pl_model_t *m)
{
    if (!m) {
        return -1;
    }
    for (int i = 0; i < 4; i++) {
        int ok3 = m->route[2].mode == PRESETS[i].mode3 &&
                  (PRESETS[i].mode3 == PL_ROUTE_OWN || m->route[2].target == PRESETS[i].target3);
        int ok4 = m->route[3].mode == PRESETS[i].mode4 &&
                  (PRESETS[i].mode4 == PL_ROUTE_OWN || m->route[3].target == PRESETS[i].target4);
        if (ok3 && ok4) {
            return i;
        }
    }
    return -1;
}


static int shown_bpm(const pl_model_t *m)
{
    const pl_seq_dump_t *d = seq(m);
    if (!d) {
        return 0;
    }
    int pos = m->seq_pos[g.synth].bpm;
    return g.bpm_drag || pos == 0 ? d->bpm : pos; // свой ход пальца - сразу, иначе темп, по которому идём
}

static void area_of(lv_obj_t *o, int x, int y, int w, int h, lv_area_t *a)
{
    lv_area_t base;
    lv_obj_get_coords(o, &base);
    a->x1 = base.x1 + x;
    a->y1 = base.y1 + y;
    a->x2 = a->x1 + w - 1;
    a->y2 = a->y1 + h - 1;
}

// Кнопка: плашка, рамка (подсвечена - цветом c) и подпись по центру.
static void button(lv_layer_t *layer, const lv_area_t *a, const char *text, int on, uint32_t c)
{
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 10;
    f.color = lv_color_hex(C_TILE);
    lv_draw_fill(layer, &f, a);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 10;
    b.width = on ? 2 : 1;
    b.color = lv_color_hex(on ? c : C_TILE_BRD);
    lv_draw_border(layer, &b, a);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_17;
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text = text;
    l.text_local = 1;
    l.color = lv_color_hex(on ? c : C_TEXT);
    int text_h = strchr(text, '\n') ? 38 : 16;
    lv_area_t ta = {a->x1 + 2, a->y1 + (a->y2 - a->y1 + 1 - text_h) / 2, a->x2 - 2, a->y2};
    lv_draw_label(layer, &l, &ta);
}

// Элемент раскладки: координаты pl_seq_* - экранные, как и у области отрисовки.
static void rect_area(int id, int idx, int row, lv_area_t *a)
{
    int x, y, w, h;
    pl_seq_rect(g.view, id, idx, row, &x, &y, &w, &h);
    *a = (lv_area_t){x, y, x + w - 1, y + h - 1};
}

static void tool_draw(lv_event_t *e)
{
    const pl_model_t *m = g.m;
    const pl_seq_dump_t *d = m ? seq(m) : NULL;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    char buf[32];
    uint32_t sc = synth_color();
    static const char *const SYNTH_NAMES[] = {"V1", "V2", "V3", "V4"};
    rect_area(PL_ST_SYNTH, 0, 0, &a);
    snprintf(buf, sizeof buf, "%s%s", SYNTH_NAMES[g.synth % PL_SEQ_SYNTHS],
             m && m->route[g.synth % PL_SEQ_SYNTHS].mode != PL_ROUTE_OWN ? "*" : "");
    button(layer, &a, buf, 1, sc);
    rect_area(PL_ST_VIEW, 0, 0, &a);
    button(layer, &a, g.view == PL_SEQ_PATTERN ? "PATTERN" : "SONG", 0, 0);
    snprintf(buf, sizeof buf, d ? "%d BPM" : "-", shown_bpm(m));
    rect_area(PL_ST_BPM, 0, 0, &a);
    button(layer, &a, buf, g.bpm_drag, C_ACCENT);
    rect_area(PL_ST_VOICES, 0, 0, &a);
    button(layer, &a, "VOICES", 0, 0);
    if (g.view == PL_SEQ_SONG) return;
    rect_area(PL_ST_SETTINGS, 0, 0, &a);
    snprintf(buf, sizeof buf, "%d ST %s", d ? d->len[d->edit] : 16, d ? DIV[d->div[d->edit]] : "x1");
    button(layer, &a, buf, 0, 0);
    rect_area(PL_ST_BRUSH, 0, 0, &a);
    button(layer, &a, BRUSH[g.brush], g.brush != PL_SEQ_BRUSH_NOTE, C_ACCENT);

    int pages = cur_pages(d);
    if (g.page >= pages) g.page = pages - 1;
    rect_area(PL_ST_PAGE_PREV, 0, 0, &a);
    button(layer, &a, "<", g.page > 0, sc);
    rect_area(PL_ST_PAGE_NEXT, 0, 0, &a);
    button(layer, &a, ">", g.page + 1 < pages, sc);
    rect_area(PL_ST_FOLLOW, 0, 0, &a);
    snprintf(buf, sizeof buf, "%d/%d", g.page + 1, pages);
    button(layer, &a, buf, g.follow, sc);
    rect_area(PL_ST_DUP, 0, 0, &a);
    button(layer, &a, "DUP", d && d->len[d->edit] < PL_SEQ_STEPS, sc);

    for (int p = 0; p < PL_SEQ_PATS; p++) {
        char name[2] = {(char)('A' + p), 0};
        rect_area(PL_ST_PAT, p, 0, &a);
        button(layer, &a, name, d && d->edit == p, sc);
    }
}

static int tool_key(const pl_model_t *m)
{
    const pl_seq_dump_t *d = seq(m);
    uint32_t h = 2166136261u;
#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    MIX(g.synth);
    MIX(g.view);
    MIX(g.brush);
    MIX(g.bpm_drag);
    MIX(g.page);
    MIX(g.follow);
    MIX(d ? 1 : 0);
    for (int q = 0; q < PL_VOICES; q++) {
        MIX(m ? m->route[q].mode : 0);
        MIX(m ? m->route[q].target : 0);
    }
    if (d) {
        MIX(d->edit);
        MIX(d->oct[d->edit]);
        MIX(d->scale[d->edit]);
        MIX(d->len[d->edit]);
        MIX(d->div[d->edit]);
        MIX(shown_bpm(m));
    }
#undef MIX
    return (int)h;
}


// Ярус шагов: полоса до своей ступени, яркая шапка - акцент, перемычка к соседу - слайд, точка внизу - пауза,
// разрезы полосы - ретриггер.
static void tier_draw(lv_event_t *e)
{
    int tier = (int)(intptr_t)lv_event_get_user_data(e);
    const pl_seq_dump_t *d = g.m ? seq(g.m) : NULL;
    if (!d) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    const uint8_t *pat = d->pat[d->edit] + g.page * 16;
    uint32_t sc = synth_color();
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    for (int i = 0; i < 8; i++) {
        int s = tier * 8 + i, x, y, w, h;
        pl_seq_rect(PL_SEQ_PATTERN, PL_ST_BAR, s, 0, &x, &y, &w, &h);
        int top = y;
        lv_area_t col;
        area_of(lv_event_get_target_obj(e), x + 3, 0, w - 6, h, &col);
        int global_step = g.page * 16 + s;
        int active = d && global_step < d->len[d->edit];
        f.radius = 6;
        f.color = lv_color_hex(!active ? ui_mix(C_BG, sc, 45) : (i / 4) % 2 ? C_TILE_EMPTY : C_TILE); // доли по 4 шага
        lv_draw_fill(layer, &f, &col);
        int deg = pat[s] & PL_SEQ_DEG;
        int has_lock = g.m && g.m->seq_has_lock[g.synth][d->edit][global_step];
        if (!active || deg == PL_SEQ_REST) {
            if (active) {
                lv_area_t dot;
                area_of(lv_event_get_target_obj(e), x + w / 2 - 4, h - 13, 8, 8, &dot);
                f.radius = 4;
                f.color = lv_color_hex(has_lock ? C_ACCENT : C_REST);
                lv_draw_fill(layer, &f, &dot);
            }
            if (active && (global_step == g.held_step || s == g.focus)) {
                lv_draw_border_dsc_t hb;
                lv_draw_border_dsc_init(&hb);
                hb.radius = 6;
                hb.width = 2;
                hb.color = lv_color_hex(global_step == g.held_step ? C_ACCENT : C_BSP);
                lv_draw_border(layer, &hb, &col);
            }
            continue;
        }
        // Верх полосы - верх клетки её уровня.
        int yt = 0;
        while (yt < h && pl_seq_level(s, top + yt) > deg + 1) {
            yt++;
        }
        int yb = 0;
        while (yb < h && pl_seq_level(s, top + yb) > 0) {
            yb++;
        }
        lv_area_t bar;
        area_of(lv_event_get_target_obj(e), x + 8, yt, w - 16, yb - yt, &bar);
        f.radius = 4;
        int acc = (pat[s] & PL_SEQ_ACC) != 0;
        f.color = lv_color_hex(ui_mix(C_BG, sc, acc ? 220 : 150)); // акцент - полоса ярче и шапка выше
        lv_draw_fill(layer, &f, &bar);
        lv_area_t cap;
        area_of(lv_event_get_target_obj(e), x + 8, yt, w - 16, acc ? 12 : 8, &cap);
        f.color = lv_color_hex(pl_seq_cap_color(pat[s], sc));
        lv_draw_fill(layer, &f, &cap);
        // Ретриггер: полоса разрезана на 2 или 3 доли.
        int hits = pl_seq_hits(pat[s]);
        for (int c = 1; c < hits; c++) {
            lv_area_t cut;
            area_of(lv_event_get_target_obj(e), x + 8 + c * (w - 16) / hits - 2, yt, 4, yb - yt, &cut);
            f.radius = 0;
            f.color = lv_color_hex(C_BG);
            lv_draw_fill(layer, &f, &cut);
        }
        if (pl_seq_slides(pat[s]) && i < 7 && global_step < PL_SEQ_STEPS - 1) {
            lv_area_t br;
            area_of(lv_event_get_target_obj(e), x + w - 8, yt + 2, 16, 4, &br);
            f.radius = 2;
            f.color = lv_color_hex(C_TEXT);
            lv_draw_fill(layer, &f, &br);
        }
        if (pat[s] & PL_SEQ_UP) { // октава вверх: голубая черта у низа полосы
            lv_area_t up;
            area_of(lv_event_get_target_obj(e), x + 12, yb - 10, w - 24, 4, &up);
            f.radius = 2;
            f.color = lv_color_hex(C_BSP);
            lv_draw_fill(layer, &f, &up);
        }
        if (has_lock) {
            lv_area_t lk;
            area_of(lv_event_get_target_obj(e), x + w / 2 - 3, yb - 6, 6, 4, &lk);
            f.radius = 2;
            f.color = lv_color_hex(C_ACCENT);
            lv_draw_fill(layer, &f, &lk);
        }
        if (global_step == g.held_step || s == g.focus) {
            lv_draw_border_dsc_t hb;
            lv_draw_border_dsc_init(&hb);
            hb.radius = 6;
            hb.width = 2;
            hb.color = lv_color_hex(global_step == g.held_step ? C_ACCENT : C_BSP);
            lv_draw_border(layer, &hb, &col);
        }
    }
}

static void song_draw(lv_event_t *e)
{
    const pl_seq_dump_t *d = g.m ? seq(g.m) : NULL;
    if (!d) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    uint32_t sc = synth_color();
    char buf[8];
    for (int r = 0; r < PL_SEQ_ROWS; r++) {
        lv_area_t a;
        for (int c = 0; c < PL_SEQ_CELLS; c++) {
            int p = d->cell[r][c];
            buf[0] = p < PL_SEQ_PATS ? (char)('A' + p) : 0;
            buf[1] = 0;
            rect_area(PL_ST_CELL, c, r, &a);
            button(layer, &a, buf, p < PL_SEQ_PATS, sc);
        }
        snprintf(buf, sizeof buf, "x%d", d->rep[r]);
        rect_area(PL_ST_REP, 0, r, &a);
        button(layer, &a, buf, 0, 0);
    }
}

static int pick_n(void)
{
    if (g.picking == PICK_ROUTE1 || g.picking == PICK_ROUTE2) {
        route_opt_t opt[1 + 3 * PL_VOICES];
        return route_options(g.m, g.picking == PICK_ROUTE1 ? 2 : 3, opt);
    }
    return g.picking == PICK_CELL ? CELL_CHOICES
           : g.picking == PICK_SCALE ? PL_SEQ_SCALES
           : g.picking == PICK_COPY ? 16
           : g.picking == PICK_LOCK ? 16
           : g.picking == PICK_LOCK_VALUE ? 8
           : g.picking == PICK_SETTINGS ? 9
           : g.picking == PICK_BRUSH ? PL_SEQ_BRUSHES
           : g.picking == PICK_VOICES ? 7
           : g.picking == PICK_LEN ? LEN_CHOICES_N + 3
           : g.picking == PICK_DIV ? PL_SEQ_DIVS
           : REP_CHOICES;
}

// Сетка выбора: такт ячейки (A-H и «-»), повтор строки (x1..x16) или лад такта, как выбор из списка на страницах.
static void pick_draw(lv_event_t *e)
{
    const pl_seq_dump_t *d = g.m ? seq(g.m) : NULL;
    if (!d || g.picking == PICK_NONE) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    int n = pick_n();
    int cur = -1;
    if (g.picking == PICK_SCALE) {
        cur = d->scale[d->edit];
    } else if (g.picking == PICK_CELL) {
        cur = d->cell[g.pick_row][g.pick_cell] < PL_SEQ_PATS ? d->cell[g.pick_row][g.pick_cell] : PL_SEQ_PATS;
    } else if (g.picking == PICK_LEN) {
        int target = d->len[d->edit];
        for (int i = 0; i < LEN_CHOICES_N; i++) {
            if (LEN_CHOICES[i] <= target) cur = i;
        }
    } else if (g.picking == PICK_DIV) {
        cur = d->div[d->edit];
    } else if (g.picking == PICK_VOICES) {
        cur = route_preset_of(g.m);
    } else if (g.picking == PICK_ROUTE1 || g.picking == PICK_ROUTE2) {
        int voice = g.picking == PICK_ROUTE1 ? 2 : 3;
        route_opt_t opt[1 + 3 * PL_VOICES];
        int no = route_options(g.m, voice, opt);
        for (int i = 0; i < no; i++) {
            int on = opt[i].mode == g.m->route[voice].mode &&
                     (opt[i].mode == PL_ROUTE_OWN || opt[i].target == g.m->route[voice].target);
            if (on) {
                cur = i;
            }
        }
    } else if (g.picking == PICK_REP) {
        cur = d->rep[g.pick_row] - 1;
    }
    if (g.picking == PICK_VOICES) {
        lv_draw_label_dsc_t title;
        lv_draw_label_dsc_init(&title);
        title.font = &bc_17;
        title.align = LV_TEXT_ALIGN_CENTER;
        title.color = lv_color_hex(C_TEXT);
        title.text = "GLOBAL VOICES - V1..V4";
        lv_area_t a = {6, 52, 473, 76};
        lv_draw_label(layer, &title, &a);
    }
    char buf[64];
    for (int s = 0; s < n; s++) {
        int x, y, w, h;
        pl_pick_rect(n, s, &x, &y, &w, &h);
        lv_area_t a;
        area_of(g.pick, x, y - UI_TOP_H, w, h, &a);
        if (g.picking == PICK_SCALE) {
            snprintf(buf, sizeof buf, "%s", SCALE[s]);
        } else if (g.picking == PICK_CELL) {
            snprintf(buf, sizeof buf, "%c", s < PL_SEQ_PATS ? 'A' + s : '-');
        } else if (g.picking == PICK_LEN) {
            if (s < LEN_CHOICES_N) snprintf(buf, sizeof buf, "%d ST", LEN_CHOICES[s]);
            else snprintf(buf, sizeof buf, "%s %d", s == LEN_CHOICES_N ? "-1" : s == LEN_CHOICES_N + 1 ? "+1" : "DONE", d->len[d->edit]);
        } else if (g.picking == PICK_COPY) {
            snprintf(buf, sizeof buf, "%d -> %d%s", g.page + 1, s + 1, g.lock_full ? " FULL" : "");
        } else if (g.picking == PICK_LOCK) {
            if (s < 14) {
                int page = g.synth < 2 ? PL_PAGE_SYNTH1 + g.synth : PL_PAGE_LAYER1 + g.synth - 2;
                const char *label = pl_knob_label(page, s + 2, g.m->raw[page]);
                int val = pl_model_seq_lock_value(g.m, g.synth, d->edit, g.lock_step, s + 2);
                if (val >= 0) snprintf(buf, sizeof buf, "%s %d", label ? label : "-", val);
                else snprintf(buf, sizeof buf, "%s %s", label ? label : "-", pl_mod_can_target(g.m, page, s + 2) ? "--" : "N/A");
            } else if (s == 14) snprintf(buf, sizeof buf, "CLEAR STEP");
            else snprintf(buf, sizeof buf, "S%d %d/64 OK", g.lock_step + 1, g.m->seq_nlocks[g.synth][d->edit]);
        } else if (g.picking == PICK_LOCK_VALUE) {
            static const char *const names[] = {"-16", "-1", "+1", "+16", "0", "127", "DELETE", "BACK"};
            int val = pl_model_seq_lock_value(g.m, g.synth, d->edit, g.lock_step, g.lock_enc);
            snprintf(buf, sizeof buf, "%s (%d)%s", names[s], val, g.lock_full ? " FULL" : "");
        } else if (g.picking == PICK_SETTINGS) {
            static const char *const names[] = {"LENGTH", "RATE", "SCALE", "OCT -", "OCT +", "DUPLICATE", "VOICES", "COPY PAGE", "DONE"};
            snprintf(buf, sizeof buf, "%s", s == 5 && g.lock_full ? "FULL / MAX" : names[s]);
        } else if (g.picking == PICK_BRUSH) {
            snprintf(buf, sizeof buf, "%s", BRUSH[s]);
        } else if (g.picking == PICK_VOICES) {
            static const char *const names[] = {"2+2", "2+1+1", "3+1", "1+1+1+1", "V3 ROUTE", "V4 ROUTE", "DONE"};
            if (s == 4 || s == 5) {
                char tag[12];
                int voice = s - 2; // V3 = 2, V4 = 3
                route_tag(g.m->route[voice].mode, g.m->route[voice].target, tag);
                snprintf(buf, sizeof buf, "V%d: %s\n%s", s - 1, tag,
                         g.m->raw[PL_PAGE_LAYER1 + s - 4][1] == PL_TYPE_OFF ? "TYPE OFF" : "TYPE ON");
            } else {
                static const char *const mapping[] = {"V3>V1 V4>V2", "V3>V1 V4 OWN", "V3+V4>V1", "ALL OWN"};
                if (s < 4) snprintf(buf, sizeof buf, "%s\n%s", names[s], mapping[s]);
                else snprintf(buf, sizeof buf, "%s", names[s]);
            }
        } else if (g.picking == PICK_ROUTE1 || g.picking == PICK_ROUTE2) {
            int voice = g.picking == PICK_ROUTE1 ? 2 : 3;
            route_opt_t opt[1 + 3 * PL_VOICES];
            int no = route_options(g.m, voice, opt);
            if (s < no) {
                if (opt[s].mode == PL_ROUTE_OWN) snprintf(buf, sizeof buf, "OWN TRACK");
                else {
                    static const char *const MN[PL_ROUTES] = {"", "LAYER", "DUO", "POLY"};
                    snprintf(buf, sizeof buf, "%s V%d", MN[opt[s].mode], opt[s].target + 1);
                }
            } else {
                buf[0] = 0;
            }
        } else if (g.picking == PICK_DIV) {
            snprintf(buf, sizeof buf, "%s", DIV[s]);
        } else {
            snprintf(buf, sizeof buf, "x%d", s + 1);
        }
        button(layer, &a, buf, s == cur, synth_color());
    }
}

void us_build(lv_obj_t *scr)
{
    g.follow = 1;
    g.page = 0;
    g.held_step = -1;
    g.drawn_held_step = -1;
    memset(g.drawn_lock, 0, sizeof g.drawn_lock);
    g.box = ui_box(scr, 0, UI_WORK_Y, UI_W, UI_WORK_H, C_BG);
    g.tool = ui_box(g.box, 0, 0, UI_W, 154 - UI_WORK_Y, C_BG); // тулбар и такты A-H
    lv_obj_add_event_cb(g.tool, tool_draw, LV_EVENT_DRAW_MAIN, NULL);
    for (int t = 0; t < 2; t++) {
        int x, y, w, h;
        pl_seq_rect(PL_SEQ_PATTERN, PL_ST_BAR, t * 8, 0, &x, &y, &w, &h);
        g.tier[t] = ui_box(g.box, 0, y - UI_WORK_Y, UI_W, h, C_BG);
        lv_obj_add_event_cb(g.tier[t], tier_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)t);
    }
    g.mark = ui_box(g.box, 0, 0, 44, 4, C_ACCENT); // бегущий шаг над ярусом
    lv_obj_set_style_radius(g.mark, 2, 0);
    g.song = ui_box(g.box, 0, 118 - UI_WORK_Y, UI_W, UI_WORK_H - 118, C_BG);
    lv_obj_add_event_cb(g.song, song_draw, LV_EVENT_DRAW_MAIN, NULL);
    g.cell_mark = ui_box(g.box, 0, 0, 10, 10, C_BG); // играющая ячейка: рамка поверх
    lv_obj_set_style_bg_opa(g.cell_mark, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g.cell_mark, 3, 0);
    lv_obj_set_style_border_color(g.cell_mark, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_radius(g.cell_mark, 10, 0);
    g.pick = ui_box(scr, 0, UI_TOP_H, UI_W, UI_W - UI_TOP_H, C_BG);
    lv_obj_add_event_cb(g.pick, pick_draw, LV_EVENT_DRAW_MAIN, NULL);
    g.drawn_tool = g.drawn_mark = g.drawn_cell_mark = g.drawn_pick = -1;
    g.drawn_tier_ok = g.drawn_song_ok = 0;
    ui_show(g.box, 0);
    ui_show(g.pick, 0);
}

void us_show(int on)
{
    ui_show(g.box, on);
    if (!on) {
        us_release();
        us_close_pick();
        ui_show(g.pick, 0);
    }
}

void us_set_synth(int synth)
{
    int s = (synth >= 0 && synth < PL_SEQ_SYNTHS) ? synth : 0;
    if (s != g.synth) {
        us_release();
        us_close_pick();
        g.synth = s;
        g.drawn_tier_ok = g.drawn_song_ok = 0;
    }
}


int us_picking(void)
{
    return g.picking != PICK_NONE;
}

void us_close_pick(void)
{
    if (g.picking == PICK_LOCK || g.picking == PICK_LOCK_VALUE) link_seq_hold(g.synth, 0, 0, 0);
    g.picking = PICK_NONE;
}

void us_draw(const pl_model_t *m)
{
    g.m = m;
    const pl_seq_dump_t *d = seq(m);
    int pages = cur_pages(d);
    if (g.page >= pages) {
        g.page = pages - 1;
        g.drawn_tier_ok = 0;
    }
    const pl_seq_pos_t *p = &m->seq_pos[g.synth];
    int playing = d && d->run;
    if (g.follow && playing && p->pat == d->edit && !g.touch) {
        int target_page = p->step / 16;
        if (target_page >= pages) target_page = pages - 1;
        if (target_page != g.page) {
            g.page = target_page;
            g.drawn_tier_ok = 0;
        }
    }
    int pattern = g.view == PL_SEQ_PATTERN && !g.picking;
    ui_show(g.tier[0], pattern);
    ui_show(g.tier[1], pattern);
    ui_show(g.song, g.view == PL_SEQ_SONG && !g.picking);
    ui_show(g.pick, g.picking != PICK_NONE);
    ui_show(g.tool, !g.picking);
    int k = tool_key(m);
    if (k != g.drawn_tool) {
        g.drawn_tool = k;
        lv_obj_invalidate(g.tool);
    }
    if (d && pattern) {
        const uint8_t *pat = d->pat[d->edit] + g.page * 16;
        const uint8_t *lks = m ? m->seq_has_lock[g.synth][d->edit] + g.page * 16 : NULL;
        for (int t = 0; t < 2; t++) {
            if (!g.drawn_tier_ok || g.drawn_page != g.page ||
                memcmp(g.drawn_pat[t], pat + t * 8, 8) != 0 ||
                (lks && memcmp(g.drawn_lock[t], lks + t * 8, 8) != 0) ||
                g.drawn_held_step != g.held_step || g.drawn_focus != g.focus) {
                memcpy(g.drawn_pat[t], pat + t * 8, 8);
                if (lks) {
                    memcpy(g.drawn_lock[t], lks + t * 8, 8);
                } else {
                    memset(g.drawn_lock[t], 0, 8);
                }
                lv_obj_invalidate(g.tier[t]);
            }
        }
        g.drawn_page = g.page;
        g.drawn_held_step = g.held_step;
        g.drawn_focus = g.focus;
        g.drawn_tier_ok = 1;
    } else if (!d) {
        g.drawn_tier_ok = 0;
    }
    if (d && g.view == PL_SEQ_SONG) {
        uint8_t key[sizeof g.drawn_song];
        for (int r = 0; r < PL_SEQ_ROWS; r++) {
            memcpy(key + r * (PL_SEQ_CELLS + 1), d->cell[r], PL_SEQ_CELLS);
            key[r * (PL_SEQ_CELLS + 1) + PL_SEQ_CELLS] = d->rep[r];
        }
        if (!g.drawn_song_ok || memcmp(key, g.drawn_song, sizeof key) != 0) {
            memcpy(g.drawn_song, key, sizeof key);
            lv_obj_invalidate(g.song);
            g.drawn_song_ok = 1;
        }
    }
    int pick_key = g.picking ? (g.picking << 16 | g.pick_row << 8 | g.pick_cell) ^
                                    (d ? (d->cell[g.pick_row][g.pick_cell] << 20 | d->rep[g.pick_row] << 28 |
                                          d->scale[d->edit] << 12)
                                       : 0)
                              : 0;
    if (g.picking == PICK_VOICES || g.picking == PICK_ROUTE1 || g.picking == PICK_ROUTE2 || g.picking == PICK_LOCK || g.picking == PICK_LOCK_VALUE) pick_key ^= (int)m->last_rx_ms;
    if (pick_key != g.drawn_pick) {
        g.drawn_pick = pick_key;
        lv_obj_invalidate(g.pick);
    }
    // Бегущий шаг: на виде такта, если играет такт экрана; на песне - рамка играющей ячейки.
    int mark = pattern && playing && p->pat == d->edit && (p->step / 16) == g.page ? p->step % 16 : -1;
    if (mark != g.drawn_mark) {
        ui_show(g.mark, mark >= 0);
        if (mark >= 0) {
            int x, y, w, h;
            pl_seq_rect(PL_SEQ_PATTERN, PL_ST_BAR, mark, 0, &x, &y, &w, &h);
            lv_obj_set_pos(g.mark, x + 8, y - UI_WORK_Y - 5);
        }
        g.drawn_mark = mark;
    }
    int cm = g.view == PL_SEQ_SONG && !g.picking && playing && p->row < PL_SEQ_ROWS && p->cell < PL_SEQ_CELLS &&
                     d->cell[p->row][p->cell] < PL_SEQ_PATS
                 ? p->row * PL_SEQ_CELLS + p->cell
                 : -1;
    if (cm != g.drawn_cell_mark) {
        ui_show(g.cell_mark, cm >= 0);
        if (cm >= 0) {
            int x, y, w, h;
            pl_seq_rect(PL_SEQ_SONG, PL_ST_CELL, cm % PL_SEQ_CELLS, cm / PL_SEQ_CELLS, &x, &y, &w, &h);
            lv_obj_set_pos(g.cell_mark, x, y - UI_WORK_Y);
            lv_obj_set_size(g.cell_mark, w, h);
        }
        g.drawn_cell_mark = cm;
    }
}

static void send_step(pl_model_t *m, int step)
{
    const pl_seq_dump_t *d = seq(m);
    link_seq_step(g.synth, d->edit, step, d->pat[d->edit][step]);
}

static void set_oct(pl_model_t *m, int dir)
{
    const pl_seq_dump_t *d = seq(m);
    int oct = d->oct[d->edit] - 2 + dir;
    if (pl_model_seq_oct(m, g.synth, d->edit, oct)) {
        link_seq_oct(g.synth, d->edit, oct);
    }
}

static void pick_input(pl_model_t *m, int x0, int y0)
{
    const pl_seq_dump_t *d = seq(m);
    int s = pl_pick_at(pick_n(), x0, y0);
    if (s >= 0 && g.picking == PICK_COPY) {
        g.lock_full = !pl_model_seq_copy_steps(m, g.synth, d->edit, g.page * 16, s * 16, 16);
        if (!g.lock_full) { link_seq_copy(g.synth, d->edit, g.page, s); g.picking = PICK_SETTINGS; }
        g.drawn_pick = -1; return;
    } else if (s >= 0 && g.picking == PICK_LOCK) {
        if (s < 14) {
            int page = g.synth < 2 ? PL_PAGE_SYNTH1 + g.synth : PL_PAGE_LAYER1 + g.synth - 2;
            if (!pl_mod_can_target(m, page, s + 2)) return;
            g.lock_enc = s + 2; g.lock_full = 0; g.picking = PICK_LOCK_VALUE; return; }
        if (s == 14) {
            for (int enc = 2; enc < 16; enc++) {
                pl_model_seq_lock(m, g.synth, d->edit, g.lock_step, enc, 255);
                link_seq_lock(g.synth, d->edit, g.lock_step, enc, 255);
            }
            g.drawn_pick = -1; return;
        }
        link_seq_hold(g.synth, d->edit, g.lock_step, 0);
    } else if (s >= 0 && g.picking == PICK_LOCK_VALUE) {
        if (s == 7) { g.picking = PICK_LOCK; return; }
        int val = pl_model_seq_lock_value(m, g.synth, d->edit, g.lock_step, g.lock_enc);
        if (val < 0) val = 64;
        static const int delta[] = {-16, -1, 1, 16};
        val = s < 4 ? val + delta[s] : s == 4 ? 0 : s == 5 ? 127 : 255;
        if (s != 6) { if (val < 0) val = 0; if (val > 127) val = 127; }
        g.lock_full = !pl_model_seq_lock(m, g.synth, d->edit, g.lock_step, g.lock_enc, val);
        if (!g.lock_full) link_seq_lock(g.synth, d->edit, g.lock_step, g.lock_enc, val);
        g.drawn_pick = -1; return;
    } else if (s >= 0 && g.picking == PICK_SETTINGS) {
        if (s == 0) g.picking = PICK_LEN;
        else if (s == 1) g.picking = PICK_DIV;
        else if (s == 2) g.picking = PICK_SCALE;
        else if (s == 3 || s == 4) set_oct(m, s == 3 ? -1 : 1);
        else if (s == 5) { g.lock_full = !pl_model_seq_dup(m, g.synth, d->edit); if (!g.lock_full) link_seq_dup(g.synth, d->edit); }
        else if (s == 6) g.picking = PICK_VOICES;
        else if (s == 7) { g.picking = PICK_COPY; g.lock_full = 0; }
        else g.picking = PICK_NONE;
        g.drawn_pick = -1;
        return;
    } else if (s >= 0 && g.picking == PICK_BRUSH) {
        g.brush = s;
    } else if (s >= 0 && g.picking == PICK_VOICES) {
        if (s < 4) {
            int old_mode[PL_VOICES], old_target[PL_VOICES];
            for (int k = 0; k < PL_VOICES; k++) {
                old_mode[k] = m->route[k].mode;
                old_target[k] = m->route[k].target;
            }
            // Сначала все в OWN, затем пресет для V3/V4: цели LAYER/DUO всегда в OWN.
            for (int k = 0; k < PL_VOICES; k++) {
                pl_model_voice_route(m, k, PL_ROUTE_OWN, k);
            }
            pl_model_voice_route(m, 2, PRESETS[s].mode3, PRESETS[s].target3);
            pl_model_voice_route(m, 3, PRESETS[s].mode4, PRESETS[s].target4);
            for (int k = 0; k < PL_VOICES; k++) {
                if (m->route[k].mode != old_mode[k] || m->route[k].target != old_target[k]) {
                    link_voice_route(k, m->route[k].mode, m->route[k].target);
                }
            }
            g.drawn_pick = -1;
            return;
        }
        else if (s == 4 || s == 5) { g.picking = s == 4 ? PICK_ROUTE1 : PICK_ROUTE2; return; }
    } else if (s >= 0 && (g.picking == PICK_ROUTE1 || g.picking == PICK_ROUTE2)) {
        int voice = g.picking == PICK_ROUTE1 ? 2 : 3;
        route_opt_t opt[1 + 3 * PL_VOICES];
        int no = route_options(m, voice, opt);
        if (s < no && pl_model_voice_route(m, voice, opt[s].mode, opt[s].target)) {
            link_voice_route(voice, opt[s].mode, opt[s].target);
        }
        g.picking = PICK_VOICES;
        return;
    } else if (s >= 0 && g.picking == PICK_SCALE) {
        if (pl_model_seq_scale(m, g.synth, d->edit, s)) {
            link_seq_scale(g.synth, d->edit, s);
        }
    } else if (s >= 0 && g.picking == PICK_LEN) {
        if (s == LEN_CHOICES_N + 2) { g.picking = PICK_SETTINGS; return; }
        int len = s < LEN_CHOICES_N ? LEN_CHOICES[s] : d->len[d->edit] + (s == LEN_CHOICES_N ? -1 : 1);
        if (pl_model_seq_len(m, g.synth, d->edit, len)) {
            link_seq_len(g.synth, d->edit, len);
        }
        g.drawn_pick = -1;
        return;
    } else if (s >= 0 && g.picking == PICK_DIV) {
        if (pl_model_seq_div(m, g.synth, d->edit, s)) {
            link_seq_div(g.synth, d->edit, s);
        }
    } else if (s >= 0) {
        uint8_t cells[PL_SEQ_CELLS];
        memcpy(cells, d->cell[g.pick_row], sizeof cells);
        int rep = d->rep[g.pick_row];
        if (g.picking == PICK_CELL) {
            cells[g.pick_cell] = s < PL_SEQ_PATS ? (uint8_t)s : PL_SEQ_EMPTY;
        } else {
            rep = s + 1;
        }
        if (pl_model_seq_row(m, g.synth, g.pick_row, cells, rep)) {
            link_seq_row(g.synth, g.pick_row, cells, rep);
        }
    }
    if (g.picking == PICK_LOCK || g.picking == PICK_LOCK_VALUE) link_seq_hold(g.synth, d->edit, g.lock_step, 0);
    g.picking = PICK_NONE; // тап мимо сетки - закрыть без выбора
}

void us_release(void)
{
    if (g.held_step >= 0) {
        const pl_seq_dump_t *d = seq(g.m);
        int edit = d ? d->edit : 0;
        link_seq_hold(g.synth, edit, g.held_step, 0);
        g.held_step = -1;
    }
    g.touch = 0;
    g.bpm_drag = 0;
}

void us_input(pl_model_t *m, int down, int x, int y, int x0, int y0, uint32_t ms)
{
    (void)ms;
    if (!down) {
        us_release();
        return;
    }
    const pl_seq_dump_t *d = seq(m);
    if (!g.touch) {
        // Начало касания: элемент под пальцем, кнопки срабатывают сразу.
        g.touch = 1;
        if (g.picking) {
            g.id = PL_ST_NONE;
            if (d) {
                pick_input(m, x0, y0);
            } else {
                g.picking = PICK_NONE;
            }
            return;
        }
        g.id = pl_seq_at(g.view, x0, y0, &g.arg, &g.row);
        if (g.held_step >= 0 && g.id != PL_ST_BAR) {
            int edit = d ? d->edit : 0;
            link_seq_hold(g.synth, edit, g.held_step, 0);
            g.held_step = -1;
        }
        if (g.id == PL_ST_VIEW) {
            g.view = g.view == PL_SEQ_PATTERN ? PL_SEQ_SONG : PL_SEQ_PATTERN;
            g.drawn_tier_ok = g.drawn_song_ok = 0;
        } else if (g.id == PL_ST_SYNTH) {
            g.synth = (g.synth + 1) % PL_SEQ_SYNTHS;
            g.drawn_tier_ok = g.drawn_song_ok = 0;
        } else if (g.id == PL_ST_ROUTE1 || g.id == PL_ST_ROUTE2) {
            int voice = g.id == PL_ST_ROUTE1 ? 2 : 3;
            route_opt_t opt[1 + 3 * PL_VOICES];
            int no = route_options(m, voice, opt), at = -1;
            for (int i = 0; i < no; i++) {
                int on = opt[i].mode == m->route[voice].mode &&
                         (opt[i].mode == PL_ROUTE_OWN || opt[i].target == m->route[voice].target);
                if (on) {
                    at = i;
                }
            }
            int next = (at + 1) % no;
            if (pl_model_voice_route(m, voice, opt[next].mode, opt[next].target)) {
                link_voice_route(voice, opt[next].mode, opt[next].target);
                g.drawn_song_ok = 0;
            }
        } else if (!d) {
            g.id = PL_ST_NONE; // дампа синта ещё нет: значения не настоящие
        } else if (g.id == PL_ST_BRUSH) {
            g.picking = PICK_BRUSH;
        } else if (g.id == PL_ST_SETTINGS) {
            g.picking = PICK_SETTINGS;
        } else if (g.id == PL_ST_VOICES) {
            g.picking = PICK_VOICES;
        } else if (g.id == PL_ST_OCT_DN || g.id == PL_ST_OCT_UP) {
            set_oct(m, g.id == PL_ST_OCT_UP ? 1 : -1);
        } else if (g.id == PL_ST_PAT) {
            if (pl_model_seq_ctrl(m, g.synth, PL_SEQ_KEEP, g.arg)) {
                link_seq_ctrl(g.synth, PL_SEQ_KEEP, g.arg); // ▶/■ не трогаем: только такт экрана
            }
        } else if (g.id == PL_ST_BAR) {
            g.follow = 0;
            if (g.brush == PL_SEQ_BRUSH_LOCK) {
                int abs_step = g.page * 16 + g.arg;
                if (g.held_step >= 0 && g.held_step != abs_step) {
                    link_seq_hold(g.synth, d->edit, g.held_step, 0);
                }
                link_seq_hold(g.synth, d->edit, abs_step, 1);
                g.lock_step = abs_step;
                g.picking = PICK_LOCK;
                g.id = PL_ST_NONE;
                return;
            } else {
                if (g.held_step >= 0) {
                    link_seq_hold(g.synth, d->edit, g.held_step, 0);
                    g.held_step = -1;
                }
                pl_seq_drag_begin(&g.drag, g.brush);
            }
        } else if (g.id == PL_ST_PAGE_PREV) {
            g.follow = 0;
            if (g.page > 0) {
                g.page--;
                g.drawn_tier_ok = 0;
            }
        } else if (g.id == PL_ST_PAGE_NEXT) {
            g.follow = 0;
            int pages = cur_pages(d);
            if (g.page + 1 < pages) {
                g.page++;
                g.drawn_tier_ok = 0;
            }
        } else if (g.id == PL_ST_FOLLOW) {
            g.follow = !g.follow;
        } else if (g.id == PL_ST_DUP) {
            if (pl_model_seq_dup(m, g.synth, d->edit)) {
                link_seq_dup(g.synth, d->edit);
                g.drawn_tier_ok = 0;
            }
        } else if (g.id == PL_ST_LEN) {
            g.picking = PICK_LEN;
        } else if (g.id == PL_ST_DIV) {
            g.picking = PICK_DIV;
        } else if (g.id == PL_ST_BPM) {
            g.bpm0 = d->bpm;
        } else if (g.id == PL_ST_SCALE) {
            g.picking = PICK_SCALE;
        } else if (g.id == PL_ST_CELL || g.id == PL_ST_REP) {
            g.picking = g.id == PL_ST_CELL ? PICK_CELL : PICK_REP;
            g.pick_row = g.row;
            g.pick_cell = g.arg;
        }
    }
    if (!d) {
        return;
    }
    if (g.id == PL_ST_BAR) {
        int selected, row;
        if (pl_seq_at(g.view,x,y,&selected,&row) == PL_ST_BAR) g.focus = selected;
        if (g.brush == PL_SEQ_BRUSH_LOCK) {
            int step_arg, step_row;
            if (pl_seq_at(g.view, x, y, &step_arg, &step_row) == PL_ST_BAR) {
                int abs_step = g.page * 16 + step_arg;
                if (abs_step != g.held_step) {
                    if (g.held_step >= 0) {
                        link_seq_hold(g.synth, d->edit, g.held_step, 0);
                    }
                    link_seq_hold(g.synth, d->edit, abs_step, 1);
                    g.held_step = abs_step;
                }
            }
        } else {
            int s = pl_seq_drag(&g.drag, m->seq[g.synth].pat[d->edit] + g.page * 16, x, y);
            if (s >= 0) {
                send_step(m, g.page * 16 + s);
            }
        }
    } else if (g.id == PL_ST_BPM && !ul_state()->ext) {
        int bpm = pl_seq_bpm_drag(g.bpm0, x0, x); // вдоль кнопки: вверх пальцу некуда
        g.bpm_drag = 1;
        if (bpm != d->bpm && pl_model_seq_bpm(m, bpm)) {
            link_seq_bpm(bpm); // слышно сразу; во flash синт пишет в тишине
        }
    }
}
