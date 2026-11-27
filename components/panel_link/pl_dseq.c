#include "pl_dseq.h"

#include <string.h>

static void set_rect(int *x, int *y, int *w, int *h, int rx, int ry, int rw, int rh)
{
    *x = rx;
    *y = ry;
    *w = rw;
    *h = rh;
}

int pl_dseq_rect(int view, int id, int idx, int row, int *x, int *y, int *w, int *h)
{
    switch (id) {
    case PL_DST_RUN:
        set_rect(x, y, w, h, 8, 8, 64, 28);
        return 1;
    case PL_DST_VIEW:
        set_rect(x, y, w, h, 80, 8, 88, 28);
        return 1;
    case PL_DST_SETTINGS:
        set_rect(x, y, w, h, 176, 8, 92, 28);
        return 1;
    case PL_DST_VAR:
        set_rect(x, y, w, h, 276, 8, 64, 28);
        return 1;
    case PL_DST_BRUSH:
        if (idx < 0 || idx >= PL_DSEQ_BRUSHES) {
            return 0;
        }
        set_rect(x, y, w, h, 8 + idx * 84, 44, 80, 28);
        return 1;
    case PL_DST_PAT:
        if (idx < 0 || idx >= PL_DSEQ_PATS) {
            return 0;
        }
        set_rect(x, y, w, h, 8 + idx * 46, 80, 42, 28);
        return 1;
    case PL_DST_PAGE:
        if (view != PL_DSEQ_PATTERN || idx < 0 || idx >= 2) {
            return 0;
        }
        set_rect(x, y, w, h, 8 + idx * 44, 116, 40, 24);
        return 1;
    case PL_DST_BAR:
        if (view != PL_DSEQ_PATTERN || idx < 0 || idx >= 4) {
            return 0;
        }
        set_rect(x, y, w, h, 100 + idx * 46, 116, 42, 24);
        return 1;
    case PL_DST_CELL:
        if (view == PL_DSEQ_PATTERN) {
            if (idx < 0 || idx >= 16 || row < 0 || row >= PL_DSEQ_DRUMS) {
                return 0;
            }
            set_rect(x, y, w, h, 8 + idx * 44, 160 + row * PL_DSEQ_ROW_H, 40, 30);
            return 1;
        }
        if (view == PL_DSEQ_SONG) {
            if (idx < 0 || idx >= PL_DSEQ_CELLS || row < 0 || row >= PL_DSEQ_ROWS) {
                return 0;
            }
            set_rect(x, y, w, h, 8 + idx * 44, 120 + row * 40, 40, 36);
            return 1;
        }
        return 0;
    case PL_DST_REP:
        if (view != PL_DSEQ_SONG || row < 0 || row >= PL_DSEQ_ROWS) {
            return 0;
        }
        set_rect(x, y, w, h, 760, 120 + row * 40, 32, 36);
        return 1;
    default:
        return 0;
    }
}

static int inside(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

// Номер элемента под точкой или 0; arg - idx, out_row - строка (у CELL и REP).
static int probe(int view, int id, int idx, int row, int px, int py, int *arg, int *out_row)
{
    int x, y, w, h;
    if (!pl_dseq_rect(view, id, idx, row, &x, &y, &w, &h) || !inside(px, py, x, y, w, h)) {
        return 0;
    }
    *arg = idx;
    *out_row = (id == PL_DST_CELL || id == PL_DST_REP) ? row : -1;
    return id;
}

int pl_dseq_at(int view, int px, int py, int *arg, int *row)
{
    int a = 0, r = -1, id;
    if (view == PL_DSEQ_PATTERN) {
        for (int step = 0; step < 16; step++)
            for (int drum = 0; drum < PL_DSEQ_DRUMS; drum++)
                if ((id = probe(view, PL_DST_CELL, step, drum, px, py, &a, &r))) goto found;
        for (int i = 0; i < 4; i++)
            if ((id = probe(view, PL_DST_BAR, i, -1, px, py, &a, &r))) goto found;
        for (int i = 0; i < 2; i++)
            if ((id = probe(view, PL_DST_PAGE, i, -1, px, py, &a, &r))) goto found;
    } else {
        for (int c = 0; c < PL_DSEQ_CELLS; c++)
            for (int rr = 0; rr < PL_DSEQ_ROWS; rr++)
                if ((id = probe(view, PL_DST_CELL, c, rr, px, py, &a, &r))) goto found;
        for (int rr = 0; rr < PL_DSEQ_ROWS; rr++)
            if ((id = probe(view, PL_DST_REP, rr, rr, px, py, &a, &r))) goto found;
    }
    for (int i = 0; i < PL_DSEQ_PATS; i++)
        if ((id = probe(view, PL_DST_PAT, i, -1, px, py, &a, &r))) goto found;
    for (int i = 0; i < PL_DSEQ_BRUSHES; i++)
        if ((id = probe(view, PL_DST_BRUSH, i, -1, px, py, &a, &r))) goto found;
    if ((id = probe(view, PL_DST_VAR, 0, -1, px, py, &a, &r))) goto found;
    if ((id = probe(view, PL_DST_SETTINGS, 0, -1, px, py, &a, &r))) goto found;
    if ((id = probe(view, PL_DST_VIEW, 0, -1, px, py, &a, &r))) goto found;
    if ((id = probe(view, PL_DST_RUN, 0, -1, px, py, &a, &r))) goto found;
    if (arg) {
        *arg = 0;
    }
    if (row) {
        *row = -1;
    }
    return PL_DST_NONE;
found:
    if (arg) {
        *arg = a;
    }
    if (row) {
        *row = r;
    }
    return id;
}

int pl_dseq_bar_lv(int y)
{
    if (y < 0) {
        return PL_DSEQ_OFF;
    }
    int lv = y / (PL_DSEQ_TIER_H / 4);
    return lv > PL_DSEQ_ACCENT ? PL_DSEQ_ACCENT : lv;
}

void pl_dseq_drag_begin(pl_dseq_drag_t *d, int brush, int sub)
{
    memset(d, 0, sizeof *d);
    d->brush = brush;
    d->sub = sub & 7;
    d->last_step = -1;
}

static int step_at(int x)
{
    int s = x / PL_DSEQ_STEP_W;
    return s < 0 ? 0 : s > 15 ? 15 : s;
}

int pl_dseq_drag(pl_dseq_drag_t *d, uint8_t steps[16], int x, int y, int moved)
{
    int step = step_at(x);
    if (d->brush == PL_DSEQ_BRUSH_ROLL) {
        if (d->started && d->last_step == step) {
            return 0;
        }
        d->started = 1;
        d->last_step = step;
        d->painted = 1;
        uint8_t old = steps[step];
        if ((old & 3) == 0) {
            return 0;
        }
        int roll = (pl_dseq_step_roll(old) + 1) % 3;
        steps[step] = pl_dseq_make_step(old & 3, d->sub, roll);
        return 1;
    }
    if (!moved && !d->painted) {
        d->started = 1;
        d->last_step = step;
        d->painted = 1;
        d->before = steps[step];
        if (steps[step] & 3) {
            steps[step] = 0;
        } else {
            steps[step] = pl_dseq_make_step(PL_DSEQ_HIT, d->sub, pl_dseq_step_roll(steps[step]));
        }
        return 1;
    }
    int lv = pl_dseq_bar_lv(y);
    uint8_t old = steps[step];
    uint8_t nv = 0;
    if (lv > 0) {
        int roll = (old & 3) ? pl_dseq_step_roll(old) : 0;
        nv = pl_dseq_make_step(lv, d->sub, roll);
    }
    d->started = 1;
    d->painted = 1;
    d->last_step = step;
    if (steps[step] == nv) {
        return 0;
    }
    steps[step] = nv;
    return 1;
}

static int part_lv(uint16_t state, int part)
{
    if (!((state >> part) & 1)) {
        return PL_DSEQ_OFF;
    }
    if ((state >> (3 + part)) & 1) {
        return PL_DSEQ_ACCENT;
    }
    if ((state >> (6 + part)) & 1) {
        return PL_DSEQ_GHOST;
    }
    return PL_DSEQ_HIT;
}

static void clear_drum(pl_dseq_dump_t *d, int pat, int drum)
{
    memset(d->pat[pat][drum], 0, PL_DSEQ_STEPS);
}

void pl_dseq_stamp_grids(pl_dseq_dump_t *d, int pat, const uint8_t grids_raw[16], const pl_grids_pat_t *user)
{
    if (!d || pat < 0 || pat >= PL_DSEQ_PATS) {
        return;
    }
    int src = grids_raw[13];
    uint8_t x = pl_grids_u8(grids_raw[2]);
    uint8_t y = pl_grids_u8(grids_raw[3]);
    const uint8_t dens[3] = {pl_grids_u8(grids_raw[4]), pl_grids_u8(grids_raw[5]), pl_grids_u8(grids_raw[6])};
    const uint8_t zero[3] = {0, 0, 0};
    int hat_mode = grids_raw[8];
    int time = grids_raw[9];
    int swing = grids_raw[14] & 3;
    int grid = pl_grids_src_grid(src, user);

    clear_drum(d, pat, 0); // бочка
    clear_drum(d, pat, 1); // малый
    clear_drum(d, pat, 3); // хэты
    clear_drum(d, pat, 4); // тарелки

    int len = grid == PL_GRIDS_12T ? 24 : PL_DSEQ_STEPS;
    if (src >= PL_GRIDS_SRC_USER && user && src - PL_GRIDS_SRC_USER < PL_GRIDS_USER) {
        int ul = user[src - PL_GRIDS_SRC_USER].len;
        if (ul > 0) {
            len = ul < 1 ? 1 : ul > PL_DSEQ_STEPS ? PL_DSEQ_STEPS : ul;
        }
    }
    d->len[pat] = (uint8_t)len;
    d->div[pat] = grid == PL_GRIDS_12T ? PL_DSEQ_DIV_8T : PL_DSEQ_DIV_16;
    d->swing[pat] = grid == PL_GRIDS_12T ? 0 : (uint8_t)swing;

    for (int s = 0; s < len; s++) {
        int g = grid == PL_GRIDS_12T ? (s / 12) * 16 + s % 12 : s;
        uint16_t state = pl_grids_src_step(src, user, x, y, dens, zero, g);
        int kick = part_lv(state, 0);
        int snare = part_lv(state, 1);
        int hat = part_lv(state, 2);
        if (kick != PL_DSEQ_OFF) {
            d->pat[pat][0][s] = pl_dseq_make_step(kick, 0, 0);
        }
        if (snare != PL_DSEQ_OFF) {
            d->pat[pat][1][s] = pl_dseq_make_step(snare, 0, 0);
        }
        if (hat != PL_DSEQ_OFF) {
            int sub = PL_DSEQ_HAT_SUB_CLOSED;
            if (time == PL_DSEQ_TIME_RIDE && (s % 16 == 4 || s % 16 == 12) && hat == PL_DSEQ_GHOST) {
                sub = PL_DSEQ_HAT_SUB_PEDAL; // педаль на слабых 2 и 4
            } else if (hat_mode == PL_DSEQ_HAT_OPEN) {
                sub = PL_DSEQ_HAT_SUB_OPEN;
            } else if (hat_mode == PL_DSEQ_HAT_MIX && hat == PL_DSEQ_ACCENT) {
                sub = PL_DSEQ_HAT_SUB_OPEN;
            }
            d->pat[pat][3][s] = pl_dseq_make_step(hat, sub, 0);
            if (time == PL_DSEQ_TIME_RIDE) {
                int csub = hat == PL_DSEQ_ACCENT ? PL_DSEQ_CYM_SUB_BELL : PL_DSEQ_CYM_SUB_RIDE;
                d->pat[pat][4][s] = pl_dseq_make_step(hat, csub, 0);
            }
        }
    }
}
