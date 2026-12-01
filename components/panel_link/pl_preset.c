#include "pl_preset.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "pl_labels.h"
#include "pl_ota.h"
#include "pl_pick.h"
#include "pl_wave.h"
#include "pl_wt.h"

static const uint8_t PT_MAGIC[4] = {'P', 'T', '1', 1};
static const uint8_t PJ_MAGIC[4] = {'P', 'J', '1', 4};
static const uint8_t PJ_MAGIC_V3[4] = {'P', 'J', '1', 3};
static const uint8_t PJ_MAGIC_V2[4] = {'P', 'J', '1', 2};
static const uint8_t PJ_MAGIC_V1[4] = {'P', 'J', '1', 1};
static const uint8_t LAYER_OFF_OLD = 26; // до типа DRAW «выкл» слоя был 26, теперь 27 (PL_LAYER_OFF)
static const uint8_t KT_MAGIC[4] = {'K', 'T', '1', 1};

// Старые проекты писали «выкл» слоя как 26: без перевода слой включился бы типом DRAW.
static void layer_off_fix(uint8_t raw[PL_PAGES][PL_KNOBS])
{
    for (int k = 0; k < 2; k++) {
        uint8_t *t = &raw[PL_PAGE_LAYER1 + k][1];
        if (*t == LAYER_OFF_OLD) {
            *t = PL_LAYER_OFF;
        }
    }
}

// Прежний проект без секвенсера ударки: те же поля до crc32 подряд.
typedef struct {
    uint8_t magic[4];
    uint8_t used;
    uint8_t bpm;
    uint8_t layer_route[2];
    uint8_t raw[PL_PAGES][PL_KNOBS];
    uint8_t reverb[PL_REVERB_KNOBS];
    uint8_t pitch[PL_PITCH_KNOBS];
    pl_target_t user0_t[PL_KNOBS][PL_TARGETS];
    uint8_t user0_val[PL_KNOBS];
    uint8_t mod_knob[PL_MOD_PAGES][PL_KNOBS];
    pl_mod_target_t mod_t[PL_MOD_PAGES][PL_MOD_TARGETS];
    pl_grids_pat_t gpat[PL_GRIDS_USER];
    pl_seq_dump_t seq[PL_SEQ_SYNTHS];
    pl_proj_lock_t seq_locks[PL_SEQ_SYNTHS][PL_SEQ_PATS][64];
    uint8_t seq_nlocks[PL_SEQ_SYNTHS][PL_SEQ_PATS];
    uint8_t scene_used;
    uint8_t scene_knob[PL_SCENES][PL_PAGES][PL_KNOBS - 1];
    uint8_t scene_user0[PL_SCENES][PL_KNOBS - 1];
    uint32_t crc32;
} pl_proj_blob_v1_t;

// Прежний проект с секвенсером ударки, но без своих форм MOD1..4.
typedef struct {
    uint8_t magic[4];
    uint8_t used;
    uint8_t bpm;
    uint8_t layer_route[2];
    uint8_t raw[PL_PAGES][PL_KNOBS];
    uint8_t reverb[PL_REVERB_KNOBS];
    uint8_t pitch[PL_PITCH_KNOBS];
    pl_target_t user0_t[PL_KNOBS][PL_TARGETS];
    uint8_t user0_val[PL_KNOBS];
    uint8_t mod_knob[PL_MOD_PAGES][PL_KNOBS];
    pl_mod_target_t mod_t[PL_MOD_PAGES][PL_MOD_TARGETS];
    pl_grids_pat_t gpat[PL_GRIDS_USER];
    pl_seq_dump_t seq[PL_SEQ_SYNTHS];
    pl_proj_lock_t seq_locks[PL_SEQ_SYNTHS][PL_SEQ_PATS][64];
    uint8_t seq_nlocks[PL_SEQ_SYNTHS][PL_SEQ_PATS];
    uint8_t scene_used;
    uint8_t scene_knob[PL_SCENES][PL_PAGES][PL_KNOBS - 1];
    uint8_t scene_user0[PL_SCENES][PL_KNOBS - 1];
    pl_dseq_dump_t dseq;
    uint32_t crc32;
} pl_proj_blob_v2_t;

_Static_assert(offsetof(pl_proj_blob_v1_t, crc32) == PL_PROJ_V1_CRC_OFF,
               "v1 crc offset after the last common field");
_Static_assert(offsetof(pl_proj_blob_v2_t, crc32) == PL_PROJ_V2_CRC_OFF,
               "v2 crc offset after the dseq field");
_Static_assert(offsetof(pl_proj_blob_v2_t, dseq) == offsetof(pl_proj_blob_t, mod_draw),
               "v2 dseq starts where v3 shapes start");

enum {
    SYNC_IDLE = 0,
    SYNC_BEGIN,
    SYNC_ROUTES,
    SYNC_CUSTOM,
    SYNC_RAW,
    SYNC_REVERB,
    SYNC_PITCH,
    SYNC_MOD,
    SYNC_GRIDS,
    SYNC_WAVE,
    SYNC_WT,
    SYNC_SEQ_META,
    SYNC_SEQ_CHUNK,
    SYNC_SEQ_LOCK,
    SYNC_SEQ_ROW,
    SYNC_SEQ_CTRL,
    SYNC_SCENE,
    SYNC_DSEQ_CFG,
    SYNC_DSEQ_DRUM,
    SYNC_DSEQ_ROW,
    SYNC_DSEQ_CTRL,
    SYNC_END
};

uint32_t pl_crc32(const void *data, size_t len)
{
    return pl_ota_crc32(0, (const uint8_t *)data, len);
}

static int voice_page(int voice)
{
    if (voice == 0 || voice == 1) {
        return PL_PAGE_SYNTH1 + voice;
    }
    if (voice == 2 || voice == 3) {
        return PL_PAGE_LAYER1 + (voice - 2);
    }
    return -1;
}

int pl_patch_capture(pl_patch_t *out, const pl_model_t *m, int voice)
{
    int sp = voice_page(voice);
    if (!out || !m || !m->have || sp < 0 || m->raw[sp][1] >= PL_LAYER_OFF) {
        return 0;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->magic, PT_MAGIC, sizeof PT_MAGIC);
    out->used = 1;
    out->type = m->raw[sp][1];
    memcpy(out->sound, m->raw[sp], PL_KNOBS);
    out->glide = voice < 2 ? m->pitch[1 + voice] : 0;
    out->crc32 = pl_crc32(out, offsetof(pl_patch_t, crc32));
    return 1;
}

int pl_patch_valid(const pl_patch_t *p)
{
    if (!p || memcmp(p->magic, PT_MAGIC, sizeof PT_MAGIC) != 0 || p->used != 1 || p->type >= PL_LAYER_OFF) {
        return 0;
    }
    return pl_crc32(p, offsetof(pl_patch_t, crc32)) == p->crc32;
}

int pl_patch_can_load(const pl_patch_t *p, int voice)
{
    if (!pl_patch_valid(p) || voice < 0 || voice > 3) {
        return 0;
    }
    return !(voice >= 2 && p->type == PL_TYPE_PETRI);
}

int pl_patch_apply_model(pl_model_t *m, const pl_patch_t *p, int voice)
{
    if (!m || !pl_patch_can_load(p, voice)) {
        return 0;
    }
    int sp = voice_page(voice);
    m->raw[sp][1] = p->type;
    memcpy(&m->raw[sp][2], &p->sound[2], PL_KNOBS - 2);
    if (voice < 2) {
        m->pitch[1 + voice] = p->glide;
    }
    return 1;
}

// Полевое копирование без мусора в байтах выравнивания pl_seq_dump_t, чтобы CRC32 был детерминированным.
static void copy_seq_dump(pl_seq_dump_t *dst, const pl_seq_dump_t *src, int synth_idx)
{
    memset(dst, 0, sizeof *dst);
    dst->synth = (uint8_t)synth_idx;
    memcpy(dst->pat, src->pat, sizeof dst->pat);
    memcpy(dst->oct, src->oct, sizeof dst->oct);
    memcpy(dst->scale, src->scale, sizeof dst->scale);
    for (int p = 0; p < PL_SEQ_PATS; p++) {
        dst->len[p] = src->len[p] ? src->len[p] : 16;
    }
    memcpy(dst->div, src->div, sizeof dst->div);
    memcpy(dst->cell, src->cell, sizeof dst->cell);
    memcpy(dst->rep, src->rep, sizeof dst->rep);
    dst->run = src->run ? 1 : 0;
    dst->edit = src->edit < PL_SEQ_PATS ? src->edit : 0;
    dst->bpm = src->bpm;
}

// Побайтовая нормализация секвенсера ударки: без мусора в выравнивании, CRC32 детерминирован.
static void copy_dseq_dump(pl_dseq_dump_t *dst, const pl_dseq_dump_t *src)
{
    memset(dst, 0, sizeof *dst);
    memcpy(dst->pat, src->pat, sizeof dst->pat);
    for (int p = 0; p < PL_DSEQ_PATS; p++) {
        dst->len[p] = src->len[p] >= 1 && src->len[p] <= PL_DSEQ_STEPS ? src->len[p] : 16;
        dst->div[p] = src->div[p] < PL_DSEQ_DIVS ? src->div[p] : 0;
        dst->swing[p] = src->swing[p] <= PL_DSEQ_SWING_MAX ? src->swing[p] : 0;
    }
    memcpy(dst->cell, src->cell, sizeof dst->cell);
    for (int r = 0; r < PL_DSEQ_ROWS; r++) {
        dst->rep[r] = src->rep[r] >= 1 && src->rep[r] <= 16 ? src->rep[r] : 1;
    }
    dst->run = src->run ? 1 : 0;
    dst->edit = src->edit < PL_DSEQ_PATS ? src->edit : 0;
}

int pl_proj_capture(pl_proj_blob_t *out, const pl_model_t *m)
{
    if (!out || !m || !m->have) {
        return 0;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->magic, PJ_MAGIC, sizeof PJ_MAGIC);
    out->used = 1;
    uint8_t bpm = (m->seq_have & 1) ? m->seq[0].bpm : (m->seq_have & 2) ? m->seq[1].bpm : 120;
    out->bpm = (bpm >= 60 && bpm <= 200) ? bpm : 120;
    out->layer_route[0] = m->layer_route[0];
    out->layer_route[1] = m->layer_route[1];
    memcpy(out->raw, m->raw, sizeof out->raw);
    for (int e = 0; e < PL_REVERB_KNOBS; e++) {
        out->reverb[e] = m->reverb[e + 1];
    }
    for (int e = 0; e < PL_PITCH_KNOBS; e++) {
        out->pitch[e] = m->pitch[e + 1];
    }
    memcpy(out->user0_t, m->user_t[0], sizeof out->user0_t);
    memcpy(out->user0_val, m->user_val[0], sizeof out->user0_val);
    memcpy(out->mod_knob, m->mod_knob, sizeof out->mod_knob);
    memcpy(out->mod_t, m->mod_t, sizeof out->mod_t);
    memcpy(out->mod_draw, m->mod_draw, sizeof out->mod_draw);
    out->mod_draw_used = m->mod_draw_used ? 1 : 0;
    memcpy(out->gpat, m->gpat, sizeof out->gpat);
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        copy_seq_dump(&out->seq[s], &m->seq[s], s);
        out->seq[s].bpm = out->bpm;
        for (int p = 0; p < PL_SEQ_PATS; p++) {
            uint8_t n = m->seq_nlocks[s][p] > 64 ? 64 : m->seq_nlocks[s][p];
            out->seq_nlocks[s][p] = n;
            for (int i = 0; i < n; i++) {
                out->seq_locks[s][p][i].step = m->seq_locks[s][p][i].step;
                out->seq_locks[s][p][i].enc = m->seq_locks[s][p][i].enc;
                out->seq_locks[s][p][i].val = m->seq_locks[s][p][i].val;
            }
        }
    }
    out->scene_used = m->scene.used;
    memcpy(out->scene_knob, m->scene_knob, sizeof out->scene_knob);
    memcpy(out->scene_user0, m->scene_user0, sizeof out->scene_user0);
    copy_dseq_dump(&out->dseq, &m->dseq);
    memcpy(out->wt, m->wt, sizeof out->wt);
    out->crc32 = pl_crc32(out, offsetof(pl_proj_blob_t, crc32));
    return 1;
}

int pl_proj_valid(const pl_proj_blob_t *b)
{
    if (!b || memcmp(b->magic, PJ_MAGIC, sizeof PJ_MAGIC) != 0 || b->used != 1 || b->mod_draw_used > 1) {
        return 0;
    }
    return pl_crc32(b, offsetof(pl_proj_blob_t, crc32)) == b->crc32;
}

int pl_proj_unpack(pl_proj_blob_t *b)
{
    if (!b) {
        return 0;
    }
    if (memcmp(b->magic, PJ_MAGIC, sizeof PJ_MAGIC) == 0) {
        return pl_proj_valid(b);
    }
    int v2 = memcmp(b->magic, PJ_MAGIC_V2, sizeof PJ_MAGIC_V2) == 0;
    int v1 = memcmp(b->magic, PJ_MAGIC_V1, sizeof PJ_MAGIC_V1) == 0;
    if (memcmp(b->magic, PJ_MAGIC_V3, sizeof PJ_MAGIC_V3) == 0) { // без wt и с «выкл» слоя 26
        uint32_t v3_crc;
        memcpy(&v3_crc, (const uint8_t *)b + PL_PROJ_V3_CRC_OFF, sizeof v3_crc);
        if (b->used != 1 || b->mod_draw_used > 1 || pl_crc32(b, PL_PROJ_V3_CRC_OFF) != v3_crc) {
            return 0;
        }
        pl_wt_init(b->wt);
        layer_off_fix(b->raw);
        memcpy(b->magic, PJ_MAGIC, sizeof PJ_MAGIC);
        b->crc32 = pl_crc32(b, offsetof(pl_proj_blob_t, crc32));
        return 1;
    }
    if (!v1 && !v2) {
        return 0;
    }
    if (v2) {
        const pl_proj_blob_v2_t *v = (const pl_proj_blob_v2_t *)b;
        if (v->used != 1 || pl_crc32(v, offsetof(pl_proj_blob_v2_t, crc32)) != v->crc32) {
            return 0;
        }
        memmove(&b->dseq, &v->dseq, sizeof v->dseq);
    } else {
        const pl_proj_blob_v1_t *v = (const pl_proj_blob_v1_t *)b;
        if (v->used != 1 || pl_crc32(v, offsetof(pl_proj_blob_v1_t, crc32)) != v->crc32) {
            return 0;
        }
        memset(&b->dseq, 0, sizeof b->dseq);
        for (int p = 0; p < PL_DSEQ_PATS; p++) {
            b->dseq.len[p] = 16;
        }
        memset(b->dseq.cell, PL_SEQ_EMPTY, sizeof b->dseq.cell);
        memset(b->dseq.rep, 1, sizeof b->dseq.rep);
    }
    pl_wave_init(b->mod_draw); // у прежних проектов своих форм не было: пресеты, user-банк выключен
    b->mod_draw_used = 0;
    pl_wt_init(b->wt);
    layer_off_fix(b->raw);
    memcpy(b->magic, PJ_MAGIC, sizeof PJ_MAGIC);
    b->crc32 = pl_crc32(b, offsetof(pl_proj_blob_t, crc32));
    return 1;
}

void pl_proj_init_model(pl_model_t *m)
{
    if (!m) {
        return;
    }
    int have = m->have, mode = m->mode, bsp_page = m->bsp_page, demo = m->demo;
    uint32_t last_rx_ms = m->last_rx_ms, last_hello_ms = m->last_hello_ms;
    int hello_sent = m->hello_sent, have_load = m->have_load;
    pl_load_t load = m->load;
    uint32_t load_ms = m->load_ms;

    pl_model_init(m);

    m->have = have;
    m->mode = mode;
    m->bsp_page = bsp_page;
    m->demo = demo;
    m->last_rx_ms = last_rx_ms;
    m->last_hello_ms = last_hello_ms;
    m->hello_sent = hello_sent;
    m->have_load = have_load;
    m->load = load;
    m->load_ms = load_ms;
    m->user_have = 1;
    m->mod_have = (1 << PL_MOD_PAGES) - 1;
    m->mod_draw_have = (1 << PL_WAVE_SLOTS) - 1;
    m->mod_draw_used = 0;
    m->wt_have = (uint16_t)((1u << PL_WT_CELLS) - 1u);
    m->wt_rev++;
    m->seq_have = (1 << PL_SEQ_SYNTHS) - 1;
    m->dseq_have = 1;
    m->gpat_have = (1 << PL_GRIDS_USER) - 1;

    m->raw[PL_PAGE_SYNTH1 + 1][1] = 11;
    m->raw[PL_PAGE_LAYER1][1] = PL_LAYER_OFF;
    m->raw[PL_PAGE_LAYER1 + 1][1] = PL_LAYER_OFF;
    for (int k = 0; k < PL_MOD_PAGES; k++) {
        m->mod_knob[k][2] = 64;
        m->mod_knob[k][5] = 127;
        m->mod_knob[k][7] = 64;
        m->mod_knob[k][8] = 127;
        for (int e = 9; e <= 12; e++) {
            m->mod_knob[k][e] = 64;
        }
    }
    pl_grids_user_init(m->gpat);
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        m->seq[s].synth = (uint8_t)s;
        m->seq[s].bpm = 120;
        memset(m->seq[s].pat, PL_SEQ_REST, sizeof m->seq[s].pat);
        memset(m->seq[s].oct, 2, sizeof m->seq[s].oct);
        memset(m->seq[s].cell, PL_SEQ_EMPTY, sizeof m->seq[s].cell);
        memset(m->seq[s].rep, 1, sizeof m->seq[s].rep);
    }
}

int pl_proj_apply_model(pl_model_t *m, const pl_proj_blob_t *b)
{
    if (!m || !pl_proj_valid(b)) {
        return 0;
    }
    pl_proj_init_model(m);
    m->have = 1;
    m->layer_route[0] = b->layer_route[0] < PL_ROUTES ? b->layer_route[0] : 0;
    m->layer_route[1] = b->layer_route[1] < PL_ROUTES ? b->layer_route[1] : 1;
    memcpy(m->raw, b->raw, sizeof m->raw);
    for (int e = 0; e < PL_REVERB_KNOBS; e++) {
        m->reverb[e + 1] = b->reverb[e];
    }
    for (int e = 0; e < PL_PITCH_KNOBS; e++) {
        m->pitch[e + 1] = b->pitch[e];
    }
    memcpy(m->user_t[0], b->user0_t, sizeof b->user0_t);
    memcpy(m->user_val[0], b->user0_val, sizeof b->user0_val);
    memcpy(m->mod_knob, b->mod_knob, sizeof b->mod_knob);
    memcpy(m->mod_t, b->mod_t, sizeof b->mod_t);
    memcpy(m->mod_draw, b->mod_draw, sizeof b->mod_draw);
    m->mod_draw_used = b->mod_draw_used ? 1 : 0;
    memcpy(m->wt, b->wt, sizeof b->wt);
    m->wt_have = (uint16_t)((1u << PL_WT_CELLS) - 1u);
    m->wt_rev++;
    memcpy(m->gpat, b->gpat, sizeof b->gpat);
    uint8_t bpm = (b->bpm >= 60 && b->bpm <= 200) ? b->bpm : 120;
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        copy_seq_dump(&m->seq[s], &b->seq[s], s);
        m->seq[s].bpm = bpm;
        for (int p = 0; p < PL_SEQ_PATS; p++) {
            int n = b->seq_nlocks[s][p] > 64 ? 64 : b->seq_nlocks[s][p];
            for (int i = 0; i < n; i++) {
                pl_model_seq_lock(m, s, p, b->seq_locks[s][p][i].step, b->seq_locks[s][p][i].enc,
                                  b->seq_locks[s][p][i].val);
            }
        }
    }
    m->scene.used = b->scene_used;
    m->scene_data_have = b->scene_used;
    memcpy(m->scene_knob, b->scene_knob, sizeof m->scene_knob);
    memcpy(m->scene_user0, b->scene_user0, sizeof m->scene_user0);
    copy_dseq_dump(&m->dseq, &b->dseq);
    m->dseq_have = 1;
    return 1;
}

static int custom_is_macro(const pl_target_t t[PL_TARGETS])
{
    if (t[0].pe == PL_NONE) {
        return 0;
    }
    return !(t[1].pe == PL_NONE && t[0].lo == 0 && t[0].hi == 127);
}

static int emit_set(pl_proj_emit_fn emit, void *ctx, int page, int enc, int val)
{
    pl_set_t set = {(uint8_t)page, (uint8_t)enc, (uint8_t)val};
    emit(PL_SET, &set, sizeof set, ctx);
    return 1;
}

static int step_routes(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    uint8_t buf[2];
    int sent = 0;
    if (pl_pack_layer_route(buf, s->i, s->blob->layer_route[s->i]) == 2) {
        emit(PL_LAYER_ROUTE, buf, 2, ctx);
        sent = 1;
    }
    if (++s->i >= 2) {
        s->stage = SYNC_CUSTOM;
        s->i = 1;
        s->j = 0;
    }
    return sent;
}

static int step_custom(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    int sent = 0;
    if (s->j < PL_TARGETS) {
        const pl_target_t *t = &s->blob->user0_t[s->i][s->j];
        if (t->pe != PL_NONE) {
            pl_custom_edit_t ed = {0, (uint8_t)s->i, (uint8_t)s->j, t->pe, t->lo, t->hi};
            emit(PL_CUSTOM_EDIT, &ed, sizeof ed, ctx);
            sent = 1;
        }
        s->j++;
    } else {
        if (custom_is_macro(s->blob->user0_t[s->i])) {
            sent = emit_set(emit, ctx, PL_USER_FIRST, s->i, s->blob->user0_val[s->i]);
        }
        s->j = 0;
        if (++s->i >= PL_KNOBS) {
            s->stage = SYNC_RAW;
            s->i = 0;
            s->j = 1;
        }
    }
    return sent;
}

static int step_raw(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    int sent = 0, p = s->i, e = s->j;
    int off_layer = (p == PL_PAGE_LAYER1 || p == PL_PAGE_LAYER1 + 1) && s->blob->raw[p][1] == PL_LAYER_OFF && e > 1;
    if (!off_layer && pl_knob_label(p, e, s->blob->raw[p]) &&
        pl_pick_kind(p, e, s->blob->raw[p]) != PL_PICK_TRIGGER) {
        sent = emit_set(emit, ctx, p, e, s->blob->raw[p][e]);
    }
    if (++s->j >= PL_KNOBS) {
        s->j = 1;
        if (++s->i >= PL_PAGES) {
            s->stage = SYNC_REVERB;
            s->i = 0;
        }
    }
    return sent;
}

static int step_mod(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    int sent = 0;
    if (s->j <= 12) {
        sent = emit_set(emit, ctx, PL_PAGE_MOD1 + s->i, s->j, s->blob->mod_knob[s->i][s->j]);
    } else {
        int idx = s->j - 13;
        const pl_mod_target_t *t = &s->blob->mod_t[s->i][idx];
        if (t->page != PL_NONE) {
            pl_mod_edit_t me = {(uint8_t)s->i, (uint8_t)idx, t->page, t->enc};
            emit(PL_MOD_EDIT, &me, sizeof me, ctx);
            sent = 1;
        }
    }
    if (++s->j > 12 + PL_MOD_TARGETS) {
        s->j = 1;
        if (++s->i >= PL_MOD_PAGES) {
            s->stage = SYNC_GRIDS;
            s->i = 0;
        }
    }
    return sent;
}

static int step_seq_meta(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (s->sub == 0) {
        uint8_t bpm = s->blob->bpm;
        emit(PL_SEQ_BPM, &bpm, 1, ctx);
        s->sub = 1;
        return 1;
    }
    int sent = 0;
    const pl_seq_dump_t *q = &s->blob->seq[s->i];
    if (s->k == 0 && q->oct[s->j] != 2) {
        uint8_t b[3] = {(uint8_t)s->i, (uint8_t)s->j, q->oct[s->j]};
        emit(PL_SEQ_OCT, b, sizeof b, ctx);
        sent = 1;
    } else if (s->k == 1 && q->scale[s->j] != 0) {
        uint8_t b[3] = {(uint8_t)s->i, (uint8_t)s->j, q->scale[s->j]};
        emit(PL_SEQ_SCALE, b, sizeof b, ctx);
        sent = 1;
    } else if (s->k == 2 && q->len[s->j] != 16) {
        uint8_t b[3];
        if (pl_pack_seq_len(b, s->i, s->j, q->len[s->j] & 0xFF) == 3) {
            emit(PL_SEQ_LEN, b, 3, ctx);
            sent = 1;
        }
    } else if (s->k == 3 && q->div[s->j] != 0) {
        uint8_t b[3];
        if (pl_pack_seq_div(b, s->i, s->j, q->div[s->j]) == 3) {
            emit(PL_SEQ_DIV, b, 3, ctx);
            sent = 1;
        }
    }
    if (++s->k >= 4) {
        s->k = 0;
        if (++s->j >= PL_SEQ_PATS) {
            s->j = 0;
            if (++s->i >= PL_SEQ_SYNTHS) {
                s->stage = SYNC_SEQ_CHUNK;
                s->i = s->j = s->k = s->sub = 0;
            }
        }
    }
    return sent;
}

static int step_seq_chunk(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    int off = s->k * PL_SEQ_CHUNK_STEPS;
    const uint8_t *pat = s->blob->seq[s->i].pat[s->j] + off;
    int empty = 1;
    for (int i = 0; i < PL_SEQ_CHUNK_STEPS; i++) {
        if (pat[i] != PL_SEQ_REST) {
            empty = 0;
            break;
        }
    }
    int sent = 0;
    if (!empty) {
        pl_seq_chunk_t chunk = {.synth = (uint8_t)s->i, .pat = (uint8_t)s->j, .offset = (uint8_t)off};
        memcpy(chunk.steps, pat, PL_SEQ_CHUNK_STEPS);
        emit(PL_SEQ_PAT_CHUNK, &chunk, sizeof chunk, ctx);
        sent = 1;
    }
    if (++s->k >= PL_SEQ_STEPS / PL_SEQ_CHUNK_STEPS) {
        s->k = 0;
        if (++s->j >= PL_SEQ_PATS) {
            s->j = 0;
            if (++s->i >= PL_SEQ_SYNTHS) {
                s->stage = SYNC_SEQ_LOCK;
                s->i = s->j = s->k = 0;
            }
        }
    }
    return sent;
}

static int step_seq_lock(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    while (s->i < PL_SEQ_SYNTHS && s->k >= s->blob->seq_nlocks[s->i][s->j]) {
        s->k = 0;
        if (++s->j >= PL_SEQ_PATS) {
            s->j = 0;
            s->i++;
        }
    }
    if (s->i >= PL_SEQ_SYNTHS) {
        s->stage = SYNC_SEQ_ROW;
        s->i = s->j = 0;
        return 0;
    }
    const pl_proj_lock_t *lk = &s->blob->seq_locks[s->i][s->j][s->k++];
    uint8_t buf[5];
    if (pl_pack_seq_lock(buf, s->i, s->j, lk->step, lk->enc, lk->val) == 5) {
        emit(PL_SEQ_LOCK, buf, 5, ctx);
        return 1;
    }
    return 0;
}

static int step_seq_row(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    const pl_seq_dump_t *q = &s->blob->seq[s->i];
    int nonempty = q->rep[s->j] != 1;
    for (int c = 0; !nonempty && c < PL_SEQ_CELLS; c++) {
        nonempty = q->cell[s->j][c] != PL_SEQ_EMPTY;
    }
    int sent = 0;
    if (nonempty) {
        uint8_t buf[3 + PL_SEQ_CELLS];
        buf[0] = (uint8_t)s->i;
        buf[1] = (uint8_t)s->j;
        memcpy(buf + 2, q->cell[s->j], PL_SEQ_CELLS);
        buf[2 + PL_SEQ_CELLS] = q->rep[s->j];
        emit(PL_SEQ_ROW, buf, sizeof buf, ctx);
        sent = 1;
    }
    if (++s->j >= PL_SEQ_ROWS) {
        s->j = 0;
        if (++s->i >= PL_SEQ_SYNTHS) {
            s->stage = SYNC_SEQ_CTRL;
            s->i = 0;
        }
    }
    return sent;
}

static int step_seq_ctrl(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    const pl_seq_dump_t *q = &s->blob->seq[s->i];
    int sent = 0;
    if (q->run || q->edit) {
        uint8_t buf[3] = {(uint8_t)s->i, q->run ? 1 : 0, q->edit};
        emit(PL_SEQ_CTRL, buf, sizeof buf, ctx);
        sent = 1;
    }
    if (++s->i >= PL_SEQ_SYNTHS) {
        s->stage = SYNC_SCENE;
        s->i = 0;
    }
    return sent;
}

static int step_scene(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    int sent = 0;
    if (s->blob->scene_used & (1u << s->i)) {
        pl_scene_data_t sd;
        sd.idx = (uint8_t)s->i;
        sd.used = 1;
        memcpy(sd.knob, s->blob->scene_knob[s->i], sizeof sd.knob);
        memcpy(sd.user0, s->blob->scene_user0[s->i], sizeof sd.user0);
        emit(PL_SCENE_DATA, &sd, sizeof sd, ctx);
        sent = 1;
    }
    if (++s->i >= PL_SCENES) {
        s->stage = SYNC_DSEQ_CFG;
        s->i = s->j = s->k = s->sub = 0;
    }
    return sent;
}

static int step_dseq_cfg(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (s->i >= PL_DSEQ_PATS) {
        s->stage = SYNC_DSEQ_DRUM;
        s->i = s->j = 0;
        return 0;
    }
    int sent = 0;
    const pl_dseq_dump_t *d = &s->blob->dseq;
    int p = s->i;
    if (d->len[p] != 16 || d->div[p] != 0 || d->swing[p] != 0) {
        uint8_t b[5] = {PL_SEQ_KEEP, d->edit, (uint8_t)p, d->len[p],
                        (uint8_t)((d->div[p] & 0x0F) | ((d->swing[p] & 0x03) << 4))};
        emit(PL_DSEQ_CTRL, b, sizeof b, ctx);
        sent = 1;
    }
    if (++s->i >= PL_DSEQ_PATS) {
        s->stage = SYNC_DSEQ_DRUM;
        s->i = s->j = 0;
    }
    return sent;
}

static int dseq_drum_nonempty(const pl_dseq_dump_t *d, int pat, int drum)
{
    for (int st = 0; st < PL_DSEQ_STEPS; st++) {
        if (d->pat[pat][drum][st] != 0) {
            return 1;
        }
    }
    return 0;
}

static int step_dseq_drum(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (s->i >= PL_DSEQ_PATS) {
        s->stage = SYNC_DSEQ_ROW;
        s->i = 0;
        return 0;
    }
    int sent = 0;
    const pl_dseq_dump_t *d = &s->blob->dseq;
    if (dseq_drum_nonempty(d, s->i, s->j)) {
        pl_dseq_pat_drum_t f = {.pat = (uint8_t)s->i, .drum = (uint8_t)s->j};
        memcpy(f.steps, d->pat[s->i][s->j], PL_DSEQ_STEPS);
        emit(PL_DSEQ_PAT_DRUM, &f, sizeof f, ctx);
        sent = 1;
    }
    if (++s->j >= PL_DSEQ_DRUMS) {
        s->j = 0;
        if (++s->i >= PL_DSEQ_PATS) {
            s->stage = SYNC_DSEQ_ROW;
            s->i = 0;
        }
    }
    return sent;
}

static int step_dseq_row(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (s->i >= PL_DSEQ_ROWS) {
        s->stage = SYNC_DSEQ_CTRL;
        s->i = 0;
        return 0;
    }
    int sent = 0;
    const pl_dseq_dump_t *d = &s->blob->dseq;
    int row = s->i;
    int nonempty = d->rep[row] != 1;
    for (int c = 0; !nonempty && c < PL_DSEQ_CELLS; c++) {
        nonempty = d->cell[row][c] != PL_SEQ_EMPTY;
    }
    if (nonempty) {
        uint8_t b[2 + PL_DSEQ_CELLS];
        b[0] = (uint8_t)row;
        memcpy(b + 1, d->cell[row], PL_DSEQ_CELLS);
        b[1 + PL_DSEQ_CELLS] = d->rep[row];
        emit(PL_DSEQ_ROW, b, sizeof b, ctx);
        sent = 1;
    }
    if (++s->i >= PL_DSEQ_ROWS) {
        s->stage = SYNC_DSEQ_CTRL;
        s->i = 0;
    }
    return sent;
}

static int step_dseq_ctrl(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    const pl_dseq_dump_t *d = &s->blob->dseq;
    uint8_t b[5] = {(uint8_t)(d->run ? 1 : 0), d->edit, 0, 0, 0};
    emit(PL_DSEQ_CTRL, b, sizeof b, ctx);
    s->stage = SYNC_END;
    return 1;
}

void pl_proj_sync_start(pl_proj_sync_t *s, const pl_proj_blob_t *blob)
{
    if (!s || !pl_proj_valid(blob)) {
        if (s) {
            memset(s, 0, sizeof *s);
        }
        return;
    }
    memset(s, 0, sizeof *s);
    s->blob = blob;
    s->stage = SYNC_BEGIN;
}

int pl_proj_sync_active(const pl_proj_sync_t *s)
{
    return s && s->stage != SYNC_IDLE && s->blob != NULL;
}

int pl_proj_sync_step(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (!pl_proj_sync_active(s) || !emit) {
        return 0;
    }
    if (s->stage == SYNC_BEGIN) {
        uint8_t op = PL_PROJ_BEGIN;
        emit(PL_PROJ_CTL, &op, 1, ctx);
        s->stage = SYNC_ROUTES;
        s->i = 0;
        return 1;
    }
    if (s->stage == SYNC_END) {
        uint8_t op = PL_PROJ_END;
        emit(PL_PROJ_CTL, &op, 1, ctx);
        s->stage = SYNC_IDLE;
        s->blob = NULL;
        return 1;
    }
    int sent = 0;
    while (sent < PL_PROJ_SYNC_MAX_PER_STEP && s->stage != SYNC_END) {
        switch (s->stage) {
        case SYNC_ROUTES: sent += step_routes(s, emit, ctx); break;
        case SYNC_CUSTOM: sent += step_custom(s, emit, ctx); break;
        case SYNC_RAW:    sent += step_raw(s, emit, ctx); break;
        case SYNC_REVERB:
            sent += emit_set(emit, ctx, PL_PAGE_REVERB, s->i + 1, s->blob->reverb[s->i]);
            if (++s->i >= PL_REVERB_KNOBS) { s->stage = SYNC_PITCH; s->i = 0; }
            break;
        case SYNC_PITCH:
            sent += emit_set(emit, ctx, PL_PAGE_PITCH, s->i + 1, s->blob->pitch[s->i]);
            if (++s->i >= PL_PITCH_KNOBS) { s->stage = SYNC_MOD; s->i = 0; s->j = 1; }
            break;
        case SYNC_MOD:    sent += step_mod(s, emit, ctx); break;
        case SYNC_GRIDS: {
            pl_grids_pat_frame_t fr = {.slot = (uint8_t)s->i, .pat = s->blob->gpat[s->i]};
            emit(PL_GRIDS_PAT, &fr, sizeof fr, ctx);
            sent++;
            if (++s->i >= PL_GRIDS_USER) { s->stage = SYNC_WAVE; s->i = 0; }
            break;
        }
        case SYNC_WAVE: {
            pl_wave_frame_t fr = {.slot = (uint8_t)s->i, .used = s->blob->mod_draw_used ? 1 : 0};
            memcpy(fr.pt, s->blob->mod_draw[s->i], PL_WAVE_POINTS);
            emit(PL_WAVE, &fr, sizeof fr, ctx);
            sent++;
            if (++s->i >= PL_WAVE_SLOTS) { s->stage = SYNC_WT; s->i = 0; }
            break;
        }
        case SYNC_WT: {
            pl_wt_frame_t fr = {.cell = (uint8_t)s->i};
            memcpy(fr.pt, s->blob->wt[s->i], PL_WT_POINTS);
            emit(PL_WT, &fr, sizeof fr, ctx);
            sent++;
            if (++s->i >= PL_WT_CELLS) { s->stage = SYNC_SEQ_META; s->i = s->j = s->k = s->sub = 0; }
            break;
        }
        case SYNC_SEQ_META:  sent += step_seq_meta(s, emit, ctx); break;
        case SYNC_SEQ_CHUNK: sent += step_seq_chunk(s, emit, ctx); break;
        case SYNC_SEQ_LOCK:  sent += step_seq_lock(s, emit, ctx); break;
        case SYNC_SEQ_ROW:   sent += step_seq_row(s, emit, ctx); break;
        case SYNC_SEQ_CTRL:  sent += step_seq_ctrl(s, emit, ctx); break;
        case SYNC_SCENE:     sent += step_scene(s, emit, ctx); break;
        case SYNC_DSEQ_CFG:  sent += step_dseq_cfg(s, emit, ctx); break;
        case SYNC_DSEQ_DRUM: sent += step_dseq_drum(s, emit, ctx); break;
        case SYNC_DSEQ_ROW:  sent += step_dseq_row(s, emit, ctx); break;
        case SYNC_DSEQ_CTRL: sent += step_dseq_ctrl(s, emit, ctx); break;
        default: s->stage = SYNC_END; break;
        }
    }
    if (s->stage == SYNC_END && sent == 0) {
        uint8_t op = PL_PROJ_END;
        emit(PL_PROJ_CTL, &op, 1, ctx);
        s->stage = SYNC_IDLE;
        s->blob = NULL;
        return 1;
    }
    return sent;
}

int pl_kit_capture(pl_kit_t *out, const pl_model_t *m)
{
    if (!out || !m || !m->have) {
        return 0;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->magic, KT_MAGIC, sizeof KT_MAGIC);
    out->used = 1;
    for (int p = 0; p < 5; p++) {
        memcpy(out->pages[p], m->raw[p + 1], PL_KNOBS);
    }
    for (int e = 0; e < 4; e++) {
        out->mix[e] = m->raw[0][5 + e];
    }
    out->fx_send = m->raw[8][5];
    out->rv_send = m->reverb[3];
    out->crc32 = pl_crc32(out, offsetof(pl_kit_t, crc32));
    return 1;
}

int pl_kit_valid(const pl_kit_t *k)
{
    if (!k || memcmp(k->magic, KT_MAGIC, sizeof KT_MAGIC) != 0 || k->used != 1) {
        return 0;
    }
    return pl_crc32(k, offsetof(pl_kit_t, crc32)) == k->crc32;
}

int pl_kit_apply_model(pl_model_t *m, const pl_kit_t *k)
{
    if (!m || !pl_kit_valid(k)) {
        return 0;
    }
    for (int p = 1; p <= 5; p++) {
        const uint8_t *raw = k->pages[p - 1];
        for (int e = 1; e <= 15; e++) {
            if (pl_knob_label(p, e, raw) && pl_pick_kind(p, e, raw) != PL_PICK_TRIGGER) {
                m->raw[p][e] = raw[e];
                m->held[p][e] = 1;
            }
        }
    }
    for (int e = 0; e < 4; e++) {
        m->raw[0][5 + e] = k->mix[e];
        m->held[0][5 + e] = 1;
    }
    m->raw[8][5] = k->fx_send;
    m->held[8][5] = 1;
    m->reverb[3] = k->rv_send;
    m->reverb_held[3] = 1;
    return 1;
}

const char *pl_kit_summary(uint8_t toms_m, uint8_t rim_m, uint8_t bell_m, char buf[16])
{
    static const char *const NAME[5] = {"ANL", "SQR", "FM", "MOD", "NSE"};
    snprintf(buf, 16, "%s/%s/%s", NAME[toms_m < 5 ? toms_m : 0], NAME[rim_m < 5 ? rim_m : 0],
             NAME[bell_m < 5 ? bell_m : 0]);
    return buf;
}

void pl_kit_sync_start(pl_kit_sync_t *s, const pl_kit_t *k)
{
    if (!s) {
        return;
    }
    if (!pl_kit_valid(k)) {
        memset(s, 0, sizeof *s);
        return;
    }
    memset(s, 0, sizeof *s);
    s->kit = *k;
    s->active = 1;
    s->idx = 0;
}

int pl_kit_sync_active(const pl_kit_sync_t *s)
{
    return s && s->active;
}

int pl_kit_sync_step(pl_kit_sync_t *s, pl_proj_emit_fn emit, void *ctx)
{
    if (!pl_kit_sync_active(s) || !emit) {
        return 0;
    }
    int sent = 0;
    while (s->idx < 81 && sent < PL_PROJ_SYNC_MAX_PER_STEP) {
        int i = s->idx++;
        if (i < 75) {
            int p = 1 + i / 15, e = 1 + i % 15;
            const uint8_t *raw = s->kit.pages[p - 1];
            if (!pl_knob_label(p, e, raw) || pl_pick_kind(p, e, raw) == PL_PICK_TRIGGER) {
                continue;
            }
            sent += emit_set(emit, ctx, p, e, raw[e]);
        } else if (i < 79) {
            int k = i - 75;
            sent += emit_set(emit, ctx, 0, 5 + k, s->kit.mix[k]);
        } else if (i == 79) {
            sent += emit_set(emit, ctx, 8, 5, s->kit.fx_send);
        } else {
            sent += emit_set(emit, ctx, PL_PAGE_REVERB, 3, s->kit.rv_send);
        }
    }
    if (s->idx >= 81) {
        s->active = 0;
    }
    return sent;
}
