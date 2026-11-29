// Нижний ряд страницы модулятора: форма и текущий выход одним объектом LVGL, рядом кнопка TARGETS.
// Тап по форме разворачивает редактор DRAW1..DRAW4 на рабочую область MOD: канва, пресеты, сглаживание, CLEAR, NORM.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "link.h"
#include "pl_gesture.h"
#include "pl_mod.h"
#include "pl_wave.h"
#include "ui_priv.h"

#define WAVE_X 9
#define WAVE_Y (UI_WORK_Y + 4 + 4 * PL_IA_ROW_H)
#define WAVE_W 306
#define WAVE_H PL_CARD_H
#define TARGET_X 321
#define TARGET_W PL_CARD_W
#define SAMPLES 76

#define ED_CANVAS_X 8
#define ED_CANVAS_Y 48
#define ED_CANVAS_W (UI_W - 16)
#define ED_CANVAS_H 214
#define ED_BACK_X 8
#define ED_BACK_Y 4
#define ED_BACK_W 76
#define ED_BACK_H 36
#define ED_BTN_X0 11
#define ED_BTN_Y 274
#define ED_BTN_W 62
#define ED_BTN_H 64
#define ED_BTN_GAP 4
#define ED_BTNS 7

static const char *const BTN_NAME[ED_BTNS] = {"SIN", "TRI", "SAW", "SQR", "SMOOTH", "CLEAR", "NORM"};

static struct {
    lv_obj_t *wave, *targets, *label;
    lv_obj_t *ed, *ed_canvas, *ed_back, *ed_back_lbl, *ed_title;
    lv_obj_t *ed_btn[ED_BTNS], *ed_btn_lbl[ED_BTNS];
    int shape, out, attack, decay, dot_x, count;
    int drawn_shape, drawn_out, drawn_attack, drawn_decay, drawn_dot_x, drawn_count;
    int edit, k, phase;
    int drawn_phase, drawn_rev, rev;
    int last_i, last_v, dirty;
    uint32_t sent_ms;
    uint8_t pt[PL_WAVE_POINTS];
} md;

static float rnd01(int n)
{
    uint32_t x = (uint32_t)n * 1664525u + 1013904223u;
    x ^= x >> 16;
    return (float)(x & 0xffff) * (1.0f / 65535.0f);
}

static float shape_at(int shape, float p, int attack, int decay)
{
    switch (shape) {
    case 0: return sinf(2.0f * (float)M_PI * p);
    case 1: return p < 0.25f ? 4.0f * p : p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f;
    case 2: return 1.0f - 2.0f * p;
    case 3: return 2.0f * p - 1.0f;
    case 4: return p < 0.5f ? 1.0f : -1.0f;
    case 5: return rnd01((int)(p * 8.0f)) * 2.0f - 1.0f;
    case 6: {
        float x = p * 8.0f;
        int n = (int)x;
        float f = x - (float)n;
        float a = rnd01(n) * 2.0f - 1.0f, b = rnd01(n + 1) * 2.0f - 1.0f;
        f = f * f * (3.0f - 2.0f * f);
        return a + (b - a) * f;
    }
    case PL_MOD_SHAPE_DRAW: return pl_wave_value(md.pt, p);
    default: {
        float aw = pl_mod_env_split(attack, decay); // та же доля, по которой pl_mod_dot ставит точку
        if (p < aw) {
            return p / aw;
        }
        return exp2f(-6.644f * (p - aw) / (1.0f - aw));
    }
    }
}

static void wave_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(md.wave, &base);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TRACK);
    int zero = md.shape == PL_MOD_SHAPE_ENV ? WAVE_H - 10 : WAVE_H / 2;
    lv_area_t z = {base.x1 + 7, base.y1 + zero, base.x2 - 7, base.y1 + zero};
    lv_draw_fill(layer, &f, &z);

    f.color = lv_color_hex(C_MOD);
    f.radius = 1;
    for (int i = 0; i < SAMPLES; i++) {
        float p = (float)i / (float)(SAMPLES - 1);
        float v = shape_at(md.drawn_shape, p, md.drawn_attack, md.drawn_decay);
        int y = md.drawn_shape == PL_MOD_SHAPE_ENV ? zero - (int)(v * (WAVE_H - 20)) : zero - (int)(v * (WAVE_H / 2 - 8));
        int x = 8 + i * (WAVE_W - 16) / (SAMPLES - 1);
        lv_area_t a = {base.x1 + x, base.y1 + (y < zero ? y : zero), base.x1 + x + 1,
                       base.y1 + (y < zero ? zero : y)};
        lv_draw_fill(layer, &f, &a);
    }

    float v = (float)md.drawn_out / 127.0f;
    int y = md.drawn_shape == PL_MOD_SHAPE_ENV ? zero - (int)(v * (WAVE_H - 20)) : zero - (int)(v * (WAVE_H / 2 - 8));
    f.color = lv_color_hex(C_TEXT);
    f.radius = 5;
    lv_area_t dot = {base.x1 + md.drawn_dot_x - 5, base.y1 + y - 5, base.x1 + md.drawn_dot_x + 4,
                     base.y1 + y + 4};
    lv_draw_fill(layer, &f, &dot);
}

static void ed_canvas_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(md.ed_canvas, &base);
    int x0 = base.x1 + 4, y0 = base.y1 + 4;
    int w = ED_CANVAS_W - 8, h = ED_CANVAS_H - 8;
    int zero = y0 + h / 2;

    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TRACK);
    for (int i = 0; i <= 8; i++) {
        int x = x0 + i * w / 8;
        lv_area_t a = {x, y0, x, y0 + h};
        lv_draw_fill(layer, &f, &a);
    }
    lv_area_t z = {x0, zero, x0 + w, zero};
    lv_draw_fill(layer, &f, &z);

    f.color = lv_color_hex(C_MOD);
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        int x = x0 + i * w / (PL_WAVE_POINTS - 1);
        int y = y0 + (255 - md.pt[i]) * h / 255;
        lv_area_t a = {x, y < zero ? y : zero, x + 2, y < zero ? zero : y};
        lv_draw_fill(layer, &f, &a);
    }

    f.color = lv_color_hex(C_DIM);
    int cx = x0 + md.phase * w / 255;
    lv_area_t cur = {cx, y0, cx, y0 + h};
    lv_draw_fill(layer, &f, &cur);

    int oy = zero - md.out * (h / 2 - 8) / 127;
    f.color = lv_color_hex(C_TEXT);
    f.radius = 5;
    lv_area_t dot = {cx - 5, oy - 5, cx + 4, oy + 4};
    lv_draw_fill(layer, &f, &dot);
}

static lv_obj_t *tile(lv_obj_t *parent, int x, int y, int w, int h, lv_obj_t **lbl, const char *text, int font)
{
    lv_obj_t *t = ui_box(parent, x, y, w, h, C_TILE);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_style_border_width(t, 1, 0);
    lv_obj_set_style_border_color(t, lv_color_hex(C_TILE_BRD), 0);
    *lbl = ui_label(t, font ? &bc_15 : &bc_17, C_DIM);
    lv_label_set_text(*lbl, text);
    lv_obj_center(*lbl);
    return t;
}

static void ed_build(lv_obj_t *parent)
{
    md.ed = ui_box(parent, 0, 0, UI_W, UI_WORK_H, C_BG);
    md.ed_canvas = ui_box(md.ed, ED_CANVAS_X, ED_CANVAS_Y, ED_CANVAS_W, ED_CANVAS_H, C_FIELD);
    lv_obj_set_style_radius(md.ed_canvas, 10, 0);
    lv_obj_set_style_border_width(md.ed_canvas, 1, 0);
    lv_obj_set_style_border_color(md.ed_canvas, lv_color_hex(C_TILE_BRD), 0);
    lv_obj_add_event_cb(md.ed_canvas, ed_canvas_draw, LV_EVENT_DRAW_MAIN, NULL);

    md.ed_back = tile(md.ed, ED_BACK_X, ED_BACK_Y, ED_BACK_W, ED_BACK_H, &md.ed_back_lbl, UI_SYM_LEFT " BACK", 0);
    md.ed_title = ui_label(md.ed, &bc_17, C_MOD);
    lv_obj_set_pos(md.ed_title, 96, 14);
    lv_label_set_text(md.ed_title, "MOD 1  DRAW");

    for (int i = 0; i < ED_BTNS; i++) {
        int x = ED_BTN_X0 + i * (ED_BTN_W + ED_BTN_GAP);
        md.ed_btn[i] = tile(md.ed, x, ED_BTN_Y, ED_BTN_W, ED_BTN_H, &md.ed_btn_lbl[i],
                            BTN_NAME[i], strcmp(BTN_NAME[i], "SMOOTH") == 0);
    }
    ui_show(md.ed, 0);
}

void um_build(lv_obj_t *grid)
{
    md.wave = ui_box(grid, WAVE_X, WAVE_Y - UI_WORK_Y, WAVE_W, WAVE_H, C_FIELD);
    lv_obj_set_style_radius(md.wave, 10, 0);
    lv_obj_set_style_border_width(md.wave, 1, 0);
    lv_obj_set_style_border_color(md.wave, lv_color_hex(C_TILE_BRD), 0);
    lv_obj_add_event_cb(md.wave, wave_draw, LV_EVENT_DRAW_MAIN, NULL);

    md.targets = ui_box(grid, TARGET_X, WAVE_Y - UI_WORK_Y, TARGET_W, WAVE_H, C_TILE);
    lv_obj_set_style_radius(md.targets, 10, 0);
    lv_obj_set_style_border_width(md.targets, 1, 0);
    lv_obj_set_style_border_color(md.targets, lv_color_hex(C_MOD), 0);
    md.label = ui_label(md.targets, &bc_17, C_MOD);
    lv_obj_center(md.label);
    md.drawn_shape = md.drawn_out = md.drawn_attack = md.drawn_decay = md.drawn_dot_x = md.drawn_count = -1000;
    md.count = -1;
    md.edit = md.k = 0;
    md.last_i = -1;
    md.drawn_phase = md.drawn_rev = -1;
    ed_build(grid);
    um_show(0);
}

void um_show(int on)
{
    if (!on && md.edit) {
        if (md.dirty) {
            link_wave(md.k, md.pt, 1);
            md.dirty = 0;
        }
        md.edit = 0;
    }
    ui_show(md.wave, on && !md.edit);
    ui_show(md.targets, on && !md.edit);
    ui_show(md.ed, on && md.edit);
}

int um_targets_at(int x, int y)
{
    return x >= TARGET_X && x < TARGET_X + TARGET_W && y >= WAVE_Y && y < WAVE_Y + WAVE_H;
}

static int in_wave(int x, int y)
{
    return x >= WAVE_X && x < WAVE_X + WAVE_W && y >= WAVE_Y && y < WAVE_Y + WAVE_H;
}

static int in_canvas(int x, int y)
{
    int top = UI_WORK_Y + ED_CANVAS_Y;
    return x >= ED_CANVAS_X && x < ED_CANVAS_X + ED_CANVAS_W && y >= top && y < top + ED_CANVAS_H;
}

static int btn_at(int x, int y)
{
    int top = UI_WORK_Y + ED_BTN_Y;
    if (y < top || y >= top + ED_BTN_H) {
        return -1;
    }
    for (int i = 0; i < ED_BTNS; i++) {
        int x0 = ED_BTN_X0 + i * (ED_BTN_W + ED_BTN_GAP);
        if (x >= x0 && x < x0 + ED_BTN_W) {
            return i;
        }
    }
    return -1;
}

static void ed_open(pl_model_t *m, int page)
{
    int k = page - PL_PAGE_MOD1;
    if (!m->have || k < 0 || k >= PL_MOD_PAGES || !(m->mod_have >> k & 1)) {
        return;
    }
    md.k = k;
    md.edit = 1;
    md.last_i = -1;
    md.dirty = 0;
    md.sent_ms = 0;
    memcpy(md.pt, m->mod_draw[k], sizeof md.pt);
    md.rev++;
    if (pl_model_local_set(m, page, 1, PL_MOD_SHAPE_DRAW)) {
        link_set(page, 1, PL_MOD_SHAPE_DRAW);
    }
    char t[20];
    snprintf(t, sizeof t, "MOD %d  DRAW", k + 1);
    ui_text(md.ed_title, t);
    ui_show(md.ed, 1);
    ui_show(md.wave, 0);
    ui_show(md.targets, 0);
    lv_obj_invalidate(md.ed_canvas);
}

static void ed_close(void)
{
    if (!md.edit) {
        return;
    }
    if (md.dirty) {
        link_wave(md.k, md.pt, 1);
        md.dirty = 0;
    }
    md.edit = 0;
    md.last_i = -1;
    ui_show(md.ed, 0);
    ui_show(md.wave, 1);
    ui_show(md.targets, 1);
}

static void send_now(uint32_t ms)
{
    if (!md.dirty) {
        return;
    }
    link_wave(md.k, md.pt, 1);
    md.dirty = 0;
    md.sent_ms = ms;
}

static void draw_column(pl_model_t *m, int i, int v)
{
    if (i < 0 || i >= PL_WAVE_POINTS) {
        return;
    }
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    if (pl_model_wave_point(m, md.k, i, v)) {
        md.pt[i] = (uint8_t)v;
        md.dirty = 1;
    }
}

static void draw_to(pl_model_t *m, int px, int py)
{
    int x0 = ED_CANVAS_X + 4, y0 = UI_WORK_Y + ED_CANVAS_Y + 4;
    int w = ED_CANVAS_W - 8, h = ED_CANVAS_H - 8;
    int i = (px - x0) * (PL_WAVE_POINTS - 1) / w;
    int v = 255 - (py - y0) * 255 / h;
    i = i < 0 ? 0 : i >= PL_WAVE_POINTS ? PL_WAVE_POINTS - 1 : i;
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    if (md.last_i >= 0 && md.last_i != i) {
        int a = md.last_i, b = i;
        if (a > b) {
            int t = a;
            a = b;
            b = t;
        }
        for (int k = a + 1; k < b; k++) {
            int vv = md.last_v + (v - md.last_v) * (k - md.last_i) / (i - md.last_i);
            draw_column(m, k, vv);
        }
    }
    draw_column(m, i, v);
    md.last_i = i;
    md.last_v = v;
    md.rev++;
    lv_obj_invalidate(md.ed_canvas);
}

static void ed_action(pl_model_t *m, int b, uint32_t ms)
{
    uint8_t pt[PL_WAVE_POINTS];
    memcpy(pt, m->mod_draw[md.k], sizeof pt);
    if (b <= PL_WAVE_SQR) {
        pl_wave_preset(pt, b);
    } else if (b == 4) {
        pl_wave_smooth(pt);
    } else if (b == 5) {
        pl_wave_clear(pt);
    } else {
        pl_wave_normalize(pt);
    }
    if (pl_model_wave_set(m, md.k, pt, 1)) {
        memcpy(md.pt, pt, sizeof md.pt);
        md.rev++;
        md.dirty = 1;
        send_now(ms);
        lv_obj_invalidate(md.ed_canvas);
    }
}

int um_input(pl_model_t *m, int page, int down, int x, int y, int x0, int y0, int tap, uint32_t ms)
{
    int k = page - PL_PAGE_MOD1;
    if (k < 0 || k >= PL_MOD_PAGES) {
        return 0;
    }
    if (!md.edit) {
        if (in_wave(x0, y0) && !um_targets_at(x0, y0)) {
            if (tap) {
                ed_open(m, page);
            }
            return 1; // полоска формы не отдаёт касание карточкам под ней
        }
        return 0;
    }
    md.k = k;
    if (tap) {
        if (x0 >= ED_BACK_X && x0 < ED_BACK_X + ED_BACK_W && y0 >= UI_WORK_Y + ED_BACK_Y &&
            y0 < UI_WORK_Y + ED_BACK_Y + ED_BACK_H) {
            ed_close();
            return 1;
        }
        int b = btn_at(x0, y0);
        if (b >= 0) {
            ed_action(m, b, ms);
            return 1;
        }
    }
    if (down && in_canvas(x0, y0) && in_canvas(x, y)) {
        if (md.last_i < 0) {
            md.last_i = -1;
        }
        draw_to(m, x, y);
        if (md.dirty && (uint32_t)(ms - md.sent_ms) >= 50) {
            send_now(ms);
        }
        return 1;
    }
    if (!down) {
        send_now(ms);
        md.last_i = -1;
    }
    return 1;
}

void um_draw(const pl_model_t *m, int page)
{
    int k = page - PL_PAGE_MOD1;
    if (k < 0 || k >= PL_MOD_PAGES) {
        return;
    }
    const uint8_t *raw = m->mod_knob[k];
    md.shape = raw[1];
    md.out = m->mod_out[k];
    md.attack = raw[6];
    md.decay = raw[7];
    md.phase = m->mod_phase[k];
    md.count = pl_mod_count(m, k);
    if (memcmp(md.pt, m->mod_draw[k], sizeof md.pt) != 0) {
        memcpy(md.pt, m->mod_draw[k], sizeof md.pt);
        md.rev++;
    }

    // По горизонтали - место в периоде с синта (PL_MOD_POS), не свой счётчик: точка идёт по кривой и при запусках,
    // и при синхронизации с клоком.
    md.dot_x = 8 + pl_mod_dot(md.shape, md.out, m->mod_phase[k], md.attack, md.decay) * (WAVE_W - 16) / 255;

    if (md.edit) {
        if (md.drawn_phase != md.phase || md.drawn_rev != md.rev || md.drawn_out != md.out) {
            md.drawn_phase = md.phase;
            md.drawn_rev = md.rev;
            md.drawn_out = md.out;
            lv_obj_invalidate(md.ed_canvas);
        }
        return;
    }

    if (md.drawn_shape != md.shape || md.drawn_out != md.out || md.drawn_attack != md.attack ||
        md.drawn_decay != md.decay || md.drawn_dot_x != md.dot_x || md.drawn_rev != md.rev) {
        md.drawn_shape = md.shape;
        md.drawn_out = md.out;
        md.drawn_attack = md.attack;
        md.drawn_decay = md.decay;
        md.drawn_dot_x = md.dot_x;
        md.drawn_rev = md.rev;
        lv_obj_invalidate(md.wave);
    }
    if (md.drawn_count != md.count) {
        char text[20];
        snprintf(text, sizeof text, "TARGETS %d", md.count);
        ui_text(md.label, text);
        md.drawn_count = md.count;
    }
}
