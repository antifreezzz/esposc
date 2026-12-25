#include "pl_sys_ui.h"

#define BL_X0 28
#define BL_X1 452
#define BL_MIN 40
#define BL_MAX 255

typedef struct {
    short x, y, w, h;
    short interactive;
} sys_rect_t;

static const sys_rect_t RECTS[10] = {
    [PL_SYS_INFO_CARD] = {16, 54, 448, 98, 0},
    [PL_SYS_BL] = {16, 166, 448, 64, 1},
    [PL_SYS_WIFI_AUTO] = {16, 244, 218, 54, 1},
    [PL_SYS_WIFI_AP] = {246, 244, 218, 54, 1},
    [PL_SYS_WIFI_NET] = {16, 306, 312, 50, 0},
    [PL_SYS_WIFI_FORGET] = {338, 306, 126, 50, 1},
    [PL_SYS_OTA_ENTER] = {16, 420, 220, 48, 1},
    [PL_SYS_SEQ_E3] = {16, 363, 220, 50, 1},
    [PL_SYS_CONSOLE] = {244, 363, 220, 50, 1},
    [PL_SYS_AGENT] = {244, 420, 220, 48, 1},
};

int pl_sys_ui_rect(int item, int *x, int *y, int *w, int *h)
{
    if (item < 0 || item >= (int)(sizeof RECTS / sizeof RECTS[0])) {
        return 0;
    }
    *x = RECTS[item].x;
    *y = RECTS[item].y;
    *w = RECTS[item].w;
    *h = RECTS[item].h;
    return 1;
}

int pl_sys_ui_at(int x, int y)
{
    for (int i = 0; i < (int)(sizeof RECTS / sizeof RECTS[0]); i++) {
        if (!RECTS[i].interactive) {
            continue;
        }
        const sys_rect_t *r = &RECTS[i];
        if (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) {
            return i;
        }
    }
    return PL_SYS_NONE;
}

int pl_sys_bl_from_x(int x)
{
    if (x <= BL_X0) {
        return BL_MIN;
    }
    if (x >= BL_X1) {
        return BL_MAX;
    }
    int span = BL_X1 - BL_X0;
    return BL_MIN + ((x - BL_X0) * (BL_MAX - BL_MIN) + span / 2) / span;
}

int pl_sys_bl_pct(int duty)
{
    if (duty <= BL_MIN) {
        return 15;
    }
    if (duty >= BL_MAX) {
        return 100;
    }
    int span = BL_MAX - BL_MIN;
    return 15 + ((duty - BL_MIN) * 85 + span / 2) / span;
}
