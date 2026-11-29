#include "pl_preset_ui.h"

#include <stddef.h>

#define SCR_W 480
#define SCR_H 480
#define DLG_TOP 40 // под шапкой оверлея
#define DLG_W 380
#define DLG_H 210
#define BTN_H 54
#define BTN_MARGIN 18
#define BTN_GAP 10
#define BTN_TWO_W 150
#define BTN_TWO_GAP 16

int pl_preset_hold(int ev, uint32_t held_ms)
{
    return ev != PL_PRESS_END && held_ms >= PL_PRESET_HOLD_MS;
}

int pl_proj_tile_action(int hold, int used, int is_current, int dirty)
{
    if (hold) {
        // Запись: текущий или пустой слот - сразу, занятый чужой - с подтверждением.
        return used && !is_current ? PL_PROJ_ACT_ASK_OVERWRITE : PL_PROJ_ACT_SAVE;
    }
    if (!used || is_current) {
        return PL_PROJ_ACT_NONE;
    }
    // Загрузка чужого слота: сначала предложить сохранить текущий, если в нём есть правки.
    return dirty ? PL_PROJ_ACT_ASK_SAVE_FIRST : PL_PROJ_ACT_ASK_LOAD;
}

static const char *const BTN_LOAD[] = {"LOAD", "CANCEL"};
static const char *const BTN_OVERWRITE[] = {"OVERWRITE", "CANCEL"};
static const char *const BTN_SAVE_FIRST[] = {"SAVE", "DISCARD", "CANCEL"};

static const int ANS_LOAD[] = {PL_PROJ_ANS_LOAD, PL_PROJ_ANS_CANCEL};
static const int ANS_OVERWRITE[] = {PL_PROJ_ANS_OVERWRITE, PL_PROJ_ANS_CANCEL};
static const int ANS_SAVE_FIRST[] = {PL_PROJ_ANS_SAVE, PL_PROJ_ANS_DISCARD, PL_PROJ_ANS_CANCEL};

int pl_proj_dlg_count(int dlg)
{
    if (dlg == PL_PROJ_DLG_LOAD || dlg == PL_PROJ_DLG_OVERWRITE) {
        return 2;
    }
    return dlg == PL_PROJ_DLG_SAVE_FIRST ? 3 : 0;
}

const char *pl_proj_dlg_btn(int dlg, int i)
{
    if (i < 0 || i >= pl_proj_dlg_count(dlg)) {
        return "";
    }
    if (dlg == PL_PROJ_DLG_LOAD) {
        return BTN_LOAD[i];
    }
    return dlg == PL_PROJ_DLG_OVERWRITE ? BTN_OVERWRITE[i] : BTN_SAVE_FIRST[i];
}

int pl_proj_dlg_ans(int dlg, int i)
{
    if (i < 0 || i >= pl_proj_dlg_count(dlg)) {
        return PL_PROJ_ANS_NONE;
    }
    if (dlg == PL_PROJ_DLG_LOAD) {
        return ANS_LOAD[i];
    }
    return dlg == PL_PROJ_DLG_OVERWRITE ? ANS_OVERWRITE[i] : ANS_SAVE_FIRST[i];
}

void pl_proj_dlg_rect(int *x, int *y, int *w, int *h)
{
    if (!x || !y || !w || !h) {
        return;
    }
    *w = DLG_W;
    *h = DLG_H;
    *x = (SCR_W - DLG_W) / 2;
    *y = DLG_TOP + (SCR_H - DLG_TOP - DLG_H) / 2;
}

void pl_proj_dlg_btn_rect(int dlg, int i, int *x, int *y, int *w, int *h)
{
    if (!x || !y || !w || !h) {
        return;
    }
    int n = pl_proj_dlg_count(dlg);
    *x = *y = 0;
    *w = *h = 0;
    if (i < 0 || i >= n) {
        return;
    }
    int cx, cy, cw, ch;
    pl_proj_dlg_rect(&cx, &cy, &cw, &ch);
    int bw, gap, x0;
    if (n >= 3) {
        bw = (cw - 2 * BTN_MARGIN - (n - 1) * BTN_GAP) / n;
        gap = BTN_GAP;
        x0 = cx + BTN_MARGIN;
    } else {
        bw = BTN_TWO_W;
        gap = BTN_TWO_GAP;
        x0 = cx + (cw - (n * bw + (n - 1) * gap)) / 2;
    }
    *x = x0 + i * (bw + gap);
    *y = cy + ch - BTN_MARGIN - BTN_H;
    *w = bw;
    *h = BTN_H;
}

int pl_proj_dlg_at(int dlg, int x, int y)
{
    int n = pl_proj_dlg_count(dlg);
    if (n <= 0) {
        return -1;
    }
    int cx, cy, cw, ch;
    pl_proj_dlg_rect(&cx, &cy, &cw, &ch);
    if (x < cx || y < cy || x >= cx + cw || y >= cy + ch) {
        return -1;
    }
    for (int i = 0; i < n; i++) {
        int bx, by, bw, bh;
        pl_proj_dlg_btn_rect(dlg, i, &bx, &by, &bw, &bh);
        if (x >= bx && y >= by && x < bx + bw && y < by + bh) {
            return i;
        }
    }
    return -2;
}
