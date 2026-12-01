// Редактор 2D-вейвтейбла DRAW (4x4, 16 волн по 128 точек) в рабочей области 480x356.
// Четыре плоскости: MAP (сетка 4x4 + 3D-поверхность), WAVE (форма во времени),
// SPEC (16 гармоник с ДПФ/ОДПФ), XY (2D-петля Лиссажу).
// Один объект LVGL на весь экран: всё рисуется в LV_EVENT_DRAW_MAIN, куча LVGL почти не тратится.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "link.h"
#include "pl_wave.h"
#include "pl_wt.h"
#include "ui_priv.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum { MODE_MAP = 0, MODE_WAVE, MODE_SPEC, MODE_XY, MODE_COUNT };

#define TOP_Y 4
#define TOP_H 34
#define MODE_X0 8
#define MODE_W 70
#define MODE_GAP 4
#define CELL_X 308
#define CELL_W 164

#define CVS_X 8
#define CVS_Y 44
#define CVS_W 464
#define CVS_H 250

#define BOT_Y 300
#define BOT_H 52
#define BOT_X0 8
#define BOT_W 464
#define BOT_GAP 4

#define XY_PAD_X (CVS_X + 6)
#define XY_PAD_Y (CVS_Y + 7)
#define XY_PAD_S 236
#define XY_PRV_X (XY_PAD_X + XY_PAD_S + 10)
#define XY_PRV_W (CVS_X + CVS_W - 6 - XY_PRV_X)
#define XY_MAX_PTS 128

#define MAP_GAP 4
#define MAP_CW ((CVS_W - 12 - (PL_WT_X - 1) * MAP_GAP) / PL_WT_X)
#define MAP_CH ((CVS_H - 12 - (PL_WT_Y - 1) * MAP_GAP) / PL_WT_Y)
#define MAP_GX0 (CVS_X + (CVS_W - (PL_WT_X * MAP_CW + (PL_WT_X - 1) * MAP_GAP)) / 2)
#define MAP_GY0 (CVS_Y + (CVS_H - (PL_WT_Y * MAP_CH + (PL_WT_Y - 1) * MAP_GAP)) / 2)
#define MAP_SPAN_X ((PL_WT_X - 1) * (MAP_CW + MAP_GAP))
#define MAP_SPAN_Y ((PL_WT_Y - 1) * (MAP_CH + MAP_GAP))

#define SEND_MS 60
#define XY_SEND_MS 30

static const char *const MODE_NAME[MODE_COUNT] = {"MAP", "WAVE", "SPEC", "XY"};
static const char *const BTN_MAP[6] = {"EDIT", "3D", "FILL", "COPY", "PASTE", "RESET"};
static const char *const BTN_WAVE[7] = {"SIN", "TRI", "SAW", "SQR", "SMOOTH", "CLEAR", "NORM"};
static const char *const BTN_SPEC[6] = {"FUND", "SAW", "ODD", "RICH", "CLEAR", "NORM"};
static const char *const BTN_XY[6] = {"CIRCLE", "FIG8", "STAR", "ROT", "SPREAD", "CLEAR"};

static struct {
    lv_obj_t *box;
    int mode;
    int map3d;
    int sel_x, sel_y;
    int live_x, live_y; // текущие WAVE X / WAVE Y голоса (0..127)
    int drawn_lx, drawn_ly;
    uint32_t drawn_rev, local_rev;
    int dirty_cell;
    uint32_t sent_ms;
    int last_i, last_v;
    int drag_kind; // 0 нет, 1 волна, 2 спектр, 3 XY, 4 поворот 3D, 5 перенос WAVE X/Y на MAP
    int drag_x, drag_y;
    int xy_dirty;
    int xy_page;
    int xy_sent_x, xy_sent_y;
    uint32_t xy_sent_ms;
    float yaw, pitch; // углы обзора 3D-поверхности
    uint8_t pt[PL_WT_CELLS][PL_WT_POINTS];
    uint8_t harms[PL_WT_HARMS];
    uint8_t clip[PL_WT_POINTS];
    int has_clip;
    int16_t xy_x[XY_MAX_PTS], xy_y[XY_MAX_PTS];
    int xy_n;
    int xy_ang; // 0..7 (шаг 45 градусов)
} dw;

static int sel_cell(void)
{
    return pl_wt_cell(dw.sel_x, dw.sel_y);
}

static void sync_spec_from_cell(void)
{
    pl_wt_to_spec(dw.pt[sel_cell()], dw.harms);
}

static void xy_make_preset(int kind)
{
    dw.xy_n = 64;
    for (int i = 0; i < dw.xy_n; i++) {
        float a = 2.0f * (float)M_PI * (float)i / (float)dw.xy_n;
        float x = 0.0f, y = 0.0f;
        if (kind == 0) { // CIRCLE
            x = cosf(a);
            y = sinf(a);
        } else if (kind == 1) { // FIG8
            x = sinf(a);
            y = sinf(2.0f * a);
        } else { // STAR (5-лучевая эпитрохоида)
            float r = 0.65f + 0.35f * cosf(5.0f * a);
            x = r * cosf(a);
            y = r * sinf(a);
        }
        dw.xy_x[i] = (int16_t)lrintf(x * 100.0f);
        dw.xy_y[i] = (int16_t)lrintf(y * 100.0f);
    }
}

static void draw_pill(lv_layer_t *layer, int x, int y, int w, int h, const char *text, int active, uint32_t col,
                      const lv_font_t *font)
{
    lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 8;
    f.color = lv_color_hex(active ? ui_mix(C_TILE, col, 48) : C_TILE);
    lv_draw_fill(layer, &f, &a);

    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 8;
    b.width = active ? 2 : 1;
    b.color = lv_color_hex(active ? col : C_TILE_BRD);
    lv_draw_border(layer, &b, &a);

    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = font;
    l.color = lv_color_hex(active ? col : C_DIM);
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text = text;
    int fh = lv_font_get_line_height(font);
    lv_area_t ta = {x + 2, y + (h - fh) / 2, x + w - 3, y + (h + fh) / 2};
    lv_draw_label(layer, &l, &ta);
}

static void draw_seg(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t col, int width)
{
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.p1.x = (lv_value_precise_t)x1;
    ln.p1.y = (lv_value_precise_t)y1;
    ln.p2.x = (lv_value_precise_t)x2;
    ln.p2.y = (lv_value_precise_t)y2;
    ln.color = lv_color_hex(col);
    ln.width = width;
    lv_draw_line(layer, &ln);
}

static void draw_map_2d(lv_layer_t *layer, int ox, int oy)
{
    const int gap = MAP_GAP;
    const int cw = MAP_CW;
    const int ch = MAP_CH;
    const int gx0 = ox + MAP_GX0;
    const int gy0 = oy + MAP_GY0;

    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);

    for (int y = 0; y < PL_WT_Y; y++) {
        for (int x = 0; x < PL_WT_X; x++) {
            int cx = gx0 + x * (cw + gap);
            int cy = gy0 + y * (ch + gap);
            int sel = (x == dw.sel_x && y == dw.sel_y);
            int corner = (x == 0 || x == PL_WT_X - 1) && (y == 0 || y == PL_WT_Y - 1);

            lv_area_t ca = {cx, cy, cx + cw - 1, cy + ch - 1};
            f.radius = 6;
            f.color = lv_color_hex(sel ? ui_mix(C_TILE, C_ACCENT, 36) : C_TILE);
            lv_draw_fill(layer, &f, &ca);

            b.radius = 6;
            b.width = sel ? 2 : 1;
            b.color = lv_color_hex(sel ? C_ACCENT : corner ? C_MUTED : C_TILE_BRD);
            lv_draw_border(layer, &b, &ca);

            // Миниатюра волны (32 сегмента).
            const uint8_t *w = dw.pt[pl_wt_cell(x, y)];
            int px0 = cx + 5, pw = cw - 10;
            int py0 = cy + 6, ph = ch - 12;
            uint32_t wc = sel ? C_ACCENT : C_TEXT;
            int prev_x = px0;
            int prev_y = py0 + (255 - w[0]) * ph / 255;
            for (int i = 1; i < 32; i++) {
                int idx = i * PL_WT_POINTS / 32;
                int nx = px0 + i * pw / 31;
                int ny = py0 + (255 - w[idx]) * ph / 255;
                draw_seg(layer, prev_x, prev_y, nx, ny, wc, sel ? 2 : 1);
                prev_x = nx;
                prev_y = ny;
            }
        }
    }

    // Живая точка положения (WAVE X, WAVE Y) голоса поверх сетки 4x4.
    int span_x = (PL_WT_X - 1) * (cw + gap);
    int span_y = (PL_WT_Y - 1) * (ch + gap);
    int lx = gx0 + cw / 2 + dw.live_x * span_x / 127;
    int ly = gy0 + ch / 2 + dw.live_y * span_y / 127;
    f.color = lv_color_hex(C_OK);
    f.radius = 6;
    lv_area_t dot = {lx - 5, ly - 5, lx + 5, ly + 5};
    lv_draw_fill(layer, &f, &dot);
    b.radius = 6;
    b.width = 2;
    b.color = lv_color_hex(C_BG);
    lv_draw_border(layer, &b, &dot);
}

// Проекция точки 3D-поверхности (u in [-1,1], v in [-1,1], z in [-1,1]) в экранные координаты.
static void proj_3d(float u, float v, float z, int cx, int cy, int *sx, int *sy)
{
    float cyw = cosf(dw.yaw), syw = sinf(dw.yaw);
    float cpi = cosf(dw.pitch), spi = sinf(dw.pitch);
    float rx = u * cyw - v * syw;
    float ry = u * syw + v * cyw;
    float rz = z * cpi - ry * spi;
    float depth = ry * cpi + z * spi;
    float persp = 1.0f / (1.0f + depth * 0.18f);
    *sx = cx + (int)lrintf(rx * 155.0f * persp);
    *sy = cy - (int)lrintf(rz * 82.0f * persp);
}

static void draw_map_3d(lv_layer_t *layer, int ox, int oy)
{
    int cx = ox + CVS_X + CVS_W / 2;
    int cy = oy + CVS_Y + CVS_H / 2 + 12;

    // 4 ряда (Y = 0..3), вдоль каждого ряда соединяем 4 волны (X = 0..3) как единый 3D-ландшафт.
    // Рисуем 8 срезов по фазе (поперечные рёбра) и 4x4 волн в перспективе.
    for (int y = 0; y < PL_WT_Y; y++) {
        float v = ((float)y / 1.5f) - 1.0f; // -1..+1
        int k_depth = 60 + y * 65;          // дальние ряды темнее, ближние ярче
        for (int x = 0; x < PL_WT_X; x++) {
            const uint8_t *w = dw.pt[pl_wt_cell(x, y)];
            int sel = (x == dw.sel_x && y == dw.sel_y);
            uint32_t col = sel ? C_ACCENT : ui_mix(C_MUTED, C_BSP, k_depth);
            float u0 = -1.0f + (float)x * 0.5f;
            int prev_x = 0, prev_y = 0;
            for (int i = 0; i <= 24; i++) {
                int idx = (i * PL_WT_POINTS / 24) & (PL_WT_POINTS - 1);
                float u = u0 + ((float)i / 24.0f) * 0.46f;
                float z = ((float)w[idx] - 128.0f) * (1.0f / 127.0f) * 0.55f;
                int sx, sy;
                proj_3d(u, v, z, cx, cy, &sx, &sy);
                if (i > 0) {
                    draw_seg(layer, prev_x, prev_y, sx, sy, col, sel ? 2 : 1);
                }
                prev_x = sx;
                prev_y = sy;
            }
        }
    }

    // Поперечные направляющие сетки (4 столбца X по оси Y).
    for (int x = 0; x <= PL_WT_X; x++) {
        float u = -1.0f + (float)x * 0.5f;
        int x0, y0, x1, y1;
        proj_3d(u, -1.0f, -0.55f, cx, cy, &x0, &y0);
        proj_3d(u, 1.0f, -0.55f, cx, cy, &x1, &y1);
        draw_seg(layer, x0, y0, x1, y1, C_TRACK, 1);
    }

    // Живая точка (WAVE X, WAVE Y) на 3D-поверхности.
    float lu = -0.77f + ((float)dw.live_x / 127.0f) * 1.54f;
    float lv = -1.0f + ((float)dw.live_y / 127.0f) * 2.0f;
    int lx, ly;
    proj_3d(lu, lv, 0.25f, cx, cy, &lx, &ly);
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_OK);
    f.radius = 6;
    lv_area_t dot = {lx - 5, ly - 5, lx + 5, ly + 5};
    lv_draw_fill(layer, &f, &dot);
}

static void draw_wave_canvas(lv_layer_t *layer, int ox, int oy)
{
    int x0 = ox + CVS_X + 6, y0 = oy + CVS_Y + 6;
    int w = CVS_W - 12, h = CVS_H - 12;
    int zero = y0 + h / 2;

    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.color = lv_color_hex(C_TRACK);
    for (int i = 0; i <= 8; i++) {
        int gx = x0 + i * w / 8;
        lv_area_t a = {gx, y0, gx, y0 + h};
        lv_draw_fill(layer, &f, &a);
    }
    lv_area_t za = {x0, zero, x0 + w, zero};
    lv_draw_fill(layer, &f, &za);

    const uint8_t *pt = dw.pt[sel_cell()];
    f.color = lv_color_hex(ui_mix(C_FIELD, C_ACCENT, 80));
    for (int i = 0; i < PL_WT_POINTS; i++) {
        int px = x0 + i * w / (PL_WT_POINTS - 1);
        int py = y0 + (255 - pt[i]) * h / 255;
        lv_area_t bar = {px, py < zero ? py : zero, px + 2, py < zero ? zero : py};
        lv_draw_fill(layer, &f, &bar);
    }
    int prev_x = x0, prev_y = y0 + (255 - pt[0]) * h / 255;
    for (int i = 1; i < PL_WT_POINTS; i++) {
        int px = x0 + i * w / (PL_WT_POINTS - 1);
        int py = y0 + (255 - pt[i]) * h / 255;
        draw_seg(layer, prev_x, prev_y, px, py, C_ACCENT, 2);
        prev_x = px;
        prev_y = py;
    }
}

static void draw_spec_canvas(lv_layer_t *layer, int ox, int oy)
{
    int x0 = ox + CVS_X + 10, y0 = oy + CVS_Y + 10;
    int w = CVS_W - 20, h = CVS_H - 34;
    int bw = w / PL_WT_HARMS;

    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_15;
    l.color = lv_color_hex(C_MUTED);
    l.align = LV_TEXT_ALIGN_CENTER;

    for (int k = 0; k < PL_WT_HARMS; k++) {
        int bx = x0 + k * bw + 2;
        int rw = bw - 4;
        lv_area_t bg = {bx, y0, bx + rw - 1, y0 + h};
        f.radius = 4;
        f.color = lv_color_hex(C_TILE);
        lv_draw_fill(layer, &f, &bg);

        int bh = dw.harms[k] * h / 255;
        if (bh > 0) {
            lv_area_t fg = {bx, y0 + h - bh, bx + rw - 1, y0 + h};
            f.color = lv_color_hex(k == 0 ? C_ACCENT : C_BSP);
            lv_draw_fill(layer, &f, &fg);
        }

        if (k == 0 || k == 3 || k == 7 || k == 11 || k == 15) {
            char num[4];
            snprintf(num, sizeof num, "%d", k + 1);
            l.text = num;
            lv_area_t la = {bx - 2, y0 + h + 4, bx + rw + 2, y0 + h + 20};
            lv_draw_label(layer, &l, &la);
        }
    }
}

static void draw_xy_canvas(lv_layer_t *layer, int ox, int oy)
{
    int px = ox + XY_PAD_X, py = oy + XY_PAD_Y, s = XY_PAD_S;
    int cx = px + s / 2, cy = py + s / 2;

    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 8;
    f.color = lv_color_hex(C_BG);
    lv_area_t pa = {px, py, px + s - 1, py + s - 1};
    lv_draw_fill(layer, &f, &pa);

    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 8;
    b.width = 1;
    b.color = lv_color_hex(C_TILE_BRD);
    lv_draw_border(layer, &b, &pa);

    // Перекрестие и ось проекции (угол dw.xy_ang * 45 градусов).
    draw_seg(layer, px + 6, cy, px + s - 6, cy, C_TRACK, 1);
    draw_seg(layer, cx, py + 6, cx, py + s - 6, C_TRACK, 1);
    float ang = (float)dw.xy_ang * (float)M_PI * 0.25f;
    int ax = (int)lrintf(cosf(ang) * (float)(s / 2 - 12));
    int ay = (int)lrintf(sinf(ang) * (float)(s / 2 - 12));
    draw_seg(layer, cx - ax, cy + ay, cx + ax, cy - ay, C_MUTED, 1);

    // Замкнутая 2D-кривая XY.
    if (dw.xy_n >= 2) {
        int rad = s / 2 - 10;
        for (int i = 0; i < dw.xy_n; i++) {
            int j = (i + 1) % dw.xy_n;
            int x1 = cx + dw.xy_x[i] * rad / 100;
            int y1 = cy - dw.xy_y[i] * rad / 100;
            int x2 = cx + dw.xy_x[j] * rad / 100;
            int y2 = cy - dw.xy_y[j] * rad / 100;
            draw_seg(layer, x1, y1, x2, y2, C_ACCENT, 2);
        }
    }

    // Правая панель: итоговая 1D-волна активной ячейки + угол проекции.
    int rx = ox + XY_PRV_X, ry = oy + XY_PAD_Y, rw = XY_PRV_W, rh = s;
    lv_area_t ra = {rx, ry, rx + rw - 1, ry + rh - 1};
    f.color = lv_color_hex(C_BG);
    lv_draw_fill(layer, &f, &ra);
    lv_draw_border(layer, &b, &ra);

    int wy0 = ry + 36, wh = rh - 48;
    int zero = wy0 + wh / 2;
    draw_seg(layer, rx + 6, zero, rx + rw - 6, zero, C_TRACK, 1);

    const uint8_t *pt = dw.pt[sel_cell()];
    int prev_x = rx + 6;
    int prev_y = wy0 + (255 - pt[0]) * wh / 255;
    for (int i = 1; i < 64; i++) {
        int idx = i * PL_WT_POINTS / 64;
        int nx = rx + 6 + i * (rw - 12) / 63;
        int ny = wy0 + (255 - pt[idx]) * wh / 255;
        draw_seg(layer, prev_x, prev_y, nx, ny, C_OK, 2);
        prev_x = nx;
        prev_y = ny;
    }

    char info[24];
    snprintf(info, sizeof info, "ANG %d DEG", dw.xy_ang * 45);
    lv_draw_label_dsc_t l;
    lv_draw_label_dsc_init(&l);
    l.font = &bc_15;
    l.color = lv_color_hex(C_DIM);
    l.align = LV_TEXT_ALIGN_CENTER;
    l.text = info;
    lv_area_t la = {rx + 4, ry + 8, rx + rw - 5, ry + 26};
    lv_draw_label(layer, &l, &la);
}

static void on_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t base;
    lv_obj_get_coords(dw.box, &base);
    int ox = base.x1, oy = base.y1;

    // Верхняя полоса: 4 плоскости + текущая ячейка.
    for (int i = 0; i < MODE_COUNT; i++) {
        int mx = ox + MODE_X0 + i * (MODE_W + MODE_GAP);
        draw_pill(layer, mx, oy + TOP_Y, MODE_W, TOP_H, MODE_NAME[i], dw.mode == i, C_ACCENT, &bc_17);
    }
    char cbuf[40];
    snprintf(cbuf, sizeof cbuf, UI_SYM_LEFT "  C %d,%d  " UI_SYM_RIGHT, dw.sel_x + 1, dw.sel_y + 1);
    draw_pill(layer, ox + CELL_X, oy + TOP_Y, CELL_W, TOP_H, cbuf, 0, C_DIM, &bc_17);

    // Рамка основной канвы.
    lv_area_t ca = {ox + CVS_X, oy + CVS_Y, ox + CVS_X + CVS_W - 1, oy + CVS_Y + CVS_H - 1};
    lv_draw_fill_dsc_t f;
    lv_draw_fill_dsc_init(&f);
    f.radius = 10;
    f.color = lv_color_hex(C_FIELD);
    lv_draw_fill(layer, &f, &ca);
    lv_draw_border_dsc_t b;
    lv_draw_border_dsc_init(&b);
    b.radius = 10;
    b.width = 1;
    b.color = lv_color_hex(C_TILE_BRD);
    lv_draw_border(layer, &b, &ca);

    switch (dw.mode) {
    case MODE_MAP:
        if (dw.map3d) {
            draw_map_3d(layer, ox, oy);
        } else {
            draw_map_2d(layer, ox, oy);
        }
        break;
    case MODE_WAVE: draw_wave_canvas(layer, ox, oy); break;
    case MODE_SPEC: draw_spec_canvas(layer, ox, oy); break;
    case MODE_XY: draw_xy_canvas(layer, ox, oy); break;
    default: break;
    }

    // Нижняя полоса кнопок текущей плоскости.
    const char *const *names = dw.mode == MODE_MAP    ? BTN_MAP
                               : dw.mode == MODE_WAVE ? BTN_WAVE
                               : dw.mode == MODE_SPEC ? BTN_SPEC
                                                      : BTN_XY;
    int n = dw.mode == MODE_WAVE ? 7 : 6;
    int bw = (BOT_W - (n - 1) * BOT_GAP) / n;
    for (int i = 0; i < n; i++) {
        int bx = ox + BOT_X0 + i * (bw + BOT_GAP);
        int on = (dw.mode == MODE_MAP && i == 1 && dw.map3d) || (dw.mode == MODE_MAP && i == 4 && dw.has_clip);
        draw_pill(layer, bx, oy + BOT_Y, bw, BOT_H, names[i], on, on && dw.mode == MODE_MAP && i == 1 ? C_BSP : C_ACCENT,
                  n == 7 ? &bc_15 : &bc_17);
    }
}

void udw_build(lv_obj_t *scr)
{
    dw.box = ui_box(scr, 0, UI_WORK_Y, UI_W, UI_WORK_H, C_BG);
    lv_obj_add_event_cb(dw.box, on_draw, LV_EVENT_DRAW_MAIN, NULL);
    dw.mode = MODE_MAP;
    dw.map3d = 0;
    dw.sel_x = dw.sel_y = 0;
    dw.dirty_cell = -1;
    dw.xy_page = -1;
    dw.xy_sent_x = dw.xy_sent_y = -1;
    dw.last_i = -1;
    dw.yaw = 0.55f;
    dw.pitch = 0.52f;
    pl_wt_init(dw.pt);
    sync_spec_from_cell();
    xy_make_preset(0);
    dw.drawn_rev = UINT32_MAX;
    dw.drawn_lx = dw.drawn_ly = -1;
    ui_show(dw.box, 0);
}

static int map_cell_knob(int c, int count)
{
    return (c * 127 + (count - 1) / 2) / (count - 1);
}

static int map_pos_knob(int pos, int c0, int span)
{
    int d = pos - c0;
    if (d <= 0) {
        return 0;
    }
    if (d >= span) {
        return 127;
    }
    return (d * 127 + span / 2) / span;
}

static void flush_live_xy(void)
{
    if (!dw.xy_dirty || dw.xy_page < 0) {
        return;
    }
    if (dw.live_x != dw.xy_sent_x) {
        link_set(dw.xy_page, 3, dw.live_x);
        dw.xy_sent_x = dw.live_x;
    }
    if (dw.live_y != dw.xy_sent_y) {
        link_set(dw.xy_page, 4, dw.live_y);
        dw.xy_sent_y = dw.live_y;
    }
    dw.xy_dirty = 0;
}

static void set_live_xy(pl_model_t *m, int page, int wx, int wy, int send_now, uint32_t ms)
{
    if (!m || !m->have || page < 0 || page >= PL_PAGES) {
        return;
    }
    wx = wx < 0 ? 0 : wx > 127 ? 127 : wx;
    wy = wy < 0 ? 0 : wy > 127 ? 127 : wy;
    if (pl_model_local_set(m, page, 3, wx)) {
        dw.live_x = wx;
        dw.drawn_lx = wx;
    }
    if (pl_model_local_set(m, page, 4, wy)) {
        dw.live_y = wy;
        dw.drawn_ly = wy;
    }
    dw.xy_page = page;
    dw.local_rev++;
    if (send_now || ms - dw.xy_sent_ms >= XY_SEND_MS) {
        if (send_now || wx != dw.xy_sent_x) {
            link_set(page, 3, wx);
            dw.xy_sent_x = wx;
        }
        if (send_now || wy != dw.xy_sent_y) {
            link_set(page, 4, wy);
            dw.xy_sent_y = wy;
        }
        dw.xy_sent_ms = ms;
        dw.xy_dirty = 0;
    } else {
        dw.xy_dirty = 1;
    }
}

void udw_show(int on)
{
    if (!on && dw.dirty_cell >= 0) {
        link_wt(dw.dirty_cell, dw.pt[dw.dirty_cell]);
        dw.dirty_cell = -1;
    }
    if (!on) {
        flush_live_xy();
        dw.drag_kind = 0;
        dw.last_i = -1;
    }
    ui_show(dw.box, on);
}

void udw_draw(const pl_model_t *m, int page)
{
    int lx = 0, ly = 0;
    if (m && m->have && page >= 0 && page < PL_PAGES) {
        lx = m->raw[page][3]; // WAVE X (TIMBRE)
        ly = m->raw[page][4]; // WAVE Y (MORPH)
    }
    if (m && m->wt_rev != dw.drawn_rev) {
        if (dw.drag_kind == 0) {
            memcpy(dw.pt, m->wt, sizeof dw.pt);
            sync_spec_from_cell();
        }
        dw.drawn_rev = m->wt_rev;
        dw.local_rev++;
    }
    if (lx != dw.drawn_lx || ly != dw.drawn_ly) {
        dw.live_x = lx;
        dw.live_y = ly;
        dw.drawn_lx = lx;
        dw.drawn_ly = ly;
        lv_obj_invalidate(dw.box);
        return;
    }
    static uint32_t last_local;
    if (dw.local_rev != last_local) {
        last_local = dw.local_rev;
        lv_obj_invalidate(dw.box);
    }
}

static void commit_cell(pl_model_t *m, int cell, int send_now, uint32_t ms)
{
    pl_model_wt_set(m, cell, dw.pt[cell]);
    dw.drawn_rev = m->wt_rev;
    dw.local_rev++;
    if (send_now || ms - dw.sent_ms >= SEND_MS) {
        link_wt(cell, dw.pt[cell]);
        dw.sent_ms = ms;
        dw.dirty_cell = -1;
    } else {
        dw.dirty_cell = cell;
    }
}

static void commit_all(pl_model_t *m)
{
    for (int c = 0; c < PL_WT_CELLS; c++) {
        pl_model_wt_set(m, c, dw.pt[c]);
        link_wt(c, dw.pt[c]);
    }
    dw.drawn_rev = m->wt_rev;
    dw.local_rev++;
    dw.dirty_cell = -1;
}

static void apply_xy(pl_model_t *m, int send_now, uint32_t ms)
{
    int c = sel_cell();
    float ang = (float)dw.xy_ang * (float)M_PI * 0.25f;
    pl_wt_from_xy(dw.xy_x, dw.xy_y, dw.xy_n, ang, dw.pt[c]);
    sync_spec_from_cell();
    commit_cell(m, c, send_now, ms);
}

static void handle_bottom_btn(pl_model_t *m, int idx, uint32_t ms)
{
    int c = sel_cell();
    if (dw.mode == MODE_MAP) {
        switch (idx) {
        case 0: // EDIT -> WAVE
            dw.mode = MODE_WAVE;
            dw.local_rev++;
            break;
        case 1: // 3D toggle
            dw.map3d = !dw.map3d;
            dw.local_rev++;
            break;
        case 2: // FILL (билинейный морфинг от 4 углов)
            pl_wt_fill_corners(dw.pt);
            sync_spec_from_cell();
            commit_all(m);
            break;
        case 3: // COPY
            memcpy(dw.clip, dw.pt[c], PL_WT_POINTS);
            dw.has_clip = 1;
            dw.local_rev++;
            break;
        case 4: // PASTE
            if (dw.has_clip) {
                memcpy(dw.pt[c], dw.clip, PL_WT_POINTS);
                sync_spec_from_cell();
                commit_cell(m, c, 1, ms);
            }
            break;
        case 5: // RESET
            pl_wt_init(dw.pt);
            sync_spec_from_cell();
            commit_all(m);
            break;
        }
    } else if (dw.mode == MODE_WAVE) {
        if (idx < 4) {
            pl_wave_preset(dw.pt[c], idx);
        } else if (idx == 4) {
            pl_wave_smooth(dw.pt[c]);
        } else if (idx == 5) {
            pl_wave_clear(dw.pt[c]);
        } else if (idx == 6) {
            pl_wave_normalize(dw.pt[c]);
        }
        sync_spec_from_cell();
        commit_cell(m, c, 1, ms);
    } else if (dw.mode == MODE_SPEC) {
        memset(dw.harms, 0, sizeof dw.harms);
        if (idx == 0) { // FUND
            dw.harms[0] = 255;
        } else if (idx == 1) { // SAW (1/k)
            for (int k = 0; k < PL_WT_HARMS; k++) {
                dw.harms[k] = (uint8_t)(255 / (k + 1));
            }
        } else if (idx == 2) { // ODD (нечётные 1/k)
            for (int k = 0; k < PL_WT_HARMS; k += 2) {
                dw.harms[k] = (uint8_t)(255 / (k + 1));
            }
        } else if (idx == 3) { // RICH (аккорд/форманта)
            dw.harms[0] = 220;
            dw.harms[1] = 160;
            dw.harms[2] = 200;
            dw.harms[4] = 150;
            dw.harms[6] = 120;
            dw.harms[9] = 90;
        } else if (idx == 4) { // CLEAR
            // уже нули
        } else if (idx == 5) { // NORM
            pl_wave_normalize(dw.pt[c]);
            sync_spec_from_cell();
            commit_cell(m, c, 1, ms);
            return;
        }
        pl_wt_from_spec(dw.harms, dw.pt[c]);
        commit_cell(m, c, 1, ms);
    } else if (dw.mode == MODE_XY) {
        if (idx < 3) {
            xy_make_preset(idx);
            apply_xy(m, 1, ms);
        } else if (idx == 3) { // ROT (+45 градусов)
            dw.xy_ang = (dw.xy_ang + 1) & 7;
            apply_xy(m, 1, ms);
        } else if (idx == 4) { // SPREAD: разложить 4 угла петли (0, 45, 90, 135) по ряду X=0..3
            for (int x = 0; x < PL_WT_X; x++) {
                int cell = pl_wt_cell(x, dw.sel_y);
                float a = (float)((dw.xy_ang + x) & 7) * (float)M_PI * 0.25f;
                pl_wt_from_xy(dw.xy_x, dw.xy_y, dw.xy_n, a, dw.pt[cell]);
                pl_model_wt_set(m, cell, dw.pt[cell]);
                link_wt(cell, dw.pt[cell]);
            }
            sync_spec_from_cell();
            dw.drawn_rev = m->wt_rev;
            dw.local_rev++;
            dw.dirty_cell = -1;
        } else if (idx == 5) { // CLEAR
            dw.xy_n = 0;
            pl_wave_clear(dw.pt[c]);
            sync_spec_from_cell();
            commit_cell(m, c, 1, ms);
        }
    }
}

void udw_input(pl_model_t *m, int page, int down, int x, int y, int x0, int y0, int tap, uint32_t ms)
{
    int ly = y - UI_WORK_Y;
    int ly0 = y0 - UI_WORK_Y;

    if (!down) {
        int was_map_drag = (dw.drag_kind == 5);
        if (dw.dirty_cell >= 0) {
            link_wt(dw.dirty_cell, dw.pt[dw.dirty_cell]);
            dw.dirty_cell = -1;
        }
        if (dw.xy_dirty) {
            flush_live_xy();
        }
        if (was_map_drag) {
            sync_spec_from_cell();
        }
        if (dw.drag_kind == 3 && dw.xy_n >= 2) {
            apply_xy(m, 1, ms);
        }
        dw.drag_kind = 0;
        dw.last_i = -1;

        if (!tap || ly0 < 0 || ly0 >= UI_WORK_H) {
            return;
        }
        // Верхняя полоса: выбор плоскости или сдвиг ячейки (< / >).
        if (ly0 >= TOP_Y && ly0 < TOP_Y + TOP_H) {
            for (int i = 0; i < MODE_COUNT; i++) {
                int mx = MODE_X0 + i * (MODE_W + MODE_GAP);
                if (x0 >= mx && x0 < mx + MODE_W) {
                    dw.mode = i;
                    if (i == MODE_SPEC) {
                        sync_spec_from_cell();
                    }
                    dw.local_rev++;
                    return;
                }
            }
            if (x0 >= CELL_X && x0 < CELL_X + CELL_W) {
                int c = sel_cell();
                c = (c + (x0 < CELL_X + CELL_W / 2 ? PL_WT_CELLS - 1 : 1)) % PL_WT_CELLS;
                dw.sel_x = c % PL_WT_X;
                dw.sel_y = c / PL_WT_X;
                sync_spec_from_cell();
                dw.local_rev++;
                return;
            }
        }
        // Нижняя полоса кнопок.
        if (ly0 >= BOT_Y && ly0 < BOT_Y + BOT_H && x0 >= BOT_X0 && x0 < BOT_X0 + BOT_W) {
            int n = dw.mode == MODE_WAVE ? 7 : 6;
            int bw = (BOT_W - (n - 1) * BOT_GAP) / n;
            int idx = (x0 - BOT_X0) / (bw + BOT_GAP);
            if (idx >= 0 && idx < n) {
                handle_bottom_btn(m, idx, ms);
            }
            return;
        }
        // Тап по ячейке в MAP (2D): выбрать её и поставить туда WAVE X/Y; повторный тап по активной - в WAVE.
        if (!was_map_drag && dw.mode == MODE_MAP && !dw.map3d && ly0 >= CVS_Y && ly0 < CVS_Y + CVS_H && x0 >= CVS_X &&
            x0 < CVS_X + CVS_W) {
            int cx = (x0 - MAP_GX0) / (MAP_CW + MAP_GAP);
            int cy = (ly0 - MAP_GY0) / (MAP_CH + MAP_GAP);
            cx = cx < 0 ? 0 : cx >= PL_WT_X ? PL_WT_X - 1 : cx;
            cy = cy < 0 ? 0 : cy >= PL_WT_Y ? PL_WT_Y - 1 : cy;
            int wx = map_cell_knob(cx, PL_WT_X);
            int wy = map_cell_knob(cy, PL_WT_Y);
            int at_cell = abs(dw.live_x - wx) <= 2 && abs(dw.live_y - wy) <= 2;
            if (cx == dw.sel_x && cy == dw.sel_y && at_cell) {
                dw.mode = MODE_WAVE;
            } else {
                dw.sel_x = cx;
                dw.sel_y = cy;
                sync_spec_from_cell();
                set_live_xy(m, page, wx, wy, 1, ms);
            }
            dw.local_rev++;
        }
        return;
    }

    // Ведение пальцем внутри основной канвы.
    if (ly0 < CVS_Y || ly0 >= CVS_Y + CVS_H || x0 < CVS_X || x0 >= CVS_X + CVS_W) {
        return;
    }

    if (dw.mode == MODE_MAP && !dw.map3d) {
        if (dw.drag_kind != 5) {
            if (abs(x - x0) + abs(y - y0) < 8) {
                return;
            }
            dw.drag_kind = 5;
            dw.xy_sent_x = dw.xy_sent_y = -1;
        }
        int wx = map_pos_knob(x, MAP_GX0 + MAP_CW / 2, MAP_SPAN_X);
        int wy = map_pos_knob(ly, MAP_GY0 + MAP_CH / 2, MAP_SPAN_Y);
        dw.sel_x = (wx * (PL_WT_X - 1) + 63) / 127;
        dw.sel_y = (wy * (PL_WT_Y - 1) + 63) / 127;
        set_live_xy(m, page, wx, wy, 0, ms);
        return;
    }

    if (dw.mode == MODE_MAP && dw.map3d) {
        if (dw.drag_kind != 4) {
            dw.drag_kind = 4;
            dw.drag_x = x;
            dw.drag_y = y;
            return;
        }
        int dx = x - dw.drag_x;
        int dy = y - dw.drag_y;
        if (abs(dx) + abs(dy) >= 2) {
            dw.yaw += (float)dx * 0.012f;
            dw.pitch += (float)dy * 0.010f;
            if (dw.pitch < 0.10f) {
                dw.pitch = 0.10f;
            } else if (dw.pitch > 1.35f) {
                dw.pitch = 1.35f;
            }
            dw.drag_x = x;
            dw.drag_y = y;
            dw.local_rev++;
        }
        return;
    }

    if (dw.mode == MODE_WAVE) {
        dw.drag_kind = 1;
        int wx0 = CVS_X + 6, ww = CVS_W - 12;
        int wy0 = CVS_Y + 6, wh = CVS_H - 12;
        int idx = (x - wx0) * (PL_WT_POINTS - 1) / ww;
        int val = 255 - (ly - wy0) * 255 / wh;
        idx = idx < 0 ? 0 : idx >= PL_WT_POINTS ? PL_WT_POINTS - 1 : idx;
        val = val < 0 ? 0 : val > 255 ? 255 : val;
        int c = sel_cell();
        if (dw.last_i < 0) {
            dw.pt[c][idx] = (uint8_t)val;
        } else {
            int i0 = dw.last_i, v0 = dw.last_v;
            int step = i0 < idx ? 1 : -1;
            int span = abs(idx - i0);
            for (int k = 0; k <= span; k++) {
                int ii = i0 + k * step;
                int vv = span ? v0 + (val - v0) * k / span : val;
                dw.pt[c][ii] = (uint8_t)vv;
            }
        }
        dw.last_i = idx;
        dw.last_v = val;
        commit_cell(m, c, 0, ms);
        return;
    }

    if (dw.mode == MODE_SPEC) {
        dw.drag_kind = 2;
        int sx0 = CVS_X + 10, sw = CVS_W - 20;
        int sy0 = CVS_Y + 10, sh = CVS_H - 34;
        int h = (x - sx0) * PL_WT_HARMS / sw;
        int val = 255 - (ly - sy0) * 255 / sh;
        h = h < 0 ? 0 : h >= PL_WT_HARMS ? PL_WT_HARMS - 1 : h;
        val = val < 0 ? 0 : val > 255 ? 255 : val;
        if (dw.harms[h] != (uint8_t)val) {
            dw.harms[h] = (uint8_t)val;
            int c = sel_cell();
            pl_wt_from_spec(dw.harms, dw.pt[c]);
            commit_cell(m, c, 0, ms);
        }
        return;
    }

    if (dw.mode == MODE_XY) {
        if (x0 < XY_PAD_X || x0 >= XY_PAD_X + XY_PAD_S || ly0 < XY_PAD_Y || ly0 >= XY_PAD_Y + XY_PAD_S) {
            return;
        }
        int rad = XY_PAD_S / 2 - 10;
        int nx = (x - (XY_PAD_X + XY_PAD_S / 2)) * 100 / rad;
        int ny = ((XY_PAD_Y + XY_PAD_S / 2) - ly) * 100 / rad;
        nx = nx < -100 ? -100 : nx > 100 ? 100 : nx;
        ny = ny < -100 ? -100 : ny > 100 ? 100 : ny;
        if (dw.drag_kind != 3) {
            dw.drag_kind = 3;
            dw.xy_n = 0;
        }
        if (dw.xy_n == 0 ||
            abs(nx - dw.xy_x[dw.xy_n - 1]) + abs(ny - dw.xy_y[dw.xy_n - 1]) >= 4) {
            if (dw.xy_n < XY_MAX_PTS) {
                dw.xy_x[dw.xy_n] = (int16_t)nx;
                dw.xy_y[dw.xy_n] = (int16_t)ny;
                dw.xy_n++;
                if (dw.xy_n >= 4) {
                    apply_xy(m, 0, ms);
                } else {
                    dw.local_rev++;
                }
            }
        }
    }
}
