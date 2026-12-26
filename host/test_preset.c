#include "acid_custom.h"
#include "acid_link.h"
#include "acid_mod.h"
#include "acid_scene.h"
#include "acid_seq.h"
#include "acid_synth.h"
#include "pl_labels.h"
#include "pl_pick.h"
#include "pl_preset.h"
#include "test.h"

#include <stddef.h>
#include <string.h>

typedef struct {
    acid_synth_t synth;
    acid_link_t link;
    acid_custom_t custom;
    acid_scene_t scene;
    acid_seq_t seq;
    acid_dseq_t dseq;
    acid_mod_t mod;
    pl_grids_pat_t gpat[PL_GRIDS_USER];
    acid_draw_t draw;
    int n_steps;
    int begin_count, end_count, begin_alone, end_alone;
    int max_per_step;
} harness_t;

static void reset_live(harness_t *h)
{
    acid_synth_init(&h->synth, 48000.0f);
    acid_custom_init(&h->custom);
    acid_scene_init(&h->scene);
    acid_seq_init(&h->seq);
    acid_dseq_init(&h->dseq);
    acid_draw_init(&h->draw);
    acid_mod_init(&h->mod, 96.0f / 48000.0f);
    acid_mod_use_draw(&h->mod, &h->draw);
    pl_grids_user_init(h->gpat);
    acid_synth_use_seq(&h->synth, &h->seq);
    acid_synth_use_dseq(&h->synth, &h->dseq);
    acid_synth_use_grids(&h->synth, h->gpat);
    acid_link_init(&h->link);
    acid_link_use_custom(&h->link, &h->custom);
    acid_link_use_mod(&h->link, &h->mod);
    acid_link_use_seq(&h->link, &h->seq);
}

static struct {
    uint8_t type;
    uint8_t payload[PL_PAYLOAD_MAX];
    size_t len;
} step_frames[32];
static int step_nf;

static void collect_cb(uint8_t type, const void *payload, size_t len, void *ctx)
{
    (void)ctx;
    if (step_nf < 32) {
        step_frames[step_nf].type = type;
        step_frames[step_nf].len = len;
        if (len && payload) {
            memcpy(step_frames[step_nf].payload, payload, len);
        }
        step_nf++;
    }
}

static void feed_frame(harness_t *h, uint8_t type, const uint8_t *p, size_t len)
{
    acid_link_ev_t ev;
    switch (type) {
    case PL_PROJ_CTL:
        if (len == 1 && (p[0] == PL_PROJ_INIT || p[0] == PL_PROJ_BEGIN)) {
            reset_live(h);
        }
        break;
    case PL_SET:
        if (len == sizeof(pl_set_t)) {
            pl_set_t s;
            memcpy(&s, p, sizeof s);
            acid_link_panel_set(&h->link, &h->synth, s.page, s.enc, s.value, &ev);
        }
        break;
    case PL_VOICE_ROUTE:
        if (len == 3) {
            acid_synth_set_route(&h->synth, p[0], p[1], p[2]);
        }
        break;
    case PL_CUSTOM_EDIT:
        if (len == sizeof(pl_custom_edit_t)) {
            pl_custom_edit_t e;
            memcpy(&e, p, sizeof e);
            int pg = e.pe == PL_NONE ? ACID_CUSTOM_NONE : (e.pe >> 4);
            acid_link_custom_edit(&h->link, e.up, e.enc, e.idx, pg, e.pe & 15, e.lo, e.hi);
        }
        break;
    case PL_MOD_EDIT:
        if (len == sizeof(pl_mod_edit_t)) {
            pl_mod_edit_t me;
            memcpy(&me, p, sizeof me);
            acid_link_mod_edit(&h->link, &h->synth, me.mod, me.idx, me.page, me.enc);
        }
        break;
    case PL_GRIDS_PAT:
        if (len == sizeof(pl_grids_pat_frame_t)) {
            pl_grids_pat_frame_t fr;
            memcpy(&fr, p, sizeof fr);
            pl_grids_user_set(h->gpat, fr.slot, &fr.pat);
        }
        break;
    case PL_WAVE:
        if (len == sizeof(pl_wave_frame_t)) {
            pl_wave_frame_t fr;
            memcpy(&fr, p, sizeof fr);
            acid_draw_set(&h->draw, fr.slot, fr.pt, fr.used);
        }
        break;
    case PL_SEQ_BPM:
        if (len == 1) acid_seq_set_bpm(&h->seq, p[0]);
        break;
    case PL_SEQ_OCT:
        if (len == 3) acid_seq_set_oct(&h->seq, p[0], p[1], p[2] - 2);
        break;
    case PL_SEQ_SCALE:
        if (len == 3) acid_seq_set_scale(&h->seq, p[0], p[1], p[2]);
        break;
    case PL_SEQ_LEN:
        if (len == 3) acid_seq_set_len(&h->seq, p[0], p[1], p[2] ? p[2] : 256);
        break;
    case PL_SEQ_DIV:
        if (len == 3) acid_seq_set_div(&h->seq, p[0], p[1], p[2]);
        break;
    case PL_SEQ_PAT_CHUNK:
        if (len == sizeof(pl_seq_chunk_t)) {
            pl_seq_chunk_t c;
            memcpy(&c, p, sizeof c);
            for (int i = 0; i < PL_SEQ_CHUNK_STEPS; i++) {
                acid_seq_set_step(&h->seq, c.synth, c.pat, c.offset + i, c.steps[i]);
            }
        }
        break;
    case PL_SEQ_LOCK:
        if (len == 5) acid_seq_set_lock(&h->seq, p[0], p[1], p[2], p[3], p[4]);
        break;
    case PL_SEQ_ROW:
        if (len == 3 + PL_SEQ_CELLS) acid_seq_set_row(&h->seq, p[0], p[1], p + 2, p[2 + PL_SEQ_CELLS]);
        break;
    case PL_SEQ_CTRL:
        if (len == 3) {
            acid_seq_set_edit(&h->seq, p[0], p[2]);
            if (p[1] != PL_SEQ_KEEP) {
                acid_synth_seq_run(&h->synth, p[0], p[1]);
            }
        }
        break;
    case PL_DSEQ_STEP:
        if (len == 4) acid_dseq_set_step(&h->dseq, p[0], p[1], p[2], p[3]);
        break;
    case PL_DSEQ_PAT_DRUM:
        if (len == sizeof(pl_dseq_pat_drum_t)) {
            pl_dseq_pat_drum_t f;
            memcpy(&f, p, sizeof f);
            acid_dseq_set_pat_drum(&h->dseq, f.pat, f.drum, f.steps);
        }
        break;
    case PL_DSEQ_ROW:
        if (len == 2 + PL_DSEQ_CELLS) acid_dseq_set_row(&h->dseq, p[0], p + 1, p[1 + PL_DSEQ_CELLS]);
        break;
    case PL_DSEQ_CTRL:
        if (len == 5) {
            if (p[3] > 0) acid_dseq_set_cfg(&h->dseq, p[2], p[3], p[4] & 0x0F, (p[4] >> 4) & 0x03);
            acid_dseq_set_edit(&h->dseq, p[1]);
            if (p[0] != PL_SEQ_KEEP) acid_dseq_run(&h->dseq, p[0] ? 1 : 0, 0);
        }
        break;
    case PL_SCENE_DATA:
        if (len == sizeof(pl_scene_data_t)) {
            pl_scene_data_t sd;
            memcpy(&sd, p, sizeof sd);
            if (sd.idx < ACID_SCENES) {
                if (sd.used) {
                    h->scene.used |= (uint8_t)(1u << sd.idx);
                    for (int pg = 0; pg < ACID_PAGES; pg++) {
                        h->scene.knob[sd.idx][pg][0] = 0;
                        for (int enc = 1; enc < ACID_KNOBS; enc++) {
                            h->scene.knob[sd.idx][pg][enc] = sd.knob[pg][enc - 1];
                        }
                    }
                    memset(h->scene.user[sd.idx], 0, sizeof h->scene.user[sd.idx]);
                    for (int enc = 1; enc < ACID_KNOBS; enc++) {
                        h->scene.user[sd.idx][0][enc] = sd.user0[enc - 1];
                    }
                } else {
                    h->scene.used &= (uint8_t)~(1u << sd.idx);
                }
            }
        }
        break;
    default:
        break;
    }
}

TEST(test_patch_capture_validate_and_cross_voice)
{
    static pl_model_t m;
    pl_patch_t pt;
    pl_model_init(&m);
    CHECK(!pl_patch_capture(&pt, &m, 0)); // no snapshot yet
    m.have = 1;

    CHECK(!pl_patch_capture(&pt, &m, -1));
    CHECK(!pl_patch_capture(&pt, &m, 4));

    // OFF (29) теперь доступен на любом голосе и сохраняется патчем.
    m.raw[PL_PAGE_LAYER1][1] = PL_TYPE_OFF;
    CHECK(pl_patch_capture(&pt, &m, 2) && pt.type == PL_TYPE_OFF);
    CHECK(pl_patch_valid(&pt));
    CHECK(memcmp(pt.magic, "PT1\x03", 4) == 0);
    for (int v = 0; v < 4; v++) CHECK(pl_patch_can_load(&pt, v));

    // V1 с 303/Plaits и glide=3
    m.raw[PL_PAGE_SYNTH1][1] = 4;
    for (int e = 2; e < PL_KNOBS; e++) m.raw[PL_PAGE_SYNTH1][e] = (uint8_t)(20 + e);
    m.pitch[1] = 3;
    CHECK(pl_patch_capture(&pt, &m, 0));
    CHECK(pl_patch_valid(&pt));
    CHECK(pt.used == 1 && pt.type == 4 && pt.glide == 3);

    // Испорченный CRC32 отвергается
    pt.sound[5] ^= 0x55;
    CHECK(!pl_patch_valid(&pt));
    CHECK(!pl_patch_can_load(&pt, 0));
    pt.sound[5] ^= 0x55;
    CHECK(pl_patch_valid(&pt));
    pt.magic[3] = 1; // прежний PT1\x01 отвергается
    CHECK(!pl_patch_valid(&pt));
    pt.magic[3] = 3;
    CHECK(pl_patch_valid(&pt));

    // Совместимость V1 -> V2 -> V3 -> V4
    for (int v = 0; v < 4; v++) {
        CHECK(pl_patch_can_load(&pt, v));
    }
    m.pitch[2] = 1;
    m.pitch[3] = 2;
    CHECK(pl_patch_apply_model(&m, &pt, 1)); // V2: применяет sound + pitch[2]
    CHECK(m.raw[PL_PAGE_SYNTH1 + 1][1] == 4);
    CHECK(m.raw[PL_PAGE_SYNTH1 + 1][5] == 25);
    CHECK(m.pitch[2] == 3);

    CHECK(pl_patch_apply_model(&m, &pt, 2)); // V3: применяет sound, pitch не трогает
    CHECK(m.raw[PL_PAGE_LAYER1][1] == 4 && m.raw[PL_PAGE_LAYER1][7] == 27);
    CHECK(m.pitch[3] == 2);

    // Патч типа PETRI загружается на любой голос V1..V4.
    m.raw[PL_PAGE_SYNTH1 + 1][1] = PL_TYPE_PETRI;
    CHECK(pl_patch_capture(&pt, &m, 1));
    CHECK(pl_patch_valid(&pt));
    for (int v = 0; v < 4; v++) CHECK(pl_patch_can_load(&pt, v));
    CHECK(pl_patch_apply_model(&m, &pt, 2));
    CHECK(m.raw[PL_PAGE_LAYER1][1] == PL_TYPE_PETRI);
}

TEST(test_proj_blob_roundtrip_and_init)
{
    static pl_model_t src, dst;
    static pl_proj_blob_t blob;
    pl_model_init(&src);
    pl_proj_init_model(&src);
    CHECK(src.seq[0].len[0] == 16);

    src.have = 1;
    src.raw[0][1] = 111;
    src.raw[PL_PAGE_SYNTH1][1] = 8;
    src.raw[PL_PAGE_SYNTH1][2] = 73;
    src.reverb[3] = 91;
    src.pitch[2] = 4;
    src.route[2] = (pl_voice_route_t){PL_ROUTE_POLY, 0};
    src.route[3] = (pl_voice_route_t){PL_ROUTE_DUO, 1};
    src.user_t[0][2][0] = (pl_target_t){(6 << 4 | 2), 10, 110};
    src.user_val[0][2] = 66;
    src.mod_knob[1][1] = 3;
    src.mod_t[1][0] = (pl_mod_target_t){6, 2};
    src.mod_draw[2][7] = 201;
    src.mod_draw_used = 1;
    src.gpat[2].len = 12;
    src.gpat[2].lv[5] = 200;
    src.seq_have = 0x0F;
    src.seq[0].bpm = 138;
    src.seq[2].pat[0][1] = 5 | PL_SEQ_ACC;
    src.seq[2].run = 1;
    pl_model_seq_lock(&src, 2, 0, 1, 2, 100);
    src.scene.used = 1u << 1;
    src.scene_knob[1][8][3] = 55;
    src.scene_user0[1][2] = 66;
    src.dseq.len[3] = 12;
    src.dseq.div[3] = ACID_SEQ_DIV_8T;
    src.dseq.swing[3] = 2;
    src.dseq.pat[3][7][2] = pl_dseq_make_step(PL_DSEQ_ACCENT, 1, 2);
    src.dseq.cell[4][5] = 3;
    src.dseq.rep[4] = 2;
    src.dseq.run = 1;
    src.dseq.edit = 3;

    CHECK(pl_proj_capture(&blob, &src));
    CHECK(pl_proj_valid(&blob));

    blob.raw[0][1] ^= 1;
    CHECK(!pl_proj_valid(&blob));
    blob.raw[0][1] ^= 1;
    CHECK(pl_proj_valid(&blob));

    pl_model_init(&dst);
    CHECK(pl_proj_apply_model(&dst, &blob));
    CHECK(dst.have);
    CHECK(dst.raw[0][1] == 111 && dst.raw[PL_PAGE_SYNTH1][2] == 73);
    CHECK(dst.reverb[3] == 91 && dst.pitch[2] == 4);
    CHECK(dst.route[2].mode == PL_ROUTE_POLY && dst.route[2].target == 0);
    CHECK(dst.route[3].mode == PL_ROUTE_DUO && dst.route[3].target == 1);
    CHECK(dst.user_t[0][2][0].pe == (6 << 4 | 2) && dst.user_val[0][2] == 66);
    CHECK(dst.mod_knob[1][1] == 3 && dst.mod_t[1][0].page == 6 && dst.mod_t[1][0].enc == 2);
    CHECK(dst.mod_draw[2][7] == 201 && dst.mod_draw_used == 1 && (dst.mod_draw_have & (1 << 2)));
    CHECK(dst.gpat[2].len == 12 && dst.gpat[2].lv[5] == 200);
    CHECK(dst.seq[0].bpm == 138 && dst.seq[2].pat[0][1] == (5 | PL_SEQ_ACC) && dst.seq[2].run == 1);
    CHECK(pl_model_seq_lock_value(&dst, 2, 0, 1, 2) == 100);
    CHECK(dst.scene.used == (1u << 1) && dst.scene_knob[1][8][3] == 55 && dst.scene_user0[1][2] == 66);
    CHECK(dst.dseq_have && dst.dseq.len[3] == 12 && dst.dseq.div[3] == ACID_SEQ_DIV_8T && dst.dseq.swing[3] == 2);
    CHECK(dst.dseq.pat[3][7][2] == pl_dseq_make_step(PL_DSEQ_ACCENT, 1, 2));
    CHECK(dst.dseq.cell[4][5] == 3 && dst.dseq.rep[4] == 2 && dst.dseq.run == 1 && dst.dseq.edit == 3);

    // Снимок загруженного проекта совпадает с сохранённым: иначе pstore_proj_dirty считал бы слот
    // изменённым сразу после загрузки и предлагал SAVE FIRST на каждый тап.
    static pl_proj_blob_t again;
    CHECK(pl_proj_capture(&again, &dst));
    CHECK(again.crc32 == blob.crc32);

    pl_proj_init_model(&dst);
    CHECK(dst.have);
    CHECK(dst.raw[PL_PAGE_LAYER1][1] == PL_TYPE_OFF);
    CHECK(dst.route[0].mode == PL_ROUTE_OWN && dst.route[1].mode == PL_ROUTE_OWN);
    CHECK(dst.route[2].mode == PL_ROUTE_LAYER && dst.route[2].target == 0);
    CHECK(dst.route[3].mode == PL_ROUTE_LAYER && dst.route[3].target == 1);
    CHECK(dst.scene.used == 0);
    CHECK(dst.mod_draw_used == 0 && (dst.mod_draw_have & (1 << 2)));
    CHECK(dst.seq[0].bpm == 120 && dst.seq[2].run == 0);
    CHECK(dst.dseq_have && dst.dseq.len[0] == 16 && dst.dseq.run == 0 && dst.dseq.cell[0][0] == PL_SEQ_EMPTY);
}

TEST(test_proj_sync_end_to_end_live_synth)
{
    static pl_model_t src;
    static pl_proj_blob_t blob;
    static harness_t live;
    pl_model_init(&src);
    src.have = 1;
    src.seq_have = 0x0F;
    src.user_have = 1;
    src.mod_have = 0x0F;
    src.gpat_have = 0x0F;

    // Голоса V1..V4 и маршруты
    src.raw[PL_PAGE_SYNTH1][1] = 0; // 303
    src.raw[PL_PAGE_SYNTH1][2] = 84;
    src.raw[PL_PAGE_SYNTH1][3] = 95;
    src.raw[PL_PAGE_SYNTH1 + 1][1] = 7; // Plaits
    src.raw[PL_PAGE_SYNTH1 + 1][2] = 52;
    src.raw[PL_PAGE_LAYER1][1] = 10; // V3 Plaits OWN_TRACK
    src.raw[PL_PAGE_LAYER1][2] = 61;
    src.raw[PL_PAGE_LAYER1 + 1][1] = PL_TYPE_OFF; // V4 выключен
    src.route[2] = (pl_voice_route_t){ACID_ROUTE_OWN, 2};
    src.route[3] = (pl_voice_route_t){ACID_ROUTE_DUO, 0};

    // FX, TONAL, Reverb, Pitch
    src.raw[0][1] = 115;
    src.raw[8][6] = 2;
    src.raw[9][2] = 3;
    src.reverb[4] = 88;
    src.pitch[1] = 2;
    src.shape[0][SH_FILTER] = SH_DIODE;
    src.shape[1][SH_OCT] = 65;
    src.shape[2][SH_FINE] = 71;

    // MACRO: 1 алиас и 1 макрос
    src.user_t[0][2][0] = (pl_target_t){(6 << 4 | 3), 0, 127};
    src.user_t[0][3][0] = (pl_target_t){(7 << 4 | 2), 20, 100};
    src.user_t[0][3][1] = (pl_target_t){(8 << 4 | 13), 10, 90};
    src.user_val[0][3] = 80;

    // MOD 0
    src.mod_knob[0][1] = ACID_SHAPE_ENV;
    src.mod_knob[0][2] = 44;
    src.mod_knob[0][4] = 5;
    src.mod_knob[0][8] = 110;
    src.mod_knob[0][9] = 90;
    src.mod_t[0][0] = (pl_mod_target_t){6, 2};
    src.mod_draw_used = 1;
    src.mod_draw[2][3] = 222;

    // Grids U2
    src.gpat[1].grid = PL_GRIDS_12T;
    src.gpat[1].len = 12;
    src.gpat[1].lv[3] = PL_GRIDS_LV_ACC;

    // Секвенсер V1 и V3
    for (int s = 0; s < PL_SEQ_SYNTHS; s++) {
        src.seq[s].synth = (uint8_t)s;
        src.seq[s].bpm = 136;
        for (int p = 0; p < PL_SEQ_PATS; p++) {
            src.seq[s].len[p] = 16;
            src.seq[s].oct[p] = 2;
            memset(src.seq[s].pat[p], PL_SEQ_REST, PL_SEQ_STEPS);
        }
        memset(src.seq[s].cell, PL_SEQ_EMPTY, sizeof src.seq[s].cell);
        memset(src.seq[s].rep, 1, sizeof src.seq[s].rep);
    }
    src.seq[0].pat[1][0] = 3 | PL_SEQ_ACC;
    src.seq[0].len[1] = 24;
    src.seq[0].div[1] = ACID_SEQ_DIV_8;
    src.seq[0].oct[1] = 3; // +1
    src.seq[0].scale[1] = 2;
    src.seq[0].edit = 1;
    src.seq[0].run = 1;
    src.seq[0].cell[0][0] = 1;
    src.seq[0].rep[0] = 4;
    src.seq[2].pat[0][70] = 7 | PL_SEQ_UP; // второй chunk
    src.seq[2].len[0] = 96;
    src.seq[2].run = 1;
    pl_model_seq_lock(&src, 0, 1, 0, 2, 105);

    // Секвенсер ударки
    src.dseq.len[1] = 24;
    src.dseq.div[1] = ACID_SEQ_DIV_8T;
    src.dseq.swing[1] = 2;
    src.dseq.pat[1][0][0] = pl_dseq_make_step(PL_DSEQ_ACCENT, 0, 1);
    src.dseq.pat[1][3][5] = pl_dseq_make_step(PL_DSEQ_HIT, 1, 0);
    src.dseq.cell[2][0] = 1;
    src.dseq.rep[2] = 3;
    src.dseq.run = 1;
    src.dseq.edit = 1;

    // Сцена 1
    src.scene.used = 1u << 1;
    memset(src.scene_knob[1], 0xFF, sizeof src.scene_knob[1]);
    src.scene_knob[1][6][0] = 4;   // page 6, enc 1
    src.scene_knob[1][6][1] = 77;  // page 6, enc 2
    src.scene_user0[1][2] = 55;    // USER 1 enc 3

    CHECK(pl_proj_capture(&blob, &src));
    CHECK(pl_proj_valid(&blob));

    // Прогоняем paced sync в живые структуры синта
    reset_live(&live);
    static pl_proj_sync_t sync;
    pl_proj_sync_start(&sync, &blob);
    CHECK(pl_proj_sync_active(&sync));

    live.max_per_step = 0;
    while (pl_proj_sync_active(&sync)) {
        step_nf = 0;
        int n = pl_proj_sync_step(&sync, collect_cb, NULL);
        CHECK(n == step_nf);
        CHECK(n <= PL_PROJ_SYNC_MAX_PER_STEP);
        if (n > live.max_per_step) live.max_per_step = n;
        if (live.n_steps == 0) {
            CHECK(n == 1 && step_frames[0].type == PL_PROJ_CTL && step_frames[0].len == 1 &&
                  step_frames[0].payload[0] == PL_PROJ_BEGIN);
            live.begin_count++;
            live.begin_alone = 1;
        }
        for (int i = 0; i < step_nf; i++) {
            if (live.n_steps > 0 && step_frames[i].type == PL_PROJ_CTL && step_frames[i].len == 1 &&
                step_frames[i].payload[0] == PL_PROJ_END) {
                live.end_count++;
                live.end_alone = (step_nf == 1);
            }
            feed_frame(&live, step_frames[i].type, step_frames[i].payload, step_frames[i].len);
        }
        live.n_steps++;
        CHECK(live.n_steps < 500);
    }
    acid_link_ev_t ev;
    for (int i = 0; i < 64; i++) {
        acid_link_step(&live.link, &live.synth, &ev);
    }

    CHECK(live.begin_count == 1 && live.begin_alone == 1);
    CHECK(live.end_count == 1 && live.end_alone == 1);
    CHECK(live.max_per_step <= PL_PROJ_SYNC_MAX_PER_STEP);

    CHECK(acid_synth_user_knob(&live.synth, 0, 1) == 115);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_SYNTH1, 1) == 0);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_SYNTH1, 2) == 84);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_SYNTH1 + 1, 1) == 7);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_SYNTH1 + 1, 2) == 52);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_LAYER1, 1) == 10);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_LAYER1, 2) == 61);
    CHECK(acid_synth_user_knob(&live.synth, PL_PAGE_LAYER1 + 1, 1) == PL_TYPE_OFF);
    CHECK(acid_synth_route(&live.synth, 0) == ACID_ROUTE_OWN && acid_synth_route_target(&live.synth, 0) == 0);
    CHECK(acid_synth_route(&live.synth, 2) == ACID_ROUTE_OWN && acid_synth_route_target(&live.synth, 2) == 2);
    CHECK(acid_synth_route(&live.synth, 3) == ACID_ROUTE_DUO && acid_synth_route_target(&live.synth, 3) == 0);
    CHECK(acid_synth_knob(&live.synth, ACID_PAGE_REVERB, 4) == 88);
    CHECK(acid_synth_knob(&live.synth, ACID_PAGE_PITCH, 1) == 2);
    CHECK(acid_synth_knob(&live.synth, PL_SHAPE1, SH_FILTER) == SH_DIODE);
    CHECK(acid_synth_knob(&live.synth, PL_SHAPE1 + 1, SH_OCT) == 65);
    CHECK(acid_synth_knob(&live.synth, PL_SHAPE1 + 2, SH_FINE) == 71);

    CHECK(acid_custom_is_alias(&live.custom, 0, 2));
    CHECK(!acid_custom_is_alias(&live.custom, 0, 3));
    CHECK(live.custom.val[0][3] == 80);

    CHECK(acid_mod_knob(&live.mod, 0, ACID_MOD_SHAPE) == ACID_SHAPE_ENV);
    CHECK(acid_mod_knob(&live.mod, 0, ACID_MOD_DEPTH1) == 90);
    CHECK(live.mod.m[0].t[0].page == 6 && live.mod.m[0].t[0].enc == 2);
    CHECK(live.draw.used && live.draw.pt[2][3] == 222);

    CHECK(live.gpat[1].grid == PL_GRIDS_12T && live.gpat[1].len == 12 && live.gpat[1].lv[3] == PL_GRIDS_LV_ACC);

    CHECK(live.seq.bpm == 136);
    CHECK(live.seq.t[0].pat[1][0] == (3 | ACID_SEQ_ACC));
    CHECK(live.seq.t[0].len[1] == 24 && live.seq.t[0].div[1] == ACID_SEQ_DIV_8);
    CHECK(live.seq.t[0].oct[1] == 1 && live.seq.t[0].scale[1] == 2);
    CHECK(live.seq.t[0].edit == 1 && live.seq.t[0].run == 1 && live.seq.t[1].run == 0);
    CHECK(live.seq.t[0].cell[0][0] == 1 && live.seq.t[0].rep[0] == 4);
    CHECK(live.seq.t[2].pat[0][70] == (7 | ACID_SEQ_UP) && live.seq.t[2].len[0] == 96 && live.seq.t[2].run == 1);
    acid_seq_lock_t locks[ACID_SEQ_LOCKS_PER_STEP];
    CHECK(acid_seq_step_locks(&live.seq, 0, 1, 0, locks) == 1 && locks[0].enc == 2 && locks[0].val == 105);

    CHECK(live.dseq.len[1] == 24 && live.dseq.div[1] == ACID_SEQ_DIV_8T && live.dseq.swing[1] == 2);
    CHECK(live.dseq.pat[1][0][0] == pl_dseq_make_step(PL_DSEQ_ACCENT, 0, 1));
    CHECK(live.dseq.pat[1][3][5] == pl_dseq_make_step(PL_DSEQ_HIT, 1, 0));
    CHECK(live.dseq.cell[2][0] == 1 && live.dseq.rep[2] == 3);
    CHECK(live.dseq.run == 1 && live.dseq.edit == 1);

    CHECK((live.scene.used & (1u << 1)) != 0);
    CHECK(live.scene.knob[1][6][1] == 4 && live.scene.knob[1][6][2] == 77);
    CHECK(live.scene.user[1][0][3] == 55);
}

// Маршрут LAYER на голос выше по номеру, который сам становится OWN: применяем и шлём OWN первым.
TEST(test_proj_routes_target_above_apply_own_first)
{
    static pl_model_t src, dst;
    static pl_proj_blob_t blob;
    pl_model_init(&src);
    src.have = 1;
    src.route[0] = (pl_voice_route_t){PL_ROUTE_LAYER, 2}; // V1 LAYER -> V3
    src.route[2] = (pl_voice_route_t){PL_ROUTE_OWN, 2};   // V3 OWN
    CHECK(pl_proj_capture(&blob, &src));
    CHECK(pl_proj_valid(&blob));

    pl_model_init(&dst);
    CHECK(pl_proj_apply_model(&dst, &blob));
    CHECK(dst.route[0].mode == PL_ROUTE_LAYER && dst.route[0].target == 2);
    CHECK(dst.route[2].mode == PL_ROUTE_OWN && dst.route[2].target == 2);

    // Живой синт по умолчанию: V3 = LAYER -> V1; сначала V3 должен стать OWN, потом V1 -> V3.
    static harness_t live;
    reset_live(&live);
    CHECK(acid_synth_route(&live.synth, 2) == ACID_ROUTE_LAYER && acid_synth_route_target(&live.synth, 2) == 0);
    static pl_proj_sync_t sync;
    pl_proj_sync_start(&sync, &blob);
    CHECK(pl_proj_sync_active(&sync));
    live.max_per_step = 0;
    while (pl_proj_sync_active(&sync)) {
        step_nf = 0;
        int n = pl_proj_sync_step(&sync, collect_cb, NULL);
        CHECK(n == step_nf);
        CHECK(n <= PL_PROJ_SYNC_MAX_PER_STEP);
        if (n > live.max_per_step) live.max_per_step = n;
        for (int i = 0; i < step_nf; i++) {
            feed_frame(&live, step_frames[i].type, step_frames[i].payload, step_frames[i].len);
        }
        live.n_steps++;
        CHECK(live.n_steps < 500);
    }
    CHECK(acid_synth_route(&live.synth, 0) == ACID_ROUTE_LAYER && acid_synth_route_target(&live.synth, 0) == 2);
    CHECK(acid_synth_route(&live.synth, 2) == ACID_ROUTE_OWN && acid_synth_route_target(&live.synth, 2) == 2);
}

TEST(test_kit_capture_validate_apply_and_summary)
{
    static pl_model_t m, d;
    pl_kit_t k;
    pl_model_init(&m);
    CHECK(!pl_kit_capture(&k, &m)); // снимка ещё нет
    m.have = 1;
    for (int p = 1; p <= 5; p++) {
        for (int e = 0; e < PL_KNOBS; e++) {
            m.raw[p][e] = (uint8_t)(p * 16 + e);
        }
    }
    for (int e = 5; e <= 8; e++) m.raw[0][e] = (uint8_t)(60 + e);
    m.raw[8][5] = 77;
    m.reverb[5] = 88;

    CHECK(pl_kit_capture(&k, &m));
    CHECK(pl_kit_valid(&k));
    CHECK(memcmp(k.magic, "KT1\x02", 4) == 0);
    k.magic[3] = 1;
    CHECK(!pl_kit_valid(&k)); // прежний KT1\x01 отвергается
    k.magic[3] = 2;
    CHECK(pl_kit_valid(&k));
    CHECK(k.used == 1);
    CHECK(k.pages[0][2] == (uint8_t)(16 + 2));
    CHECK(k.pages[4][15] == (uint8_t)(80 + 15));
    CHECK(k.mix[0] == 65 && k.mix[3] == 68);
    CHECK(k.fx_send == 77 && k.rv_send == 88);

    // Порча CRC32 отвергается.
    k.pages[2][7] ^= 0x40;
    CHECK(!pl_kit_valid(&k));
    k.pages[2][7] ^= 0x40;
    CHECK(pl_kit_valid(&k));

    pl_model_init(&d);
    CHECK(pl_kit_apply_model(&d, &k));
    CHECK(d.raw[1][2] == k.pages[0][2] && d.held[1][2] == 1);
    CHECK(d.raw[3][2] == k.pages[2][2] && d.held[3][2] == 1);
    CHECK(d.raw[0][5] == k.mix[0] && d.held[0][8] == 1 && d.raw[0][8] == k.mix[3]);
    CHECK(d.raw[8][5] == 77 && d.held[8][5] == 1);
    CHECK(d.reverb[5] == 88 && d.reverb_held[5] == 1);
    CHECK(d.raw[2][14] == 0); // у CYMBALS нет подписи на энкодере 15

    char sub[16];
    CHECK(!strcmp(pl_kit_summary(0, 1, 2, sub), "ANL/SQR/FM"));
    CHECK(!strcmp(pl_kit_summary(7, 4, 9, sub), "ANL/NSE/ANL")); // вне 0..4 - ANL
    CHECK(pl_kit_summary(0, 1, 2, sub) == sub);
}

TEST(test_kit_sync_live_keeps_modulation)
{
    static pl_model_t src;
    static harness_t live;
    static pl_kit_t kit;
    static pl_kit_sync_t sync;
    reset_live(&live);

    // Базы ручек и две цели M1: бочка (1, 2) и томы (3, 2).
    acid_synth_set_knob(&live.synth, 1, 2, 40);
    acid_synth_set_knob(&live.synth, 3, 2, 50);
    CHECK(acid_mod_target(&live.mod, 0, 0, 1, 2));
    CHECK(acid_mod_target(&live.mod, 0, 1, 3, 2));
    CHECK(acid_mod_set(&live.mod, 0, ACID_MOD_DEPTH1, 84));
    CHECK(acid_mod_set(&live.mod, 0, ACID_MOD_DEPTH1 + 1, 84));
    for (int i = 0; i < 16; i++) {
        acid_mod_step(&live.mod, &live.synth, 64);
    }
    CHECK(live.synth.mod_mask[1] & (1u << 2));
    CHECK(live.synth.mod_mask[3] & (1u << 2));
    CHECK(live.synth.mod_base[1][2] == 40);
    CHECK(live.synth.mod_base[3][2] == 50);
    uint16_t mask1 = live.synth.mod_mask[1], mask3 = live.synth.mod_mask[3];

    pl_model_init(&src);
    src.have = 1;
    for (int p = 1; p <= 5; p++) {
        for (int e = 0; e < PL_KNOBS; e++) {
            src.raw[p][e] = (uint8_t)(20 + p * 10 + e);
        }
    }
    src.raw[3][1] = 2; // модель перкуссии - список 0..4
    src.raw[4][1] = 1;
    src.raw[5][1] = 3;
    src.raw[1][2] = 100;
    src.raw[3][2] = 110;
    for (int e = 5; e <= 8; e++) src.raw[0][e] = (uint8_t)(70 + e);
    src.raw[8][5] = 93;
    src.reverb[5] = 81;
    CHECK(pl_kit_capture(&kit, &src));
    CHECK(pl_kit_valid(&kit));

    pl_kit_sync_start(&sync, &kit);
    CHECK(pl_kit_sync_active(&sync));
    int steps = 0, maxn = 0;
    while (pl_kit_sync_active(&sync)) {
        step_nf = 0;
        int n = pl_kit_sync_step(&sync, collect_cb, NULL);
        CHECK(n == step_nf);
        CHECK(n <= PL_PROJ_SYNC_MAX_PER_STEP);
        if (n > maxn) maxn = n;
        for (int i = 0; i < step_nf; i++) {
            CHECK(step_frames[i].type == PL_SET);
            feed_frame(&live, step_frames[i].type, step_frames[i].payload, step_frames[i].len);
        }
        steps++;
        CHECK(steps < 200);
    }
    CHECK(steps > 0 && maxn <= PL_PROJ_SYNC_MAX_PER_STEP);
    CHECK(!pl_kit_sync_active(&sync));

    // Все ручки набора 1..5 доехали до синта.
    for (int p = 1; p <= 5; p++) {
        for (int e = 1; e <= 15; e++) {
            if (pl_knob_label(p, e, kit.pages[p - 1]) &&
                pl_pick_kind(p, e, kit.pages[p - 1]) != PL_PICK_TRIGGER) {
                CHECK(acid_synth_user_knob(&live.synth, p, e) == kit.pages[p - 1][e]);
            }
        }
    }
    for (int e = 5; e <= 8; e++) {
        CHECK(acid_synth_user_knob(&live.synth, 0, e) == kit.mix[e - 5]);
    }
    CHECK(acid_synth_user_knob(&live.synth, 8, 5) == kit.fx_send);
    CHECK(acid_synth_user_knob(&live.synth, ACID_PAGE_REVERB, 5) == kit.rv_send);

    // Модуляция не сломалась: маска цела, базы обновились, цели на месте.
    CHECK(live.synth.mod_mask[1] == mask1 && live.synth.mod_mask[3] == mask3);
    CHECK(live.synth.mod_mask[1] & (1u << 2));
    CHECK(live.synth.mod_mask[3] & (1u << 2));
    CHECK(live.synth.mod_base[1][2] == 100);
    CHECK(live.synth.mod_base[3][2] == 110);
    CHECK(live.mod.m[0].t[0].page == 1 && live.mod.m[0].t[0].enc == 2);
    CHECK(live.mod.m[0].t[1].page == 3 && live.mod.m[0].t[1].enc == 2);
}

TEST(test_proj_old_versions_rejected)
{
    static pl_model_t m;
    static pl_proj_blob_t blob;
    pl_model_init(&m);
    m.have = 1;
    m.raw[0][1] = 111;
    m.raw[PL_PAGE_LAYER1][1] = PL_TYPE_POLY_EP;
    m.route[2] = (pl_voice_route_t){PL_ROUTE_POLY, 0};
    m.reverb[5] = 91;
    m.reverb[8] = 55;
    CHECK(pl_proj_capture(&blob, &m));
    CHECK(pl_proj_valid(&blob));
    CHECK(memcmp(blob.magic, "PJ1\x06", 4) == 0);
    // Проект в нынешнем формате разворачивается целиком, старые версии PJ1 отвергаются.
    static pl_proj_blob_t again;
    again = blob;
    CHECK(pl_proj_unpack(&again));
    for (int ver = 1; ver <= 4; ver++) {
        again = blob;
        again.magic[3] = (uint8_t)ver;
        CHECK(!pl_proj_unpack(&again));
    }
    again = blob;
    again.crc32 ^= 1;
    CHECK(!pl_proj_unpack(&again));
    again = blob;
    static pl_model_t dst;
    pl_model_init(&dst);
    CHECK(pl_proj_apply_model(&dst, &again));
    CHECK(dst.raw[PL_PAGE_LAYER1][1] == PL_TYPE_POLY_EP);
    CHECK(dst.route[2].mode == PL_ROUTE_POLY && dst.route[2].target == 0);
    CHECK(dst.reverb[5] == 91 && dst.reverb[8] == 55);
}

int main(void)
{
    RUN(test_proj_old_versions_rejected);
    RUN(test_patch_capture_validate_and_cross_voice);
    RUN(test_proj_blob_roundtrip_and_init);
    RUN(test_proj_sync_end_to_end_live_synth);
    RUN(test_proj_routes_target_above_apply_own_first);
    RUN(test_kit_capture_validate_apply_and_summary);
    RUN(test_kit_sync_live_keeps_modulation);
    TEST_MAIN_END();
}
