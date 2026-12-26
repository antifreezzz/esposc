#include "pl_model.h"

#include <string.h>

#include "pl_wave.h"
#include "pl_wt.h"

#include "pl_labels.h"
#include "pl_mix.h"

#define SRC_BSP 0

void pl_model_init(pl_model_t *m)
{
    memset(m, 0, sizeof *m);
    static const uint8_t shape[] = PL_SHAPE_DEFAULT;
    for (int v = 0; v < PL_VOICES; v++) memcpy(m->shape[v], shape, sizeof shape);
    memset(m->bsp_pos, 0xFF, sizeof m->bsp_pos);
    m->goto_page = -1;
    memset(m->user_t, PL_NONE, sizeof m->user_t);
    m->scene.cur = PL_NONE;
    m->grids_step = -1;
    memset(m->mod_t, PL_NONE, sizeof m->mod_t);
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        for (int p = 0; p < PL_SEQ_PATS; p++) {
            m->seq[s].len[p] = 16;
        }
    }
    for (int p = 0; p < PL_DSEQ_PATS; p++) {
        m->dseq.len[p] = 16;
    }
    memset(m->dseq.cell, PL_SEQ_EMPTY, sizeof m->dseq.cell);
    memset(m->dseq.rep, 1, sizeof m->dseq.rep);
    m->route[0] = (pl_voice_route_t){PL_ROUTE_OWN, 0};
    m->route[1] = (pl_voice_route_t){PL_ROUTE_OWN, 1};
    m->route[2] = (pl_voice_route_t){PL_ROUTE_LAYER, 0};
    m->route[3] = (pl_voice_route_t){PL_ROUTE_LAYER, 1};
    pl_wave_init(m->mod_draw); // до снимка - пресеты, настоящие формы придут с синта
    pl_wt_init(m->wt);         // до снимка - 4 угла SIN/TRI/SAW/SQR и билинейная сетка
}

static int is_user(int page)
{
    return page >= PL_USER_FIRST && page < PL_USER_FIRST + PL_USER_PAGES;
}

static int is_mod(int page)
{
    return page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES;
}

static void apply_mod(pl_model_t *m, const pl_mod_t *f)
{
    int k = f->mod;
    memcpy(m->mod_knob[k], f->knob, PL_KNOBS);
    memcpy(m->mod_t[k], f->t, sizeof f->t);
    for (int e = 0; e < PL_KNOBS; e++) {
        m->mod_held[k][e] = e > 0 ? (f->held[(e - 1) / 8] >> ((e - 1) % 8)) & 1 : 0;
    }
    m->mod_have |= 1 << k;
}

static void apply_custom(pl_model_t *m, const pl_custom_t *c)
{
    if (c->up >= PL_USER_PAGES) {
        return;
    }
    for (int e = 1; e < PL_KNOBS; e++) {
        memcpy(m->user_t[c->up][e], c->t[e - 1], sizeof c->t[e - 1]);
        m->user_val[c->up][e] = c->val[e - 1];
        m->user_held[c->up][e] = (c->held[(e - 1) / 8] >> ((e - 1) % 8)) & 1;
    }
    m->user_have |= 1 << c->up;
}

static void apply_snapshot(pl_model_t *m, const pl_snapshot_t *s)
{
    m->have = 1;
    m->mode = s->mode;
    m->demo = s->demo;
    m->bsp_page = s->bsp_page;
    memcpy(m->raw, s->raw, sizeof m->raw);
}

static void apply_snapshot2(pl_model_t *m, const pl_snapshot2_t *s)
{
    memcpy(m->bsp_pos, s->bsp_pos, sizeof m->bsp_pos);
    for (int i = 0; i < PL_PAGES * PL_KNOBS; i++) {
        m->held[i / PL_KNOBS][i % PL_KNOBS] = (s->held[i / 8] >> (i % 8)) & 1;
    }
    for (int e = 1; e <= PL_REVERB_KNOBS; e++) {
        m->reverb[e] = s->reverb[e - 1];
    }
    memset(m->reverb_held, 0, sizeof m->reverb_held);
    for (int e = 1; e <= PL_PITCH_KNOBS; e++) {
        m->pitch[e] = s->pitch[e - 1];
    }
    memset(m->pitch_held, 0, sizeof m->pitch_held);
}

// Чья позиция BSP в событии: на открытой у синта вкладке MIX энкодер BSP - слот, событие несёт его цель.
static int pos_enc(const pl_model_t *m, const pl_knob_t *k)
{
    if (k->src != SRC_BSP || !pl_mix_is(m->bsp_page)) {
        return k->enc;
    }
    int voice = m->bsp_page == PL_PAGE_MIX_V1   ? 0
                : m->bsp_page == PL_PAGE_MIX_V2 ? 1
                : m->bsp_page == PL_PAGE_MIX_V3 ? 2
                                                : 3;
    int sp = voice < 2 ? PL_PAGE_SYNTH1 + voice : PL_PAGE_LAYER1 + voice - 2;
    int type = m->raw[sp][1], route = m->route[voice].mode;
    for (int e = 1; e < PL_KNOBS; e++) {
        int tp, te;
        if (pl_mix_target_route(m->bsp_page, e, type, route, &tp, &te) && tp == k->page && te == k->enc) {
            return e;
        }
    }
    return k->enc;
}

static void apply_knob(pl_model_t *m, const pl_knob_t *k, uint32_t ms)
{
    if (k->enc == 0) {
        m->bsp_page = k->value;
        if (k->src == SRC_BSP && (k->value < PL_PAGES || is_user(k->value) || is_mod(k->value))) {
            m->goto_page = k->value; // листают на BSP - экран за ним; демо и своё эхо - нет
        }
        return;
    }
    if (is_user(k->page) && k->enc < PL_KNOBS) {
        int up = k->page - PL_USER_FIRST;
        m->user_val[up][k->enc] = k->value;
        m->bsp_pos[k->enc] = k->bsp_pos;
        m->user_held[up][k->enc] = k->held;
        if (k->src == SRC_BSP && m->user_t[up][k->enc][0].pe != PL_NONE) { // пустой слот не всплывает
            m->toast_page = k->page;
            m->toast_enc = k->enc;
            m->toast_until_ms = ms + PL_TOAST_MS;
        }
        return;
    }
    if (k->page == PL_PAGE_REVERB) {
        if (k->enc <= PL_REVERB_KNOBS) {
            m->reverb[k->enc] = k->value;
            m->reverb_held[k->enc] = k->held;
        }
        return;
    }
    if (pl_is_shape(k->page)) {
        if (pl_shape_ok(k->enc, k->value)) {
            int v = k->page - PL_SHAPE1;
            if (k->src == SRC_BSP) m->bsp_pos[pos_enc(m, k)] = k->bsp_pos;
            if (m->route[v].mode == PL_ROUTE_POLY) v = m->route[v].target;
            m->shape[v][k->enc] = k->value;
            m->shape_held[v][k->enc] = k->held;
        }
        return;
    }
    if (k->page == PL_PAGE_PITCH) {
        if (k->enc <= PL_PITCH_KNOBS) {
            m->pitch[k->enc] = k->value;
            m->pitch_held[k->enc] = k->held;
        }
        return;
    }
    if (is_mod(k->page) && k->enc < PL_KNOBS) {
        int mk = k->page - PL_PAGE_MOD1;
        m->mod_knob[mk][k->enc] = k->value;
        m->bsp_pos[k->enc] = k->bsp_pos;
        m->mod_held[mk][k->enc] = k->held;
        if (k->src == SRC_BSP && pl_knob_label(k->page, k->enc, m->mod_knob[mk])) { // пустой энкодер не всплывает
            m->toast_page = k->page;
            m->toast_enc = k->enc;
            m->toast_until_ms = ms + PL_TOAST_MS;
        }
        return;
    }
    if (k->page >= PL_PAGES || k->enc >= PL_KNOBS) {
        return;
    }
    m->raw[k->page][k->enc] = k->value;
    m->bsp_pos[pos_enc(m, k)] = k->bsp_pos;
    m->held[k->page][k->enc] = k->held;
    if (k->src == SRC_BSP && pl_knob_label(k->page, k->enc, m->raw[k->page])) { // пустой энкодер не всплывает
        m->toast_page = k->page;
        m->toast_enc = k->enc;
        m->toast_until_ms = ms + PL_TOAST_MS;
    }
}

void pl_model_apply(pl_model_t *m, uint8_t type, const uint8_t *payload, size_t len, uint32_t ms)
{
    if (type == PL_SNAPSHOT && len == sizeof(pl_snapshot_t)) {
        pl_snapshot_t s;
        memcpy(&s, payload, sizeof s);
        apply_snapshot(m, &s);
    } else if (type == PL_SNAPSHOT2 && len == sizeof(pl_snapshot2_t)) {
        pl_snapshot2_t s;
        memcpy(&s, payload, sizeof s);
        apply_snapshot2(m, &s);
    } else if (type == PL_SHAPE_STATE && len == sizeof m->shape) {
        for (int i = 0; i < PL_VOICES; i++)
            for (int e = 1; e < PL_KNOBS; e++)
                if (!pl_shape_ok(e, payload[i * PL_KNOBS + e])) return;
        memcpy(m->shape, payload, len);
        memset(m->shape_held, 0, sizeof m->shape_held);
    } else if (type == PL_KNOB && len == sizeof(pl_knob_t)) {
        pl_knob_t k;
        memcpy(&k, payload, sizeof k);
        apply_knob(m, &k, ms);
    } else if (type == PL_CUSTOM && len == sizeof(pl_custom_t)) {
        pl_custom_t c;
        memcpy(&c, payload, sizeof c);
        apply_custom(m, &c);
    } else if (type == PL_MOD && len == sizeof(pl_mod_t) && payload[0] < PL_MOD_PAGES) {
        pl_mod_t f;
        memcpy(&f, payload, sizeof f);
        apply_mod(m, &f);
    } else if (type == PL_MOD_POS && len == PL_MOD_POS_LEN) {
        memcpy(m->mod_out, payload, PL_MOD_PAGES);
        memcpy(m->mod_phase, payload + PL_MOD_PAGES, PL_MOD_PAGES);
        m->mod_pos_ms = ms;
    } else if (type == PL_WAVE && len == sizeof(pl_wave_frame_t)) {
        pl_wave_frame_t f;
        memcpy(&f, payload, sizeof f);
        if (f.slot < PL_WAVE_SLOTS && f.used <= 1) {
            memcpy(m->mod_draw[f.slot], f.pt, PL_WAVE_POINTS);
            m->mod_draw_have |= (uint8_t)(1u << f.slot);
            if (f.used) {
                m->mod_draw_used = 1;
            }
        }
    } else if (type == PL_WT && len == sizeof(pl_wt_frame_t)) {
        pl_wt_frame_t f;
        memcpy(&f, payload, sizeof f);
        if (f.cell < PL_WT_CELLS) {
            memcpy(m->wt[f.cell], f.pt, PL_WT_POINTS);
            m->wt_have |= (uint16_t)(1u << f.cell);
            m->wt_rev++;
        }
    } else if (type == PL_SCENE_STATE && len == sizeof(pl_scene_state_t)) {
        memcpy(&m->scene, payload, sizeof m->scene);
        m->scene_data_have &= m->scene.used;
    } else if (type == PL_SCENE_DATA && len == sizeof(pl_scene_data_t) && payload[0] < PL_SCENES) {
        pl_scene_data_t sd;
        memcpy(&sd, payload, sizeof sd);
        memcpy(m->scene_knob[sd.idx], sd.knob, sizeof sd.knob);
        memcpy(m->scene_user0[sd.idx], sd.user0, sizeof sd.user0);
        if (sd.used) {
            m->scene.used |= (uint8_t)(1u << sd.idx);
            m->scene_data_have |= (uint8_t)(1u << sd.idx);
        } else {
            m->scene.used &= (uint8_t)~(1u << sd.idx);
            m->scene_data_have &= (uint8_t)~(1u << sd.idx);
        }
    } else if (type == PL_LOAD && len == sizeof(pl_load_t)) {
        memcpy(&m->load, payload, sizeof m->load);
        m->load_ms = ms;
        m->load_drops += m->load.underruns;
        m->have_load = 1;
    } else if (type == PL_VOICE_ROUTE && len == 3 && payload[0] < PL_VOICES && payload[1] < PL_ROUTES &&
               payload[2] < PL_VOICES) {
        pl_model_voice_route(m, payload[0], payload[1], payload[2]);
    } else if (type == PL_GRIDS_STEP && len == 1) {
        m->grids_step = payload[0] < 32 ? payload[0] : -1;
    } else if (type == PL_GRIDS_PAT && len == sizeof(pl_grids_pat_frame_t)) {
        pl_grids_pat_frame_t fr;
        memcpy(&fr, payload, sizeof fr);
        if (pl_grids_user_set(m->gpat, fr.slot, &fr.pat)) {
            m->gpat_have |= 1 << fr.slot;
        }
    } else if (type == PL_DSEQ_META && len == sizeof(pl_dseq_meta_t)) {
        pl_dseq_meta_t meta;
        memcpy(&meta, payload, sizeof meta);
        for (int p = 0; p < PL_DSEQ_PATS; p++) {
            m->dseq.len[p] = meta.len[p] ? (meta.len[p] > PL_DSEQ_STEPS ? PL_DSEQ_STEPS : meta.len[p]) : 16;
            m->dseq.div[p] = meta.div[p] < PL_DSEQ_DIVS ? meta.div[p] : 0;
            m->dseq.swing[p] = meta.swing[p] <= PL_DSEQ_SWING_MAX ? meta.swing[p] : 0;
        }
        memcpy(m->dseq.cell, meta.cell, sizeof m->dseq.cell);
        for (int r = 0; r < PL_DSEQ_ROWS; r++) {
            m->dseq.rep[r] = meta.rep[r] >= 1 && meta.rep[r] <= 16 ? meta.rep[r] : 1;
        }
        m->dseq.run = meta.run ? 1 : 0;
        m->dseq.edit = meta.edit < PL_DSEQ_PATS ? meta.edit : 0;
        memset(m->dseq.pat, 0, sizeof m->dseq.pat);
        m->dseq_have = 1;
    } else if (type == PL_DSEQ_PAT_DRUM && len == sizeof(pl_dseq_pat_drum_t)) {
        pl_dseq_pat_drum_t f;
        memcpy(&f, payload, sizeof f);
        if (f.pat >= PL_DSEQ_PATS || f.drum >= PL_DSEQ_DRUMS) {
            return;
        }
        memcpy(m->dseq.pat[f.pat][f.drum], f.steps, PL_DSEQ_STEPS);
    } else if (type == PL_DSEQ_POS && len == sizeof(pl_dseq_pos_t)) {
        memcpy(&m->dseq_pos, payload, sizeof m->dseq_pos);
        m->dseq.run = m->dseq_pos.run ? 1 : 0;
    } else if (type == PL_SEQ_META && len == sizeof(pl_seq_meta_t) && payload[0] < PL_SEQ_SYNTHS) {
        pl_seq_meta_t meta;
        memcpy(&meta, payload, sizeof meta);
        int s = meta.synth;
        for (int i = 0; i < PL_SEQ_PATS; i++) {
            if (meta.oct[i] > 4 || meta.scale[i] >= PL_SEQ_SCALES || meta.div[i] >= PL_SEQ_DIVS) {
                return;
            }
        }
        if (meta.edit >= PL_SEQ_PATS) {
            return;
        }
        m->seq[s].synth = meta.synth;
        memcpy(m->seq[s].oct, meta.oct, sizeof meta.oct);
        memcpy(m->seq[s].scale, meta.scale, sizeof meta.scale);
        for (int i = 0; i < PL_SEQ_PATS; i++) m->seq[s].len[i] = meta.len[i] ? meta.len[i] : 256;
        memcpy(m->seq[s].div, meta.div, sizeof meta.div);
        memcpy(m->seq[s].cell, meta.cell, sizeof meta.cell);
        memcpy(m->seq[s].rep, meta.rep, sizeof meta.rep);
        m->seq[s].run = meta.run;
        m->seq[s].edit = meta.edit;
        m->seq[s].bpm = meta.bpm;
        memset(m->seq[s].pat, PL_SEQ_REST, sizeof m->seq[s].pat);
        memset(m->seq_nlocks[s], 0, sizeof m->seq_nlocks[s]);
        memset(m->seq_has_lock[s], 0, sizeof m->seq_has_lock[s]);
        memset(m->seq_lock_mask[s], 0, sizeof m->seq_lock_mask[s]);
        m->seq_have |= 1 << s;
    } else if (type == PL_SEQ_PAT_CHUNK && len == sizeof(pl_seq_chunk_t)) {
        pl_seq_chunk_t chunk;
        memcpy(&chunk, payload, sizeof chunk);
        if (chunk.synth >= PL_SEQ_SYNTHS || chunk.pat >= PL_SEQ_PATS || chunk.offset + PL_SEQ_CHUNK_STEPS > PL_SEQ_STEPS) {
            return;
        }
        memcpy(m->seq[chunk.synth].pat[chunk.pat] + chunk.offset, chunk.steps, PL_SEQ_CHUNK_STEPS);
        for (int st = chunk.offset; st < chunk.offset + PL_SEQ_CHUNK_STEPS; st++)
            for (int enc = 2; enc < 16; enc++) pl_model_seq_lock(m, chunk.synth, chunk.pat, st, enc, 255);
        memset(m->seq_has_lock[chunk.synth][chunk.pat] + chunk.offset, 0, PL_SEQ_CHUNK_STEPS);
        memset(m->seq_lock_mask[chunk.synth][chunk.pat] + chunk.offset, 0, PL_SEQ_CHUNK_STEPS * sizeof(uint16_t));
    } else if (type == PL_SEQ_DUP && len == 2 && payload[0] < PL_SEQ_SYNTHS && payload[1] < PL_SEQ_PATS) {
        pl_model_seq_dup(m, payload[0], payload[1]);
    } else if (type == PL_SEQ_LEN && len == 3 && payload[0] < PL_SEQ_SYNTHS && payload[1] < PL_SEQ_PATS) {
        if (1) {
            m->seq[payload[0]].len[payload[1]] = payload[2] ? payload[2] : 256;
        }
    } else if (type == PL_SEQ_DIV && len == 3 && payload[0] < PL_SEQ_SYNTHS && payload[1] < PL_SEQ_PATS) {
        if (payload[2] < PL_SEQ_DIVS) {
            m->seq[payload[0]].div[payload[1]] = payload[2];
        }
    } else if (type == PL_SEQ_POS && len == sizeof(pl_seq_pos_t) && payload[0] < PL_SEQ_SYNTHS) {
        pl_seq_pos_t *p = &m->seq_pos[payload[0]];
        memcpy(p, payload, len);
        m->seq[payload[0]].run = p->run; // Stop BSP останавливает и секвенсер: кнопка ▶ видит
    } else if (type == PL_SEQ_LOCK && len == 5) {
        pl_model_seq_lock(m, payload[0], payload[1], payload[2], payload[3], payload[4]);
    } else if (type == PL_SYS_INFO && len == sizeof(pl_sys_info_t)) {
        memcpy(&m->sys_info, payload, sizeof m->sys_info);
        m->sys_info.ver[PL_VER_LEN - 1] = '\0';
        m->have_sys_info = 1;
    } else if (type == PL_REC_STATE && len == sizeof(pl_rec_state_t)) {
        memcpy(&m->rec, payload, sizeof m->rec);
    } else {
        return;
    }
    m->last_rx_ms = ms;
}

int pl_model_need_hello(const pl_model_t *m, uint32_t ms)
{
    if (m->hello_sent && ms - m->last_hello_ms < PL_HELLO_MS) {
        return 0;
    }
    return !m->have || ms - m->last_rx_ms > PL_QUIET_MS;
}

void pl_model_hello_sent(pl_model_t *m, uint32_t ms)
{
    m->hello_sent = 1;
    m->last_hello_ms = ms;
}

int pl_model_local_set(pl_model_t *m, int page, int enc, int v)
{
    if (pl_is_shape(page)) {
        if (!m->have || !pl_shape_ok(enc, v)) return 0;
        m->shape[page - PL_SHAPE1][enc] = (uint8_t)v;
        m->shape_held[page - PL_SHAPE1][enc] = 1;
        return 1;
    }
    if (page == PL_PAGE_REVERB || page == PL_PAGE_PITCH) {
        int pitch = page == PL_PAGE_PITCH;
        if (!m->have || enc <= 0 || enc > (pitch ? PL_PITCH_KNOBS : PL_REVERB_KNOBS)) {
            return 0;
        }
        (pitch ? m->pitch : m->reverb)[enc] = (uint8_t)v;
        (pitch ? m->pitch_held : m->reverb_held)[enc] = 1;
        return 1;
    }
    if (m->have && is_user(page) && enc > 0 && enc < PL_KNOBS && (m->user_have >> (page - PL_USER_FIRST) & 1)) {
        const pl_target_t *t = m->user_t[page - PL_USER_FIRST][enc];
        m->user_val[page - PL_USER_FIRST][enc] = (uint8_t)v;
        m->user_held[page - PL_USER_FIRST][enc] = 1;
        int alias = t[0].pe != PL_NONE && (t[1].pe == PL_NONE) && t[0].lo == 0 && t[0].hi == 127;
        if (alias && (t[0].pe >> 4) < PL_PAGES) {
            m->raw[t[0].pe >> 4][t[0].pe & 15] = (uint8_t)v; // псевдоним показывает цель: двигаем её сразу
        }
        return 1;
    }
    if (m->have && is_mod(page) && enc > 0 && enc < PL_KNOBS && (m->mod_have >> (page - PL_PAGE_MOD1) & 1)) {
        m->mod_knob[page - PL_PAGE_MOD1][enc] = (uint8_t)v;
        m->mod_held[page - PL_PAGE_MOD1][enc] = 1;
        return 1;
    }
    if (!m->have || page < 0 || page >= PL_PAGES || enc <= 0 || enc >= PL_KNOBS) {
        return 0;
    }
    m->raw[page][enc] = (uint8_t)v;
    m->held[page][enc] = 1;
    return 1;
}

void pl_model_mod_expire(pl_model_t *m, uint32_t ms)
{
    // Знаковая разность, как в pl_model_linked: время опроса бывает раньше последнего кадра.
    if ((int32_t)(ms - m->mod_pos_ms) > PL_MOD_STALE_MS) {
        memset(m->mod_out, 0, sizeof m->mod_out);
    }
}

const uint8_t *pl_model_raw(const pl_model_t *m, int page)
{
    if (page == PL_PAGE_REVERB) {
        return m->reverb;
    }
    if (pl_is_shape(page)) return m->shape[page - PL_SHAPE1];
    if (page == PL_PAGE_PITCH) {
        return m->pitch;
    }
    if (page >= 0 && page < PL_PAGES) {
        return m->raw[page];
    }
    return is_mod(page) ? m->mod_knob[page - PL_PAGE_MOD1] : NULL;
}

int pl_model_linked(const pl_model_t *m, uint32_t ms)
{
    // Знаковая разность: время отрисовки бывает раньше последнего кадра (отстаёт на перерисовку), это не потеря.
    return m->have && (int32_t)(ms - m->last_rx_ms) <= PL_LOST_MS;
}

int pl_model_page_resend(const pl_model_t *m, int screen_page, uint32_t ms)
{
    return m->have && m->mode == 1 && m->goto_page < 0 && m->bsp_page != screen_page &&
           (!m->page_sent || ms - m->page_sent_ms >= PL_PAGE_MS);
}

void pl_model_page_sent(pl_model_t *m, uint32_t ms)
{
    m->page_sent = 1;
    m->page_sent_ms = ms;
    m->goto_page = -1; // страницу выбрали на экране: это новее листания на BSP
}

static int seq_ok(const pl_model_t *m, int synth)
{
    return synth >= 0 && synth < PL_SEQ_SYNTHS && (m->seq_have >> synth & 1);
}

int pl_model_lid_edits(pl_model_t *m, const pl_lid_state_t *prev, const pl_lid_state_t *st)
{
    uint16_t start = pl_lid_revision(prev);
    uint16_t count = pl_lid_revision(st) - start;
    if (count > LC_EDITS) return 0;
    for (int j = 0; j < count; j++) {
        const pl_lid_edit_t *e = &st->edits[(start + j) % LC_EDITS];
        if (e->track == PL_SEQ_SYNTHS) {
            if (!pl_model_dseq_step(m, e->pat, e->drum, e->step, e->value)) return 0;
        } else if (!pl_model_seq_step(m, e->track, e->pat, e->step, e->value)) return 0;
    }
    return 1;
}

int pl_model_seq_step(pl_model_t *m, int synth, int pat, int step, uint8_t v)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || step < 0 || step >= PL_SEQ_STEPS) {
        return 0;
    }
    m->seq[synth].pat[pat][step] = v;
    return 1;
}

int pl_model_seq_oct(pl_model_t *m, int synth, int pat, int oct)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || oct < -2 || oct > 2) {
        return 0;
    }
    m->seq[synth].oct[pat] = (uint8_t)(oct + 2);
    return 1;
}

int pl_model_seq_scale(pl_model_t *m, int synth, int pat, int scale)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || scale < 0 || scale >= PL_SEQ_SCALES) {
        return 0;
    }
    m->seq[synth].scale[pat] = (uint8_t)scale;
    return 1;
}

int pl_model_seq_len(pl_model_t *m, int synth, int pat, int len)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || len < 1 || len > PL_SEQ_STEPS) {
        return 0;
    }
    m->seq[synth].len[pat] = (uint16_t)len;
    return 1;
}

int pl_model_seq_div(pl_model_t *m, int synth, int pat, int div)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || div < 0 || div >= PL_SEQ_DIVS) {
        return 0;
    }
    m->seq[synth].div[pat] = (uint8_t)div;
    return 1;
}

int pl_model_seq_row(pl_model_t *m, int synth, int row, const uint8_t cell[PL_SEQ_CELLS], int rep)
{
    if (!seq_ok(m, synth) || row < 0 || row >= PL_SEQ_ROWS || rep < 1 || rep > 16) {
        return 0;
    }
    memcpy(m->seq[synth].cell[row], cell, PL_SEQ_CELLS);
    m->seq[synth].rep[row] = (uint8_t)rep;
    return 1;
}

int pl_model_seq_ctrl(pl_model_t *m, int synth, int run, int edit)
{
    if (!seq_ok(m, synth) || edit < 0 || edit >= PL_SEQ_PATS) {
        return 0;
    }
    if (run != PL_SEQ_KEEP) {
        m->seq[synth].run = run ? 1 : 0;
    }
    m->seq[synth].edit = (uint8_t)edit;
    return 1;
}

int pl_model_seq_bpm(pl_model_t *m, int bpm)
{
    if (!m->seq_have || bpm < 60 || bpm > 200) {
        return 0;
    }
    for (int k = 0; k < PL_SEQ_SYNTHS; k++) {
        m->seq[k].bpm = (uint8_t)bpm;
    }
    return 1;
}

int pl_model_seq_copy_steps(pl_model_t *m, int synth, int pat, int src, int dst, int count)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS || count < 1 || src < 0 || dst < 0 || src + count > PL_SEQ_STEPS || dst + count > PL_SEQ_STEPS) return 0;
    uint8_t saved[64][3];
    int n = m->seq_nlocks[synth][pat], total = 0;
    memcpy(saved, m->seq_locks[synth][pat], n * sizeof saved[0]);
    for (int i = 0; i < n; i++) {
        int st = saved[i][0];
        total += st < dst || st >= dst + count;
        total += st >= src && st < src + count;
    }
    if (total > 64) return 0;
    memmove(m->seq[synth].pat[pat] + dst, m->seq[synth].pat[pat] + src, count);
    for (int st = dst; st < dst + count; st++) for (int enc = 2; enc < 16; enc++) pl_model_seq_lock(m, synth, pat, st, enc, 255);
    for (int i = 0; i < n; i++) if (saved[i][0] >= src && saved[i][0] < src + count)
        pl_model_seq_lock(m, synth, pat, saved[i][0] - src + dst, saved[i][1], saved[i][2]);
    return 1;
}

int pl_model_seq_dup(pl_model_t *m, int synth, int pat)
{
    if (!seq_ok(m, synth) || pat < 0 || pat >= PL_SEQ_PATS) return 0;
    int old = m->seq[synth].len[pat];
    int count = old < PL_SEQ_STEPS - old ? old : PL_SEQ_STEPS - old;
    if (!pl_model_seq_copy_steps(m, synth, pat, 0, old, count)) return 0;
    m->seq[synth].len[pat] = old + count;
    return 1;
}

int pl_model_seq_lock_value(const pl_model_t *m, int synth, int pat, int step, int enc)
{
    for (int i = 0; i < m->seq_nlocks[synth][pat]; i++) {
        if (m->seq_locks[synth][pat][i].step == step && m->seq_locks[synth][pat][i].enc == enc)
            return m->seq_locks[synth][pat][i].val;
    }
    return -1;
}

int pl_model_seq_lock(pl_model_t *m, int synth, int pat, int step, int enc, int val)
{
    if (synth < 0 || synth >= PL_SEQ_SYNTHS || pat < 0 || pat >= PL_SEQ_PATS || step < 0 || step >= PL_SEQ_STEPS || enc < 2 || enc >= PL_KNOBS || val < 0 || (val > 127 && val != 255)) return 0;
    int n = m->seq_nlocks[synth][pat], i;
    for (i = 0; i < n; i++) if (m->seq_locks[synth][pat][i].step == step && m->seq_locks[synth][pat][i].enc == enc) break;
    uint16_t bit = (uint16_t)(1u << enc);
    if (val == 255) {
        if (i == n) return 1;
        memmove(&m->seq_locks[synth][pat][i], &m->seq_locks[synth][pat][i + 1], (n - i - 1) * sizeof m->seq_locks[0][0][0]);
        m->seq_nlocks[synth][pat]--;
        m->seq_lock_mask[synth][pat][step] &= ~bit;
        m->seq_has_lock[synth][pat][step]--;
        return 1;
    }
    if (i == n) {
        if (n == 64 || m->seq_has_lock[synth][pat][step] >= 4) return 0;
        m->seq_nlocks[synth][pat]++;
        m->seq_locks[synth][pat][i].step = step;
        m->seq_locks[synth][pat][i].enc = enc;
        m->seq_lock_mask[synth][pat][step] |= bit;
        m->seq_has_lock[synth][pat][step]++;
    }
    m->seq_locks[synth][pat][i].val = val;
    return 1;
}

static int gpat_ok(const pl_model_t *m, int slot)
{
    return slot >= 0 && slot < PL_GRIDS_USER && (m->gpat_have >> slot & 1);
}

int pl_model_grids_cell(pl_model_t *m, int slot, int part, int step, int lv)
{
    return gpat_ok(m, slot) && pl_grids_user_cell(m->gpat, slot, part, step, lv);
}

int pl_model_grids_pat(pl_model_t *m, int slot, const pl_grids_pat_t *pat)
{
    return gpat_ok(m, slot) && pl_grids_user_set(m->gpat, slot, pat);
}

int pl_model_poly_plan(const pl_model_t *m, int voice, int count)
{
    uint8_t types[PL_VOICES] = {m->raw[PL_PAGE_SYNTH1][1], m->raw[PL_PAGE_SYNTH1 + 1][1],
                               m->raw[PL_PAGE_LAYER1][1], m->raw[PL_PAGE_LAYER1 + 1][1]};
    return pl_poly_plan(m->route, types, voice, count);
}

int pl_model_voice_route(pl_model_t *m, int voice, int mode, int target)
{
    if (!m || voice < 0 || voice >= PL_VOICES || mode < 0 || mode >= PL_ROUTES || target < 0 || target >= PL_VOICES) {
        return 0;
    }
    if (mode == PL_ROUTE_OWN) {
        target = voice;
    } else if (target == voice || m->route[target].mode != PL_ROUTE_OWN) {
        return 0; // цепочки и циклы запрещены: цель обязана быть в OWN
    }
    if (m->route[voice].mode == PL_ROUTE_OWN && mode != PL_ROUTE_OWN) {
        // Уход из OWN: зависимые голоса теряют лидера и становятся OWN.
        for (int k = 0; k < PL_VOICES; k++) {
            if (k != voice && m->route[k].mode != PL_ROUTE_OWN && m->route[k].target == voice) {
                m->route[k].mode = PL_ROUTE_OWN;
                m->route[k].target = (uint8_t)k;
            }
        }
    }
    m->route[voice].mode = (uint8_t)mode;
    m->route[voice].target = (uint8_t)target;
    return 1;
}

int pl_model_wave_set(pl_model_t *m, int mod, const uint8_t pt[PL_WAVE_POINTS], int used)
{
    if (!m->have || mod < 0 || mod >= PL_WAVE_SLOTS || !pt || used < 0 || used > 1) {
        return 0;
    }
    memcpy(m->mod_draw[mod], pt, PL_WAVE_POINTS);
    m->mod_draw_have |= (uint8_t)(1u << mod);
    if (used) {
        m->mod_draw_used = 1;
    }
    return 1;
}

int pl_model_wave_point(pl_model_t *m, int mod, int idx, int v)
{
    if (!m->have || mod < 0 || mod >= PL_WAVE_SLOTS || idx < 0 || idx >= PL_WAVE_POINTS) {
        return 0;
    }
    m->mod_draw[mod][idx] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    m->mod_draw_have |= (uint8_t)(1u << mod);
    m->mod_draw_used = 1;
    return 1;
}

int pl_model_wt_set(pl_model_t *m, int cell, const uint8_t pt[PL_WT_POINTS])
{
    if (!m->have || cell < 0 || cell >= PL_WT_CELLS || !pt) {
        return 0;
    }
    memcpy(m->wt[cell], pt, PL_WT_POINTS);
    m->wt_have |= (uint16_t)(1u << cell);
    m->wt_rev++;
    return 1;
}

static int dseq_ok(const pl_model_t *m, int pat)
{
    return m->dseq_have && pat >= 0 && pat < PL_DSEQ_PATS;
}

int pl_model_dseq_step(pl_model_t *m, int pat, int drum, int step, uint8_t v)
{
    if (!dseq_ok(m, pat) || drum < 0 || drum >= PL_DSEQ_DRUMS || step < 0 || step >= PL_DSEQ_STEPS) {
        return 0;
    }
    m->dseq.pat[pat][drum][step] = v & 0x7F;
    return 1;
}

int pl_model_dseq_pat_drum(pl_model_t *m, int pat, int drum, const uint8_t steps[PL_DSEQ_STEPS])
{
    if (!dseq_ok(m, pat) || drum < 0 || drum >= PL_DSEQ_DRUMS) {
        return 0;
    }
    for (int s = 0; s < PL_DSEQ_STEPS; s++) {
        m->dseq.pat[pat][drum][s] = steps[s] & 0x7F;
    }
    return 1;
}

int pl_model_dseq_cfg(pl_model_t *m, int pat, int len, int div, int swing)
{
    if (!dseq_ok(m, pat) || len < 1 || len > PL_DSEQ_STEPS || div < 0 || div >= PL_DSEQ_DIVS || swing < 0 ||
        swing > PL_DSEQ_SWING_MAX) {
        return 0;
    }
    m->dseq.len[pat] = (uint8_t)len;
    m->dseq.div[pat] = (uint8_t)div;
    m->dseq.swing[pat] = (uint8_t)swing;
    return 1;
}

int pl_model_dseq_ctrl(pl_model_t *m, int run, int edit)
{
    if (!m->dseq_have || edit < 0 || edit >= PL_DSEQ_PATS) {
        return 0;
    }
    if (run != PL_SEQ_KEEP) {
        m->dseq.run = run ? 1 : 0;
    }
    m->dseq.edit = (uint8_t)edit;
    return 1;
}

int pl_model_dseq_row(pl_model_t *m, int row, const uint8_t cell[PL_DSEQ_CELLS], int rep)
{
    if (!m->dseq_have || row < 0 || row >= PL_DSEQ_ROWS || rep < 1 || rep > 16) {
        return 0;
    }
    memcpy(m->dseq.cell[row], cell, PL_DSEQ_CELLS);
    m->dseq.rep[row] = (uint8_t)rep;
    return 1;
}

