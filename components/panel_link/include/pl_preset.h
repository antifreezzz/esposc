#pragma once
#include <stddef.h>
#include <stdint.h>

#include "pl_model.h"

// Пресеты голосов (патчи U01..U16) и проекты целиком (P01..P16 + INIT) для панели с флэш-хранением.

#define PL_PATCH_SLOTS 16
#define PL_PROJ_SLOTS 16
#define PL_PROJ_SYNC_MAX_PER_STEP 8
#define PL_KIT_SLOTS 16

uint32_t pl_crc32(const void *data, size_t len);

typedef struct {
    uint8_t magic[4];        // {'P','T','1',1}
    uint8_t used;            // 1 - занят
    uint8_t type;            // 0..25 (PL_TYPE_PETRI = 25)
    uint8_t sound[PL_KNOBS]; // ручки страницы голоса [0..15]
    uint8_t glide;           // pitch[1] / pitch[2] для V1/V2
    uint8_t pad;
    uint32_t crc32;          // CRC32 по байтам до поля crc32
} pl_patch_t;

int pl_patch_capture(pl_patch_t *out, const pl_model_t *m, int voice);
int pl_patch_valid(const pl_patch_t *p);
int pl_patch_can_load(const pl_patch_t *p, int voice);
int pl_patch_apply_model(pl_model_t *m, const pl_patch_t *p, int voice);

typedef struct {
    uint8_t step, enc, val;
} pl_proj_lock_t;

typedef struct {
    uint8_t magic[4]; // {'P','J','1',2}
    uint8_t used;     // 1 - занят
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
    uint8_t mod_draw[PL_WAVE_SLOTS][PL_WAVE_POINTS]; // свои формы MOD1..4
    uint8_t mod_draw_used;                           // форму правил пользователь
    pl_dseq_dump_t dseq;
    uint8_t wt[PL_WT_CELLS][PL_WT_POINTS];           // 2D-вейвтейбл 4x4 (DRAW)
    uint32_t crc32;
} pl_proj_blob_t;

int pl_proj_capture(pl_proj_blob_t *out, const pl_model_t *m);
int pl_proj_valid(const pl_proj_blob_t *b);
// Проект в нынешнем формате; PJ1\x01..PJ1\x03 поднимаются на месте до PJ1\x04. 1 - годен.
int pl_proj_unpack(pl_proj_blob_t *b);
// Где у прежних PJ1\x01..PJ1\x03 лежал crc32.
#define PL_PROJ_V1_CRC_OFF (((offsetof(pl_proj_blob_t, mod_draw) + 3u) / 4u) * 4u)
#define PL_PROJ_V2_CRC_OFF (((offsetof(pl_proj_blob_t, mod_draw) + sizeof(pl_dseq_dump_t) + 3u) / 4u) * 4u)
#define PL_PROJ_V3_CRC_OFF (((offsetof(pl_proj_blob_t, wt) + 3u) / 4u) * 4u)
int pl_proj_apply_model(pl_model_t *m, const pl_proj_blob_t *b);
void pl_proj_init_model(pl_model_t *m);

typedef void (*pl_proj_emit_fn)(uint8_t type, const void *payload, size_t len, void *ctx);

typedef struct {
    const pl_proj_blob_t *blob;
    int stage;
    int i, j, k, sub;
} pl_proj_sync_t;

void pl_proj_sync_start(pl_proj_sync_t *s, const pl_proj_blob_t *blob);
int pl_proj_sync_active(const pl_proj_sync_t *s);
int pl_proj_sync_step(pl_proj_sync_t *s, pl_proj_emit_fn emit, void *ctx);

// Наборы ударки K01..K16: страницы 1..5 (KIT, CYM, TOMS, RIM, BELL) плюс посылы MIX, FX и реверба.
typedef struct {
    uint8_t magic[4];            // {'K','T','1',1}
    uint8_t used;                // 1 - занят
    uint8_t pages[5][PL_KNOBS];  // страницы 1..5 (KIT, CYM, TOMS, RIM, BELL)
    uint8_t mix[4];              // MIX enc 5..8 (бочка, хэты, клэп, малый)
    uint8_t fx_send;             // FX enc 5 (посыл ударки в дилэй)
    uint8_t rv_send;             // REVERB enc 3 (посыл ударки в реверб)
    uint8_t pad;
    uint32_t crc32;              // CRC32 по байтам до поля crc32
} pl_kit_t;

int pl_kit_capture(pl_kit_t *out, const pl_model_t *m);
int pl_kit_valid(const pl_kit_t *k);
int pl_kit_apply_model(pl_model_t *m, const pl_kit_t *k);
const char *pl_kit_summary(uint8_t toms_m, uint8_t rim_m, uint8_t bell_m, char buf[16]);

typedef struct {
    pl_kit_t kit;
    int active, idx;
} pl_kit_sync_t;

void pl_kit_sync_start(pl_kit_sync_t *s, const pl_kit_t *k);
int pl_kit_sync_active(const pl_kit_sync_t *s);
int pl_kit_sync_step(pl_kit_sync_t *s, pl_proj_emit_fn emit, void *ctx);
