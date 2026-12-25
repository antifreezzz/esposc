// Экран 8-дорожечного секвенсера ударки: вид ШАГИ (полосы шагов выбранного барабана в два яруса)
// и вид ПЕСНЯ (8 строк тактов с повтором). Шаги рисуются пальцем, кнопки срабатывают в начале касания,
// как на экране Grids. LVGL-объектов мало: рабочая область, тулбар, два яруса, песня и сетка выбора.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "link.h"
#include "pl_drum.h"
#include "pl_dseq.h"
#include "pl_labels.h"
#include "pl_pick.h"
#include "ui_priv.h"

#define C_CELL 0x26221c
#define CELL_CHOICES (PL_DSEQ_PATS + 1) // A-H и «пусто»
#define REP_CHOICES 16

enum { PICK_NONE, PICK_CELL, PICK_REP, PICK_SETTINGS, PICK_LEN, PICK_DIV, PICK_SWING };

static const uint16_t LEN_CHOICES[] = {1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 24, 32};
#define LEN_CHOICES_N (int)(sizeof LEN_CHOICES / sizeof LEN_CHOICES[0])

static const char *const DIV[PL_DSEQ_DIVS] = {"1/16", "1/32", "1/8", "1/4", "1/16T", "1/8T"};
static const char *const HAT_VAR[3] = {"CLOSED", "OPEN", "PEDAL"};
static const char *const CYM_VAR[3] = {"RIDE", "BELL", "CRASH"};
static const char *const TOMS_VAR[3] = {"LOW", "MID", "HIGH"};

static struct {
    lv_obj_t *box, *tool, *tier[2], *song, *pick;
    int drum, view, brush, page;
    uint8_t sub[PL_DSEQ_DRUMS];
    int touch, id, arg, row, drag_moved;
    pl_dseq_drag_t drag;
    int picking, pick_row, pick_cell;
    const pl_model_t *m;
    // нарисовано
    uint8_t drawn_pat[2][8];
    uint8_t drawn_song[PL_DSEQ_ROWS * (PL_DSEQ_CELLS + 1)];
    int drawn_tool, drawn_tier_ok, drawn_song_ok, drawn_pick, drawn_page, drawn_drum, drawn_mark, drawn_cm;
    int drawn_edit, drawn_len;
    int focus, drawn_focus;
} g;

int ud_step_index(void) { return g.page * 16 + g.focus; }


static const pl_dseq_dump_t *dseq(const pl_model_t *m)
{
    return m && m->dseq_have ? &m->dseq : NULL;
}

static int multi_var(int drum)
{
    return drum == PL_DRUM_HATS || drum == PL_DRUM_CYM || drum == PL_DRUM_TOMS;
}

static const char *var_name(int drum, int sub)
{
    if (drum == PL_DRUM_HATS) {
        return HAT_VAR[sub % 3];
    }
    if (drum == PL_DRUM_CYM) {
        return CYM_VAR[sub % 3];
    }
    if (drum == PL_DRUM_TOMS) {
        return TOMS_VAR[sub % 3];
    }
    return "-";
}

// Значок варианта у полосы: у хэтов O/P, у тарелок B/C, у томов M/H.
static const char *var_badge(int drum, int sub)
{
    if (!multi_var(drum) || sub == 0) {
        return NULL;
    }
    if (drum == PL_DRUM_HATS) {
        return sub == 1 ? "O" : "P";
    }
    if (drum == PL_DRUM_CYM) {
        return sub == 1 ? "B" : "C";
    }
    return sub == 1 ? "M" : "H";
}

static const char *roll_badge(int roll)
{
    return roll == 1 ? "x2" : roll == 2 ? "x3" : NULL;
}

// Элемент раскладки: координаты pl_dseq_* - экранные, как и у области отрисовки.
static void rect_area(int view, int id, int idx, int row, lv_area_t *a)
{
    int x, y, w, h;
    pl_dseq_rect(view, id, idx, row, &x, &y, &w, &h);
    *a = (lv_area_t){x, y, x + w - 1, y + h - 1};
}

// Кнопка: плашка, рамка (подсвечена - цветом c) и подпись по центру.
static void button_col(lv_layer_t *layer, const lv_area_t *a, const char *text, int on, uint32_t c, uint32_t off)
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
    l.color = lv_color_hex(on ? c : off);
    int text_h = strchr(text, '\n') ? 38 : 16;
    lv_area_t ta = {a->x1 + 2, a->y1 + (a->y2 - a->y1 + 1 - text_h) / 2, a->x2 - 2, a->y2};
    lv_draw_label(layer, &l, &ta);
}

static void button(lv_layer_t *layer, const lv_area_t *a, const char *text, int on, uint32_t c)
{
    button_col(layer, a, text, on, c, C_TEXT);
}

static void tool_draw(lv_event_t *e)
{
    const pl_model_t *m = g.m;
    const pl_dseq_dump_t *d = dseq(m);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    char buf[64];
    uint32_t dc = pl_page_color(1);
    int pattern = g.view == PL_DSEQ_PATTERN;

    rect_area(PL_DSEQ_PATTERN, PL_DST_RUN, 0, 0, &a);
    button(layer, &a, d && d->run ? "RUN" : "STOP", d && d->run, C_ACCENT);
    rect_area(PL_DSEQ_PATTERN, PL_DST_VIEW, 0, 0, &a);
    button(layer, &a, pattern ? "STEPS" : "SONG", 0, 0);
    if (!pattern) {
        return;
    }
    rect_area(PL_DSEQ_PATTERN, PL_DST_SETTINGS, 0, 0, &a);
    snprintf(buf, sizeof buf, "%d %s", d ? d->len[d->edit] : 16,
             d ? DIV[d->div[d->edit] % PL_DSEQ_DIVS] : "1/16");
    button(layer, &a, buf, 0, 0);

    rect_area(PL_DSEQ_PATTERN, PL_DST_VAR, 0, 0, &a);
    int mv = multi_var(g.drum);
    button(layer, &a, mv ? var_name(g.drum, g.sub[g.drum]) : "-", mv, dc);

    rect_area(PL_DSEQ_PATTERN, PL_DST_BRUSH, 0, 0, &a);
    button(layer, &a, "VEL", g.brush == PL_DSEQ_BRUSH_VEL, C_ACCENT);
    rect_area(PL_DSEQ_PATTERN, PL_DST_BRUSH, 1, 0, &a);
    button(layer, &a, "ROLL", g.brush == PL_DSEQ_BRUSH_ROLL, C_ACCENT);

    for (int p = 0; p < PL_DSEQ_PATS; p++) {
        char name[2] = {(char)('A' + p), 0};
        rect_area(PL_DSEQ_PATTERN, PL_DST_PAT, p, 0, &a);
        button(layer, &a, name, d && d->edit == p, dc);
    }

    int pages = d && d->len[d->edit] > 16 ? 2 : 1;
    rect_area(PL_DSEQ_PATTERN, PL_DST_PAGE, 0, 0, &a);
    button(layer, &a, "1-16", g.page == 0, dc);
    rect_area(PL_DSEQ_PATTERN, PL_DST_PAGE, 1, 0, &a);
    button_col(layer, &a, "17-32", g.page == 1, dc, pages < 2 ? C_MUTED : C_TEXT);
}

static int tool_key(const pl_model_t *m)
{
    const pl_dseq_dump_t *d = dseq(m);
    int k = g.drum | g.view << 4 | g.brush << 8 | g.page << 12 | g.sub[g.drum] << 16 | g.picking << 20;
    if (d) {
        k ^= d->run | d->edit << 4 | d->len[d->edit] << 8 | d->div[d->edit] << 16 | d->swing[d->edit] << 20;
    }
    return k;
}

// Ярус шагов: карточка столбца, полоса уровня снизу вверх, шапка, дробь разрезами и значки варианта/дроби.
static void tier_draw(lv_event_t *e)
{
    int tier = (int)(intptr_t)lv_event_get_user_data(e);
    const pl_model_t *m = g.m;
    const pl_dseq_dump_t *d = dseq(m);
    if (!d) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    uint32_t dc = pl_page_color(1);
    const uint8_t *pat = d->pat[d->edit][g.drum] + g.page * 16;
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_15;
    char buf[64];
    for (int i = 0; i < 8; i++) {
        int s = tier * 8 + i;
        int global_step = g.page * 16 + s;
        int x, y, w, h;
        pl_dseq_rect(PL_DSEQ_PATTERN, PL_DST_BAR, s, 0, &x, &y, &w, &h);
        int active = global_step < d->len[d->edit];
        lv_area_t col = {x + 3, y + 2, x + w - 4, y + h - 3};
        f.radius = 6;
        f.color = lv_color_hex(!active ? ui_mix(C_BG, dc, 40) : (i / 4) % 2 ? C_TILE_EMPTY : C_TILE);
        lv_draw_fill(layer, &f, &col);
        // Полоска паузы внизу и номер шага.
        lv_area_t rest = {x + 3, y + h - PL_DSEQ_REST_H, x + w - 4, y + h - 4};
        f.radius = 3;
        f.color = lv_color_hex(s == g.focus ? C_BSP : C_CELL);
        lv_draw_fill(layer, &f, &rest);
        snprintf(buf, sizeof buf, "%d", global_step + 1);
        l.align = LV_TEXT_ALIGN_CENTER;
        l.color = lv_color_hex(s == g.focus ? C_BG : active ? C_DIM : C_MUTED);
        l.text = buf;
        l.text_local = 1;
        lv_draw_label(layer, &l, &rest);
        // Бегущий шаг: полоска сверху и рамка столбца.
        int play = d->run && m->dseq_pos.pat == d->edit && m->dseq_pos.step == global_step;
        if (play) {
            f.radius = 2;
            f.color = lv_color_hex(C_ACCENT);
            lv_area_t ph = {x + 6, y, x + w - 7, y + 3};
            lv_draw_fill(layer, &f, &ph);
            if (active) {
                lv_draw_border_dsc_t b;
                lv_draw_border_dsc_init(&b);
                b.radius = 6;
                b.width = 2;
                b.color = lv_color_hex(C_ACCENT);
                lv_draw_border(layer, &b, &col);
            }
        }
        uint8_t sv = pat[s];
        if (!active || (sv & 3) == 0) {
            continue;
        }
        int lv = pl_dseq_step_lv(sv);
        int bt = y + (lv == PL_DSEQ_ACCENT ? 8 : lv == PL_DSEQ_HIT ? 36 : 64);
        int bb = y + h - PL_DSEQ_REST_H - 2;
        lv_area_t bar = {x + 8, bt, x + w - 9, bb};
        f.radius = 4;
        f.color = lv_color_hex(lv == PL_DSEQ_ACCENT  ? ui_mix(C_BG, dc, 230)
                               : lv == PL_DSEQ_HIT ? ui_mix(C_BG, dc, 175)
                                                  : ui_mix(C_BG, dc, 105));
        lv_draw_fill(layer, &f, &bar);
        lv_area_t cap = {x + 8, bt, x + w - 9, bt + 6};
        f.color = lv_color_hex(lv == PL_DSEQ_ACCENT ? C_TEXT : dc);
        lv_draw_fill(layer, &f, &cap);
        // Дробь: полоса разрезана на 2 или 3 доли.
        int roll = pl_dseq_step_roll(sv);
        int hits = roll + 1;
        for (int c = 1; c < hits; c++) {
            lv_area_t cut = {x + 8 + c * (w - 16) / hits - 2, bt, x + 8 + c * (w - 16) / hits + 1, bb};
            f.radius = 0;
            f.color = lv_color_hex(C_BG);
            lv_draw_fill(layer, &f, &cut);
        }
        const char *vb = var_badge(g.drum, pl_dseq_step_sub(sv));
        const char *rb = roll_badge(roll);
        if (vb || rb) {
            char tag[8];
            snprintf(tag, sizeof tag, "%s%s", vb ? vb : "", rb ? rb : "");
            l.align = LV_TEXT_ALIGN_RIGHT;
            l.color = lv_color_hex(lv == PL_DSEQ_ACCENT ? C_BG : rb ? C_ACCENT : C_DIM);
            l.text = tag;
            l.text_local = 1;
            lv_area_t ta = {x + 4, bt + 8, x + w - 6, bt + 24};
            lv_draw_label(layer, &l, &ta);
        }
    }
}

static void song_draw(lv_event_t *e)
{
    const pl_model_t *m = g.m;
    const pl_dseq_dump_t *d = dseq(m);
    if (!d) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    uint32_t dc = pl_page_color(1);
    char buf[8];
    for (int r = 0; r < PL_DSEQ_ROWS; r++) {
        for (int c = 0; c < PL_DSEQ_CELLS; c++) {
            lv_area_t a;
            rect_area(PL_DSEQ_SONG, PL_DST_CELL, c, r, &a);
            int p = d->cell[r][c];
            buf[0] = p < PL_DSEQ_PATS ? (char)('A' + p) : 0;
            buf[1] = 0;
            button(layer, &a, buf, p < PL_DSEQ_PATS, dc);
            if (d->run && m->dseq_pos.row == r && m->dseq_pos.cell == c && p < PL_DSEQ_PATS) {
                lv_draw_border_dsc_t b;
                lv_draw_border_dsc_init(&b);
                b.radius = 10;
                b.width = 3;
                b.color = lv_color_hex(C_ACCENT);
                lv_draw_border(layer, &b, &a);
            }
        }
        lv_area_t a;
        rect_area(PL_DSEQ_SONG, PL_DST_REP, 0, r, &a);
        snprintf(buf, sizeof buf, "x%d", d->rep[r]);
        button(layer, &a, buf, 0, 0);
    }
}

static int pick_n(void)
{
    return g.picking == PICK_CELL       ? CELL_CHOICES
           : g.picking == PICK_REP      ? REP_CHOICES
           : g.picking == PICK_SETTINGS ? 5
           : g.picking == PICK_LEN      ? LEN_CHOICES_N
           : g.picking == PICK_DIV      ? PL_DSEQ_DIVS
                                        : 4;
}

static void pick_draw(lv_event_t *e)
{
    const pl_dseq_dump_t *d = dseq(g.m);
    if (!d || g.picking == PICK_NONE) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    int n = pick_n();
    int cur = -1;
    if (g.picking == PICK_CELL) {
        cur = d->cell[g.pick_row][g.pick_cell] < PL_DSEQ_PATS ? d->cell[g.pick_row][g.pick_cell] : PL_DSEQ_PATS;
    } else if (g.picking == PICK_REP) {
        cur = d->rep[g.pick_row] - 1;
    } else if (g.picking == PICK_LEN) {
        for (int i = 0; i < LEN_CHOICES_N; i++) {
            if (LEN_CHOICES[i] == d->len[d->edit]) cur = i;
        }
    } else if (g.picking == PICK_DIV) {
        cur = d->div[d->edit];
    } else if (g.picking == PICK_SWING) {
        cur = d->swing[d->edit];
    }
    char buf[24];
    for (int s = 0; s < n; s++) {
        int x, y, w, h;
        pl_pick_rect(n, s, &x, &y, &w, &h);
        lv_area_t a = {x, y, x + w - 1, y + h - 1};
        if (g.picking == PICK_CELL) {
            snprintf(buf, sizeof buf, "%c", s < PL_DSEQ_PATS ? 'A' + s : '-');
        } else if (g.picking == PICK_REP) {
            snprintf(buf, sizeof buf, "x%d", s + 1);
        } else if (g.picking == PICK_SETTINGS) {
            if (s == 0) {
                snprintf(buf, sizeof buf, "LEN %d", d->len[d->edit]);
            } else if (s == 1) {
                snprintf(buf, sizeof buf, "RATE %s", DIV[d->div[d->edit] % PL_DSEQ_DIVS]);
            } else if (s == 2) {
                if (d->swing[d->edit]) {
                    snprintf(buf, sizeof buf, "SW %d", d->swing[d->edit]);
                } else {
                    snprintf(buf, sizeof buf, "SW OFF");
                }
            } else if (s == 3) {
                snprintf(buf, sizeof buf, "CLR DRUM");
            } else {
                snprintf(buf, sizeof buf, "CLR PAT");
            }
        } else if (g.picking == PICK_LEN) {
            snprintf(buf, sizeof buf, "%d", LEN_CHOICES[s]);
        } else if (g.picking == PICK_DIV) {
            snprintf(buf, sizeof buf, "%s", DIV[s]);
        } else if (s == 0) {
            snprintf(buf, sizeof buf, "SW OFF");
        } else {
            snprintf(buf, sizeof buf, "SW %d", s);
        }
        button(layer, &a, buf, s == cur, pl_page_color(1));
    }
}

void ud_build(lv_obj_t *scr)
{
    g.view = PL_DSEQ_PATTERN;
    g.brush = PL_DSEQ_BRUSH_VEL;
    g.picking = PICK_NONE;
    g.box = ui_box(scr, 0, UI_WORK_Y + 40, UI_W, UI_WORK_H - 40, C_BG);
    g.tool = ui_box(g.box, 0, 0, UI_W, 72, C_BG);
    lv_obj_add_event_cb(g.tool, tool_draw, LV_EVENT_DRAW_MAIN, NULL);
    for (int t = 0; t < 2; t++) {
        int y = (t ? PL_DSEQ_TIER1_Y : PL_DSEQ_TIER0_Y) - (UI_WORK_Y + 40);
        g.tier[t] = ui_box(g.box, 0, y, UI_W, PL_DSEQ_TIER_H, C_BG);
        lv_obj_add_event_cb(g.tier[t], tier_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)t);
    }
    g.song = ui_box(g.box, 0, 154 - (UI_WORK_Y + 40), UI_W, UI_DOCK_Y - 154, C_BG);
    lv_obj_add_event_cb(g.song, song_draw, LV_EVENT_DRAW_MAIN, NULL);
    g.pick = ui_box(scr, 0, UI_TOP_H, UI_W, UI_W - UI_TOP_H, C_BG);
    lv_obj_add_event_cb(g.pick, pick_draw, LV_EVENT_DRAW_MAIN, NULL);
    g.drawn_tool = g.drawn_pick = g.drawn_page = g.drawn_drum = g.drawn_mark = g.drawn_cm = -1;
    g.drawn_edit = g.drawn_len = -1;
    g.drawn_tier_ok = g.drawn_song_ok = 0;
    ui_show(g.box, 0);
    ui_show(g.pick, 0);
}

void ud_show(int on)
{
    ui_show(g.box, on);
    if (!on) {
        ud_release();
        ud_close_pick();
        ui_show(g.pick, 0);
    }
}

void ud_set_drum(int drum)
{
    int dr = (drum >= 0 && drum < PL_DSEQ_DRUMS) ? drum : 0;
    if (dr != g.drum) {
        ud_release();
        ud_close_pick();
        g.drum = dr;
        g.drawn_tier_ok = 0;
    }
}

int ud_picking(void)
{
    return g.picking != PICK_NONE;
}

void ud_close_pick(void)
{
    g.picking = PICK_NONE;
}

void ud_draw(const pl_model_t *m)
{
    g.m = m;
    const pl_dseq_dump_t *d = dseq(m);
    int pages = d && d->len[d->edit] > 16 ? 2 : 1;
    if (g.page >= pages) {
        g.page = 0;
        g.drawn_tier_ok = 0;
    }
    int pattern = g.view == PL_DSEQ_PATTERN && !g.picking;
    ui_show(g.tier[0], pattern);
    ui_show(g.tier[1], pattern);
    ui_show(g.song, g.view == PL_DSEQ_SONG && !g.picking);
    ui_show(g.pick, g.picking != PICK_NONE);
    ui_show(g.tool, !g.picking);
    int k = tool_key(m);
    if (k != g.drawn_tool) {
        g.drawn_tool = k;
        lv_obj_invalidate(g.tool);
    }
    int base = g.page * 16;
    if (d && pattern) {
        const uint8_t *pat = d->pat[d->edit][g.drum] + base;
        int redo = g.drawn_focus != g.focus || !g.drawn_tier_ok || g.drawn_page != g.page || g.drawn_drum != g.drum ||
                   g.drawn_edit != d->edit || g.drawn_len != d->len[d->edit];
        for (int t = 0; t < 2; t++) {
            if (redo || memcmp(g.drawn_pat[t], pat + t * 8, 8) != 0) {
                memcpy(g.drawn_pat[t], pat + t * 8, 8);
                lv_obj_invalidate(g.tier[t]);
            }
        }
        g.drawn_focus = g.focus;
        g.drawn_page = g.page;
        g.drawn_drum = g.drum;
        g.drawn_edit = d->edit;
        g.drawn_len = d->len[d->edit];
        g.drawn_tier_ok = 1;
    } else {
        g.drawn_tier_ok = 0;
    }
    if (d && g.view == PL_DSEQ_SONG) {
        uint8_t key[sizeof g.drawn_song];
        for (int r = 0; r < PL_DSEQ_ROWS; r++) {
            memcpy(key + r * (PL_DSEQ_CELLS + 1), d->cell[r], PL_DSEQ_CELLS);
            key[r * (PL_DSEQ_CELLS + 1) + PL_DSEQ_CELLS] = d->rep[r];
        }
        if (!g.drawn_song_ok || memcmp(key, g.drawn_song, sizeof key) != 0) {
            memcpy(g.drawn_song, key, sizeof key);
            lv_obj_invalidate(g.song);
            g.drawn_song_ok = 1;
        }
    }
    int pick_key = g.picking ? (g.picking << 20 | g.pick_row << 8 | g.pick_cell | g.drum << 24) : 0;
    if (d) {
        pick_key ^= d->cell[g.pick_row][g.pick_cell] << 16 ^ d->rep[g.pick_row] << 12 ^ d->len[d->edit] << 4 ^
                    d->div[d->edit] << 26 ^ d->swing[d->edit] << 28;
    }
    if (pick_key != g.drawn_pick) {
        g.drawn_pick = pick_key;
        lv_obj_invalidate(g.pick);
    }
    // Бегущий шаг: полоса на ярусе и рамка ячейки песни.
    int mark = d && pattern && d->run && m->dseq_pos.pat == d->edit && (m->dseq_pos.step / 16) == g.page
                   ? (int)m->dseq_pos.step - base
                   : -1;
    if (mark != g.drawn_mark) {
        g.drawn_mark = mark;
        lv_obj_invalidate(g.tier[0]);
        lv_obj_invalidate(g.tier[1]);
    }
    int cm = -1;
    if (d && g.view == PL_DSEQ_SONG && !g.picking && d->run && m->dseq_pos.row < PL_DSEQ_ROWS &&
        m->dseq_pos.cell < PL_DSEQ_CELLS && d->cell[m->dseq_pos.row][m->dseq_pos.cell] < PL_DSEQ_PATS) {
        cm = m->dseq_pos.row * PL_DSEQ_CELLS + m->dseq_pos.cell;
    }
    if (cm != g.drawn_cm) {
        g.drawn_cm = cm;
        lv_obj_invalidate(g.song);
    }
}

static void pick_input(pl_model_t *m, int x0, int y0)
{
    pl_dseq_dump_t *d = &m->dseq;
    int s = pl_pick_at(pick_n(), x0, y0);
    uint8_t cells[PL_DSEQ_CELLS];
    if (s >= 0 && g.picking == PICK_CELL) {
        memcpy(cells, d->cell[g.pick_row], sizeof cells);
        cells[g.pick_cell] = s < PL_DSEQ_PATS ? (uint8_t)s : PL_SEQ_EMPTY;
        int rep = d->rep[g.pick_row];
        if (pl_model_dseq_row(m, g.pick_row, cells, rep)) {
            link_dseq_row(g.pick_row, cells, rep);
        }
    } else if (s >= 0 && g.picking == PICK_REP) {
        memcpy(cells, d->cell[g.pick_row], sizeof cells);
        int rep = s + 1;
        if (pl_model_dseq_row(m, g.pick_row, cells, rep)) {
            link_dseq_row(g.pick_row, cells, rep);
        }
    } else if (s >= 0 && g.picking == PICK_SETTINGS) {
        if (s == 0) {
            g.picking = PICK_LEN;
            g.drawn_pick = -1;
            return;
        }
        if (s == 1) {
            g.picking = PICK_DIV;
            g.drawn_pick = -1;
            return;
        }
        if (s == 2) {
            g.picking = PICK_SWING;
            g.drawn_pick = -1;
            return;
        }
        uint8_t zero[PL_DSEQ_STEPS] = {0};
        if (s == 3) {
            if (pl_model_dseq_pat_drum(m, d->edit, g.drum, zero)) {
                link_dseq_pat_drum(d->edit, g.drum, zero);
            }
        } else if (s == 4) {
            for (int dr = 0; dr < PL_DSEQ_DRUMS; dr++) {
                if (pl_model_dseq_pat_drum(m, d->edit, dr, zero)) {
                    link_dseq_pat_drum(d->edit, dr, zero);
                }
            }
        }
        g.drawn_tier_ok = 0;
        g.picking = PICK_NONE;
        return;
    } else if (s >= 0 && g.picking == PICK_LEN) {
        int len = LEN_CHOICES[s];
        int div = d->div[d->edit], swing = d->swing[d->edit];
        if (pl_model_dseq_cfg(m, d->edit, len, div, swing)) {
            link_dseq_ctrl(PL_SEQ_KEEP, d->edit, d->edit, len, div, swing);
        }
        if (g.page >= (len > 16 ? 2 : 1)) {
            g.page = 0;
        }
        g.drawn_tier_ok = 0;
        g.drawn_tool = -1;
        g.picking = PICK_NONE;
        return;
    } else if (s >= 0 && g.picking == PICK_DIV) {
        int len = d->len[d->edit], swing = d->swing[d->edit];
        if (pl_model_dseq_cfg(m, d->edit, len, s, swing)) {
            link_dseq_ctrl(PL_SEQ_KEEP, d->edit, d->edit, len, s, swing);
        }
        g.drawn_tool = -1;
        g.picking = PICK_NONE;
        return;
    } else if (s >= 0 && g.picking == PICK_SWING) {
        int len = d->len[d->edit], div = d->div[d->edit];
        if (pl_model_dseq_cfg(m, d->edit, len, div, s)) {
            link_dseq_ctrl(PL_SEQ_KEEP, d->edit, d->edit, len, div, s);
        }
        g.drawn_tool = -1;
        g.picking = PICK_NONE;
        return;
    }
    g.picking = PICK_NONE; // тап мимо сетки: закрыть без выбора
    g.drawn_pick = -1;
}

void ud_release(void)
{
    g.touch = 0;
}

void ud_input(pl_model_t *m, int down, int x, int y, int x0, int y0, uint32_t ms)
{
    (void)ms;
    if (!down) {
        ud_release();
        return;
    }
    pl_dseq_dump_t *d = &m->dseq;
    if (!g.touch) {
        // Начало касания: элемент под пальцем, кнопки срабатывают сразу.
        g.touch = 1;
        g.drag_moved = 0;
        if (g.picking) {
            g.id = PL_DST_NONE;
            if (m->dseq_have) {
                pick_input(m, x0, y0);
            } else {
                g.picking = PICK_NONE;
            }
            return;
        }
        g.id = pl_dseq_at(g.view, x0, y0, &g.arg, &g.row);
        if (!m->dseq_have) {
            g.id = PL_DST_NONE; // метаданных синта ещё нет: значения не настоящие
            return;
        }
        if (g.id == PL_DST_RUN) {
            int run = d->run ? 0 : 1;
            if (pl_model_dseq_ctrl(m, run, d->edit)) {
                link_dseq_ctrl(run, d->edit, 0, 0, 0, 0);
            }
        } else if (g.id == PL_DST_VIEW) {
            g.view = g.view == PL_DSEQ_PATTERN ? PL_DSEQ_SONG : PL_DSEQ_PATTERN;
            g.drawn_tier_ok = g.drawn_song_ok = 0;
            g.drawn_mark = g.drawn_cm = -2;
        } else if (g.id == PL_DST_VAR) {
            if (multi_var(g.drum)) {
                g.sub[g.drum] = (uint8_t)((g.sub[g.drum] + 1) % 3);
                g.drawn_tool = -1;
            }
        } else if (g.id == PL_DST_SETTINGS) {
            g.picking = PICK_SETTINGS;
            g.drawn_pick = -1;
        } else if (g.id == PL_DST_BRUSH) {
            g.brush = g.arg;
            g.drawn_tool = -1;
        } else if (g.id == PL_DST_PAT) {
            if (pl_model_dseq_ctrl(m, PL_SEQ_KEEP, g.arg)) {
                link_dseq_ctrl(PL_SEQ_KEEP, g.arg, 0, 0, 0, 0);
                if (g.page >= (d->len[g.arg] > 16 ? 2 : 1)) {
                    g.page = 0;
                }
                g.drawn_tier_ok = 0;
                g.drawn_tool = -1;
                g.drawn_mark = g.drawn_cm = -2;
            }
        } else if (g.id == PL_DST_PAGE) {
            if (g.arg < (d->len[d->edit] > 16 ? 2 : 1)) {
                g.page = g.arg;
                g.drawn_tier_ok = 0;
                g.drawn_tool = -1;
                g.drawn_mark = -2;
            }
        } else if (g.id == PL_DST_BAR) {
            pl_dseq_drag_begin(&g.drag, g.brush, g.sub[g.drum]);
        } else if (g.id == PL_DST_CELL) {
            g.picking = PICK_CELL;
            g.pick_row = g.row;
            g.pick_cell = g.arg;
            g.drawn_pick = -1;
        } else if (g.id == PL_DST_REP) {
            g.picking = PICK_REP;
            g.pick_row = g.row;
            g.pick_cell = 0;
            g.drawn_pick = -1;
        }
    }
    if (!m->dseq_have || g.id != PL_DST_BAR) {
        return;
    }
    if (abs(x - x0) > 6 || abs(y - y0) > 6) {
        g.drag_moved = 1;
    }
    uint8_t *win = m->dseq.pat[d->edit][g.drum] + g.page * 16;
    int changed = pl_dseq_drag(&g.drag, win, x, y, g.drag_moved);
    // Даже ROLL по пустому шагу меняет выбор для энкодеров.
    if (g.drag.last_step >= 0) g.focus = g.drag.last_step;
    if (changed) link_dseq_step(d->edit, g.drum, g.page * 16 + g.focus, win[g.focus]);
}

int ud_stamp_grids(pl_model_t *m, int seq_any_run)
{
    if (!m || !m->have || !m->dseq_have) {
        return -1;
    }
    int was_on = m->raw[PL_PAGE_GRIDS][1] != 0;
    if (was_on && pl_model_local_set(m, PL_PAGE_GRIDS, 1, 0)) {
        link_set(PL_PAGE_GRIDS, 1, 0); // живой Grids выключаем: шаги теперь в секвенсере
    }
    int pat = m->dseq.edit;
    pl_dseq_stamp_grids(&m->dseq, pat, m->raw[PL_PAGE_GRIDS], m->gpat);
    static const int STAMPED[] = {0, 1, 3, 4}; // бочка, малый, хэты, тарелки; клэп, томы, рим и колокол целы
    for (size_t i = 0; i < sizeof STAMPED / sizeof STAMPED[0]; i++) {
        int dr = STAMPED[i];
        link_dseq_pat_drum(pat, dr, m->dseq.pat[pat][dr]);
    }
    int start = !m->dseq.run && (was_on || seq_any_run);
    if (start) {
        m->dseq.run = 1;
    }
    link_dseq_ctrl(start ? 1 : PL_SEQ_KEEP, pat, pat, m->dseq.len[pat], m->dseq.div[pat], m->dseq.swing[pat]);
    g.page = 0;
    g.drawn_tier_ok = 0;
    g.drawn_tool = -1;
    return pat;
}
