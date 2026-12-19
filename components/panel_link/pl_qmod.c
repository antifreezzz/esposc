#include "pl_qmod.h"

#include "pl_mix.h"
#include "pl_mod.h"
#include "pl_view.h"

#define QX 8
#define QW 464

typedef struct {
    short id;
    short count;
    short x, y, w, h, dx;
} qrow_t;

// Базовая раскладка для ENV и FREE LFO (используется и для урезанного SYNC LFO без RATE).
static const qrow_t ROWS[] = {
    {PL_QM_MOD, 4, QX, 56, 110, 48, 118},
    {PL_QM_DEPTH, 1, QX, 116, 352, 56, 0},
    {PL_QM_UNLINK, 1, 368, 116, 104, 56, 0},
    {PL_QM_SHAPE, 8, QX, 184, 110, 50, 118},
    {PL_QM_QUICK, PL_QMOD_QUICK_N, QX, 304, 72, 50, 78},
    {PL_QM_PAR1, 1, QX, 368, QW, 48, 0},
    {PL_QM_PAR2, 1, QX, 424, QW, 48, 0},
};

int pl_qmod_resolve(const pl_model_t *m, int view_page, int enc, int *tpage, int *tenc)
{
    if (!m || enc < 1 || enc >= PL_KNOBS) {
        return 0;
    }
    if (view_page >= 0 && view_page < PL_PAGES) {
        if (pl_mod_can_target(m, view_page, enc)) {
            *tpage = view_page;
            *tenc = enc;
            return 1;
        }
        return 0;
    }
    if (pl_mix_is(view_page)) {
        int tp = -1, te = -1;
        if (pl_view_mix(m, view_page, enc, &tp, &te) && pl_mod_can_target(m, tp, te)) {
            *tpage = tp;
            *tenc = te;
            return 1;
        }
        return 0;
    }
    if (view_page >= PL_USER_FIRST && view_page < PL_USER_FIRST + PL_USER_PAGES) {
        int up = view_page - PL_USER_FIRST, te = -1;
        if (!pl_view_is_alias(m, up, enc)) {
            return 0;
        }
        int tp = pl_view_target(m, view_page, enc, 0, &te);
        if (tp >= 0 && pl_mod_can_target(m, tp, te)) {
            *tpage = tp;
            *tenc = te;
            return 1;
        }
    }
    return 0;
}

int pl_qmod_find(const pl_model_t *m, int mod, int tpage, int tenc, int *free_idx)
{
    int first_free = -1;
    if (m && mod >= 0 && mod < PL_MOD_PAGES) {
        for (int i = 0; i < PL_MOD_TARGETS; i++) {
            if (m->mod_t[mod][i].page == tpage && m->mod_t[mod][i].enc == tenc) {
                if (free_idx) {
                    *free_idx = first_free;
                }
                return i;
            }
            if (first_free < 0 && m->mod_t[mod][i].page == PL_NONE) {
                first_free = i;
            }
        }
    }
    if (free_idx) {
        *free_idx = first_free;
    }
    return -1;
}

int pl_qmod_default_mod(const pl_model_t *m, int tpage, int tenc)
{
    if (!m) {
        return 0;
    }
    for (int k = 0; k < PL_MOD_PAGES; k++) {
        if ((m->mod_have >> k & 1) && pl_qmod_find(m, k, tpage, tenc, NULL) >= 0) {
            return k;
        }
    }
    for (int k = 0; k < PL_MOD_PAGES; k++) {
        int free_idx = -1;
        if ((m->mod_have >> k & 1) && pl_qmod_find(m, k, tpage, tenc, &free_idx) < 0 && free_idx >= 0) {
            return k;
        }
    }
    return 0;
}

int pl_qmod_set_depth(pl_model_t *m, int mod, int tpage, int tenc, int depth, pl_mod_edit_t *ed_out, int *has_ed,
                      int *depth_enc)
{
    if (!m || mod < 0 || mod >= PL_MOD_PAGES || !(m->mod_have >> mod & 1) || depth < 0 || depth > 127) {
        return 0;
    }
    int free_idx = -1;
    int idx = pl_qmod_find(m, mod, tpage, tenc, &free_idx);
    if (idx >= 0) {
        if (has_ed) {
            *has_ed = 0;
        }
        m->mod_knob[mod][9 + idx] = (uint8_t)depth;
        if (depth_enc) {
            *depth_enc = 9 + idx;
        }
        return 1;
    }
    if (free_idx < 0 || !ed_out || !pl_mod_edit(m, mod, free_idx, tpage, tenc, ed_out)) {
        return 0;
    }
    if (has_ed) {
        *has_ed = 1;
    }
    m->mod_knob[mod][9 + free_idx] = (uint8_t)depth;
    if (depth_enc) {
        *depth_enc = 9 + free_idx;
    }
    return 1;
}

int pl_qmod_unlink(pl_model_t *m, int mod, int tpage, int tenc, pl_mod_edit_t *ed_out)
{
    if (!m || !ed_out) {
        return 0;
    }
    int idx = pl_qmod_find(m, mod, tpage, tenc, NULL);
    if (idx < 0 || !pl_mod_edit(m, mod, idx, PL_NONE, 0, ed_out)) {
        return 0;
    }
    m->mod_knob[mod][9 + idx] = 64;
    return 1;
}

int pl_qmod_trig_val(int tpage, int i)
{
    if (i < 0 || i >= PL_QMOD_QUICK_N) {
        return 0;
    }
    if (i == 0) {
        if (tpage == PL_PAGE_SYNTH1) {
            return 1; // V1 NOTE
        }
        if (tpage == PL_PAGE_SYNTH1 + 1) {
            return 2; // V2 NOTE
        }
        if (tpage == PL_PAGE_LAYER1) {
            return 3; // V3 NOTE
        }
        if (tpage == PL_PAGE_LAYER1 + 1) {
            return 4; // V4 NOTE
        }
        return 7; // KICK
    }
    static const uint8_t VAL[PL_QMOD_QUICK_N] = {7, 7, 8, 15, 12, 13}; // _, KICK, SNARE, STEP, BEAT, BAR
    return VAL[i];
}

int pl_qmod_sync_val(int i)
{
    static const uint8_t VAL[PL_QMOD_QUICK_N] = {0, 1, 2, 3, 5, 7}; // FREE, 1/16, 1/8, 1/4, 1 BAR, 4 BARS
    return i >= 0 && i < PL_QMOD_QUICK_N ? VAL[i] : 0;
}

int pl_qmod_rect(int id, int i, int shape, int sync, int *x, int *y, int *w, int *h)
{
    if (shape != PL_MOD_SHAPE_ENV && sync > 0 && id == PL_QM_PAR1) {
        return 0; // синхронизированному LFO ручка RATE не нужна
    }
    for (unsigned r = 0; r < sizeof ROWS / sizeof ROWS[0]; r++) {
        if (ROWS[r].id != id || i < 0 || i >= ROWS[r].count) {
            continue;
        }
        if (id == PL_QM_SHAPE) {
            *x = ROWS[r].x + (i % 4) * ROWS[r].dx;
            *y = ROWS[r].y + (i / 4) * 58;
            *w = ROWS[r].w;
            *h = ROWS[r].h;
            return 1;
        }
        *x = ROWS[r].x + i * ROWS[r].dx;
        *y = (id == PL_QM_PAR2 && shape != PL_MOD_SHAPE_ENV && sync > 0) ? 390 : ROWS[r].y;
        *w = ROWS[r].w;
        *h = ROWS[r].h;
        return 1;
    }
    return 0;
}

int pl_qmod_at(int x, int y, int shape, int sync, int *idx)
{
    for (int id = 1; id < PL_QM_IDS; id++) {
        int max_i = id == PL_QM_MOD ? PL_MOD_PAGES : id == PL_QM_SHAPE ? 8 : id == PL_QM_QUICK ? PL_QMOD_QUICK_N : 1;
        for (int i = 0; i < max_i; i++) {
            int rx, ry, rw, rh;
            if (pl_qmod_rect(id, i, shape, sync, &rx, &ry, &rw, &rh) &&
                x >= rx && x < rx + rw && y >= ry && y < ry + rh) {
                if (idx) {
                    *idx = i;
                }
                return id;
            }
        }
    }
    return PL_QM_NONE;
}

int pl_qmod_bar_val(int id, int shape, int sync, int x)
{
    int rx, ry, rw, rh;
    if (!pl_qmod_rect(id, 0, shape, sync, &rx, &ry, &rw, &rh) || rw <= 1) {
        return 0;
    }
    int v = (x - rx) * 127 / (rw - 1);
    return v < 0 ? 0 : v > 127 ? 127 : v;
}
