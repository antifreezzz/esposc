#include "pl_lid.h"
#include "pl_proto.h"

#include "pl_load.h"
#include "pl_log.h"

#include <string.h>

_Static_assert(sizeof(pl_lid_state_t) <= PL_PAYLOAD_MAX, "lid frame > 255");
_Static_assert(sizeof(pl_snapshot_t) <= PL_PAYLOAD_MAX, "snapshot frame > 255");
_Static_assert(sizeof(pl_snapshot2_t) <= PL_PAYLOAD_MAX, "snapshot2 frame > 255");
_Static_assert(sizeof(pl_scene_data_t) <= PL_PAYLOAD_MAX, "scene data frame > 255");
_Static_assert(sizeof(pl_dseq_meta_t) <= PL_PAYLOAD_MAX, "dseq meta frame > 255");
_Static_assert(sizeof(pl_dseq_pat_drum_t) <= PL_PAYLOAD_MAX, "dseq pattern frame > 255");
_Static_assert(sizeof(pl_dseq_pos_t) <= PL_PAYLOAD_MAX, "dseq position frame > 255");
_Static_assert(sizeof(pl_sys_info_t) <= PL_PAYLOAD_MAX, "sys info frame > 255");
_Static_assert(sizeof(pl_rec_state_t) <= PL_PAYLOAD_MAX, "rec state frame > 255");

static uint8_t crc8(uint8_t c, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int b = 0; b < 8; b++) {
            c = (uint8_t)(c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
        }
    }
    return c;
}

size_t pl_encode(uint8_t type, const void *payload, size_t len, uint8_t *out)
{
    if (len > PL_PAYLOAD_MAX) {
        return 0;
    }
    out[0] = PL_SYNC;
    out[1] = type;
    out[2] = (uint8_t)len;
    if (len) {
        memcpy(out + 3, payload, len);
    }
    out[3 + len] = crc8(0, out + 1, len + 2);
    return len + 4;
}

// Длина нагрузки по типу; -1 - не наш тип. Ложный синхробайт в мусоре отбрасывается на заголовке,
// иначе приёмник ждал бы до 255 байт «кадра» и глотал настоящие (мусор на линии, пока соседа нет).
static int payload_len(uint8_t type)
{
    switch (type) {
    case PL_SNAPSHOT: return (int)sizeof(pl_snapshot_t);
    case PL_KNOB: return (int)sizeof(pl_knob_t);
    case PL_SET: return (int)sizeof(pl_set_t);
    case PL_HELLO: return 0;
    case PL_PAGE: return 1;
    case PL_CUSTOM: return (int)sizeof(pl_custom_t);
    case PL_CUSTOM_EDIT: return (int)sizeof(pl_custom_edit_t);
    case PL_SCENE: return (int)sizeof(pl_scene_t);
    case PL_SCENE_STATE: return (int)sizeof(pl_scene_state_t);
    case PL_LOAD: return (int)sizeof(pl_load_t);
    case PL_DEMO: return 0;
    case PL_GRIDS_STEP: return 1;
    case PL_SNAPSHOT2: return (int)sizeof(pl_snapshot2_t);
    case PL_PETRI_0:
    case PL_PETRI_1:
    case PL_PETRI_2: return PL_PETRI_PART;
    case PL_PETRI_3: return PL_PETRI_PART_MAX;
    case PL_SEQ_STEP: return 4;
    case PL_SEQ_OCT: return 3;
    case PL_SEQ_ROW: return 3 + PL_SEQ_CELLS;
    case PL_SEQ_CTRL: return 3;
    case PL_SEQ_BPM: return 1;
    case PL_SEQ_POS: return (int)sizeof(pl_seq_pos_t);
    case PL_SEQ_SCALE: return 3;
    case PL_SEQ_LEN: return 3;
    case PL_SEQ_DIV: return 3;
    case PL_SEQ_META: return (int)sizeof(pl_seq_meta_t);
    case PL_SEQ_PAT_CHUNK: return (int)sizeof(pl_seq_chunk_t);
    case PL_SEQ_DUP: return 2;
    case PL_MODE: return 1;
    case PL_GRIDS_PAT: return (int)sizeof(pl_grids_pat_frame_t);
    case PL_GRIDS_CELL: return 4;
    case PL_MOD: return (int)sizeof(pl_mod_t);
    case PL_MOD_EDIT: return (int)sizeof(pl_mod_edit_t);
    case PL_MOD_POS: return PL_MOD_POS_LEN;
    case PL_SHAPE_STATE: return PL_VOICES * PL_KNOBS;
    case PL_POLY_SIZE: return 2;
    case PL_VOICE_ROUTE: return 3;
    case PL_SEQ_LOCK: return 5;
    case PL_SEQ_HOLD: return 3;
    case PL_SEQ_COPY: return 4;
    case PL_SCENE_DATA: return (int)sizeof(pl_scene_data_t);
    case PL_PROJ_CTL: return 1;
    case PL_DSEQ_META: return (int)sizeof(pl_dseq_meta_t);
    case PL_DSEQ_PAT_DRUM: return (int)sizeof(pl_dseq_pat_drum_t);
    case PL_DSEQ_STEP: return 4;
    case PL_DSEQ_CTRL: return 5;
    case PL_DSEQ_ROW: return 2 + PL_DSEQ_CELLS;
    case PL_DSEQ_POS: return (int)sizeof(pl_dseq_pos_t);
    case PL_SYS_INFO: return (int)sizeof(pl_sys_info_t);
    case PL_OTA_ENTER: return PL_OTA_MAGIC_LEN;
    case PL_LOG: return PL_LOG_CHUNK;
    case PL_WAVE: return (int)sizeof(pl_wave_frame_t);
    case PL_WT: return (int)sizeof(pl_wt_frame_t);
    case PL_REC_STATE: return (int)sizeof(pl_rec_state_t);
    case PL_REC_CTL: return 1;
    case PL_LID_PART: return sizeof(pl_lid_part_t);
    case PL_LID_CMD: return sizeof(pl_lid_cmd_t);
    case PL_LID_STATE: return sizeof(pl_lid_state_t);
    default: return -1;
    }
}

int pl_pack_seq_len(uint8_t *out, int synth, int pat, int len)
{
    out[0] = (uint8_t)synth;
    out[1] = (uint8_t)pat;
    out[2] = (uint8_t)len;
    return 3;
}

int pl_pack_seq_div(uint8_t *out, int synth, int pat, int div)
{
    out[0] = (uint8_t)synth;
    out[1] = (uint8_t)pat;
    out[2] = (uint8_t)div;
    return 3;
}

int pl_pack_seq_dup(uint8_t *out, int synth, int pat)
{
    out[0] = (uint8_t)synth;
    out[1] = (uint8_t)pat;
    return 2;
}

int pl_poly_plan(const pl_voice_route_t routes[PL_VOICES], const uint8_t types[PL_VOICES], int voice, int count)
{
    if (voice < 0 || voice >= PL_VOICES || count < 0 || count > PL_VOICES ||
        routes[voice].mode != PL_ROUTE_OWN || types[voice] == PL_TYPE_OFF) return -1;
    int mask = 0, n = 1, dishes = 0, busy = 0;
    for (int k = 0; k < PL_VOICES; k++) {
        if (routes[k].mode != PL_ROUTE_OWN && routes[k].target < PL_VOICES) busy |= 1 << routes[k].target;
        if (k == voice) continue;
        if (routes[k].target == voice && routes[k].mode == PL_ROUTE_POLY) {
            if (!count || n < count) mask |= 1 << k, n++;
        } else {
            if (routes[k].target == voice && routes[k].mode == PL_ROUTE_DUO && count > 1) return -1;
            dishes += types[k] == PL_TYPE_PETRI;
        }
    }
    if (!count) return mask;
    if (count > 1 && (types[voice] == PL_TYPE_POLY_VA || types[voice] == PL_TYPE_POLY_EP ||
                      (types[voice] == PL_TYPE_PETRI && dishes + count > 2))) return -1;
    // Только выключенные слоты без собственных ведомых. Сначала V4 и V3.
    for (int k = PL_VOICES - 1; k >= 0 && n < count; k--) {
        if (types[k] == PL_TYPE_OFF && !(busy & (1 << k)) && routes[k].mode != PL_ROUTE_POLY)
            mask |= 1 << k, n++;
    }
    return n == count ? mask : -1;
}

int pl_pack_voice_route(uint8_t *out, int voice, int mode, int target)
{
    if (voice < 0 || voice >= PL_VOICES || mode < 0 || mode >= PL_ROUTES || target < 0 || target >= PL_VOICES) {
        return -1;
    }
    out[0] = (uint8_t)voice;
    out[1] = (uint8_t)mode;
    out[2] = (uint8_t)target;
    return 3;
}

int pl_pack_seq_lock(uint8_t *out, int synth, int pat, int step, int enc, int val)
{
    out[0] = (uint8_t)synth;
    out[1] = (uint8_t)pat;
    out[2] = (uint8_t)step;
    out[3] = (uint8_t)enc;
    out[4] = (uint8_t)val;
    return 5;
}

int pl_pack_seq_hold(uint8_t *out, int synth, int pat, int step)
{
    out[0] = (uint8_t)synth;
    out[1] = (uint8_t)pat;
    out[2] = (uint8_t)step;
    return 3;
}

void pl_rx_init(pl_rx_t *r)
{
    r->n = 0;
    r->used = 0;
}

static void drop(pl_rx_t *r, size_t k)
{
    memmove(r->buf, r->buf + k, r->n - k);
    r->n -= k;
}

int pl_rx_next(pl_rx_t *r, uint8_t *type, const uint8_t **payload, size_t *len)
{
    if (r->used) {
        drop(r, r->used);
        r->used = 0;
    }
    for (;;) {
        size_t s = 0;
        while (s < r->n && r->buf[s] != PL_SYNC) {
            s++;
        }
        drop(r, s);
        if (r->n >= 2 && payload_len(r->buf[1]) < 0) {
            drop(r, 1);
            continue;
        }
        if (r->n >= 3 && payload_len(r->buf[1]) != r->buf[2]) {
            drop(r, 1);
            continue;
        }
        if (r->n < 3 || r->n < (size_t)r->buf[2] + 4) {
            return 0; // кадр ещё не пришёл целиком
        }
        size_t n = r->buf[2];
        if (crc8(0, r->buf + 1, n + 2) == r->buf[3 + n]) {
            *type = r->buf[1];
            *payload = r->buf + 3;
            *len = n;
            r->used = n + 4;
            return 1;
        }
        drop(r, 1); // ложный синхробайт: ищем следующий внутри
    }
}

int pl_rx_feed(pl_rx_t *r, uint8_t byte, uint8_t *type, const uint8_t **payload, size_t *len)
{
    if (r->used) {
        drop(r, r->used);
        r->used = 0;
    }
    r->buf[r->n++] = byte; // буфер не переполнится: кадр решается не позже PL_FRAME_MAX байт
    return pl_rx_next(r, type, payload, len);
}

int pl_page_bsp(int page)
{
    if (page >= PL_PAGE_LAYER1 && page < PL_PAGE_LAYER1 + 2) {
        return 16 + page - PL_PAGE_LAYER1; // слои
    }
    if (page == PL_PAGE_GRIDS || page == PL_PAGE_BUS) {
        return -1;
    }
    if (page == PL_PAGE_PETRI) {
        return 18;
    }
    if (page >= PL_PAGE_MOD1 && page < PL_PAGE_MOD1 + PL_MOD_PAGES) {
        return PL_BSP_MOD_FIRST + page - PL_PAGE_MOD1;
    }
    if (page >= PL_PAGE_MIX_DRUMS) {
        return -1; // встроенные псевдонимы
    }
    if (page >= PL_USER_FIRST) {
        return 10 + page - PL_USER_FIRST;
    }
    return page;
}

void pl_petri_split(const int16_t tab[PL_PETRI_POINTS], const int8_t mods[6], uint8_t jumps, uint8_t seq,
                    uint8_t out[4][PL_PETRI_PART_MAX], size_t len[4])
{
    for (int k = 0; k < 4; k++) {
        uint8_t *o = out[k];
        o[0] = seq;
        for (int i = 0; i < 64; i++) {
            uint16_t v = (uint16_t)tab[k * 64 + i];
            o[1 + 2 * i] = (uint8_t)(v & 0xFF);
            o[2 + 2 * i] = (uint8_t)(v >> 8);
        }
        len[k] = PL_PETRI_PART;
    }
    memcpy(out[3] + PL_PETRI_PART, mods, 6);
    out[3][PL_PETRI_PART + 6] = jumps;
    out[3][PL_PETRI_PART + 7] = 0; // флаги: пока нет
    len[3] = PL_PETRI_PART_MAX;
}

int pl_petri_collect(pl_petri_rx_t *r, uint8_t type, const uint8_t *payload, size_t len)
{
    if (type < PL_PETRI_0 || type > PL_PETRI_3 || (int)len != payload_len(type)) {
        return 0;
    }
    int k = type - PL_PETRI_0;
    if (payload[0] != r->seq) {
        r->seq = payload[0];
        r->have = 0;
    }
    for (int i = 0; i < 64; i++) {
        r->tab[k * 64 + i] = (int16_t)(payload[1 + 2 * i] | payload[2 + 2 * i] << 8);
    }
    if (k == 3) {
        memcpy(r->mods, payload + PL_PETRI_PART, 6);
        r->jumps = payload[PL_PETRI_PART + 6];
        r->flags = payload[PL_PETRI_PART + 7];
    }
    r->have |= (uint8_t)(1 << k);
    if (r->have == 0xF) {
        r->have = 0; // повтор тех же частей не даст второй таблицы
        return 1;
    }
    return 0;
}

int pl_petri_synth(const uint8_t raw[PL_PAGES][PL_KNOBS])
{
    static const int PG[4] = {PL_PAGE_SYNTH1, PL_PAGE_SYNTH1 + 1, PL_PAGE_LAYER1, PL_PAGE_LAYER1 + 1};
    for (int k = 0; k < 4; k++) {
        if (raw[PG[k]][1] == PL_TYPE_PETRI) {
            return k;
        }
    }
    return -1;
}

int pl_mode_ok(int live, int mode)
{
    if (live) {
        return mode == PL_MODE_LIVE || mode == PL_DEMO_DRONE;
    }
    return mode >= PL_DEMO_METAL && mode <= PL_DEMO_SEQ;
}
