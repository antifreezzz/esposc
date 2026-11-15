#include "acid_seq.h"

#include <string.h>

#define VEL 90
#define VEL_ACC 110 // выше ACCENT_VEL синта
#define BPM_DEFAULT 120

int acid_seq_div_ticks(int div)
{
    switch (div) {
        case ACID_SEQ_DIV_16:  return 6;
        case ACID_SEQ_DIV_32:  return 3;
        case ACID_SEQ_DIV_8:   return 12;
        case ACID_SEQ_DIV_4:   return 24;
        case ACID_SEQ_DIV_16T: return 4;
        case ACID_SEQ_DIV_8T:  return 8;
        default:               return 6;
    }
}

void acid_seq_init(acid_seq_t *q)
{
    memset(q, 0, sizeof *q);
    for (int s = 0; s < ACID_SEQ_SYNTHS; s++) {
        acid_seq_track_t *t = &q->t[s];
        memset(t->pat, ACID_SEQ_REST, sizeof t->pat);
        for (int p = 0; p < ACID_SEQ_PATS; p++) {
            t->len[p] = 16;
        }
        memset(t->cell, ACID_SEQ_EMPTY, sizeof t->cell);
        memset(t->rep, 1, sizeof t->rep);
        t->sounding = -1;
    }
    q->bpm = BPM_DEFAULT;
}

int acid_seq_hits(uint8_t v)
{
    return v & ACID_SEQ_RTG ? (v & ACID_SEQ_SLIDE ? 3 : 2) : 1;
}

static int in(int v, int lo, int hi)
{
    return v >= lo && v <= hi;
}

void acid_seq_set_step(acid_seq_t *q, int synth, int pat, int step, uint8_t v)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1) && in(step, 0, ACID_SEQ_STEPS - 1)) {
        q->t[synth].pat[pat][step] = v & (ACID_SEQ_DEG | ACID_SEQ_ACC | ACID_SEQ_SLIDE | ACID_SEQ_UP | ACID_SEQ_RTG);
    }
}

void acid_seq_set_oct(acid_seq_t *q, int synth, int pat, int oct)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1) &&
        in(oct, -ACID_SEQ_OCT_MAX, ACID_SEQ_OCT_MAX)) {
        q->t[synth].oct[pat] = (int8_t)oct;
    }
}

void acid_seq_set_scale(acid_seq_t *q, int synth, int pat, int scale)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1) && in(scale, 0, ACID_SEQ_SCALES - 1)) {
        q->t[synth].scale[pat] = (uint8_t)scale;
    }
}

void acid_seq_set_len(acid_seq_t *q, int synth, int pat, int len)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1) && in(len, 1, ACID_SEQ_STEPS)) {
        q->t[synth].len[pat] = (uint8_t)len;
    }
}

static void rebuild_has_lock(acid_seq_track_t *t, int pat)
{
    for (int i = 0; i < ACID_SEQ_STEPS / 32; i++) {
        t->has_lock[pat][i] = 0;
    }
    for (int i = 0; i < t->nlocks[pat]; i++) {
        uint8_t st = t->locks[pat][i].step;
        if (st < ACID_SEQ_STEPS) {
            t->has_lock[pat][st >> 5] |= (1u << (st & 31));
        }
    }
}

int acid_seq_set_lock(acid_seq_t *q, int synth, int pat, int step, int enc, int val)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1) || !in(pat, 0, ACID_SEQ_PATS - 1) ||
        !in(step, 0, ACID_SEQ_STEPS - 1) || !in(enc, 2, 15)) {
        return 0;
    }
    acid_seq_track_t *t = &q->t[synth];
    int found_idx = -1;
    for (int i = 0; i < t->nlocks[pat]; i++) {
        if (t->locks[pat][i].step == step && t->locks[pat][i].enc == enc) {
            found_idx = i;
            break;
        }
    }

    if (val == ACID_SEQ_LOCK_NONE) {
        if (found_idx < 0) {
            return 0;
        }
        for (int i = found_idx; i < t->nlocks[pat] - 1; i++) {
            t->locks[pat][i] = t->locks[pat][i + 1];
        }
        t->nlocks[pat]--;
        rebuild_has_lock(t, pat);
        return 1;
    }

    if (!in(val, 0, 127)) {
        return 0;
    }

    if (found_idx >= 0) {
        t->locks[pat][found_idx].val = (uint8_t)val;
        return 1;
    }

    // Check step limit (max 4 per step)
    int step_count = 0;
    for (int i = 0; i < t->nlocks[pat]; i++) {
        if (t->locks[pat][i].step == step) {
            step_count++;
        }
    }
    if (step_count >= ACID_SEQ_LOCKS_PER_STEP || t->nlocks[pat] >= ACID_SEQ_PAT_LOCKS) {
        return 0;
    }

    // Insert sorted by (step, enc)
    int insert_idx = t->nlocks[pat];
    for (int i = 0; i < t->nlocks[pat]; i++) {
        if (t->locks[pat][i].step > step || (t->locks[pat][i].step == step && t->locks[pat][i].enc > enc)) {
            insert_idx = i;
            break;
        }
    }
    for (int i = t->nlocks[pat]; i > insert_idx; i--) {
        t->locks[pat][i] = t->locks[pat][i - 1];
    }
    t->locks[pat][insert_idx].step = (uint8_t)step;
    t->locks[pat][insert_idx].enc = (uint8_t)enc;
    t->locks[pat][insert_idx].val = (uint8_t)val;
    t->nlocks[pat]++;
    rebuild_has_lock(t, pat);
    return 1;
}

void acid_seq_clear_step_locks(acid_seq_t *q, int synth, int pat, int step)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1) || !in(pat, 0, ACID_SEQ_PATS - 1) || !in(step, 0, ACID_SEQ_STEPS - 1)) {
        return;
    }
    acid_seq_track_t *t = &q->t[synth];
    int write_idx = 0;
    for (int i = 0; i < t->nlocks[pat]; i++) {
        if (t->locks[pat][i].step != step) {
            t->locks[pat][write_idx++] = t->locks[pat][i];
        }
    }
    t->nlocks[pat] = (uint8_t)write_idx;
    rebuild_has_lock(t, pat);
}

int acid_seq_step_locks(const acid_seq_t *q, int synth, int pat, int step, acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP])
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1) || !in(pat, 0, ACID_SEQ_PATS - 1) || !in(step, 0, ACID_SEQ_STEPS - 1)) {
        return 0;
    }
    const acid_seq_track_t *t = &q->t[synth];
    int count = 0;
    for (int i = 0; i < t->nlocks[pat] && count < ACID_SEQ_LOCKS_PER_STEP; i++) {
        if (t->locks[pat][i].step == step && t->locks[pat][i].val != ACID_SEQ_LOCK_NONE) {
            out[count++] = t->locks[pat][i];
        }
    }
    return count;
}

int acid_seq_take_locks(acid_seq_t *q, int synth, acid_seq_lock_t out[ACID_SEQ_LOCKS_PER_STEP], uint16_t *out_restore_mask)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1)) {
        *out_restore_mask = 0;
        return 0;
    }
    acid_seq_track_t *t = &q->t[synth];
    if (!t->lock_due) {
        *out_restore_mask = 0;
        return 0;
    }
    t->lock_due = 0;
    int n = acid_seq_step_locks(q, synth, t->lock_pat, t->lock_step, out);
    uint16_t new_mask = 0;
    for (int i = 0; i < n; i++) {
        if (out[i].enc >= 2 && out[i].enc <= 15) {
            new_mask |= (1u << out[i].enc);
        }
    }
    *out_restore_mask = t->locked_mask & ~new_mask;
    t->locked_mask = new_mask;
    return n;
}

uint16_t acid_seq_stop_locks(acid_seq_t *q, int synth)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1)) {
        return 0;
    }
    acid_seq_track_t *t = &q->t[synth];
    t->lock_due = 0;
    uint16_t prev = t->locked_mask;
    t->locked_mask = 0;
    return prev;
}

void acid_seq_dup_pat(acid_seq_t *q, int synth, int pat)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1) || !in(pat, 0, ACID_SEQ_PATS - 1)) {
        return;
    }
    acid_seq_track_t *t = &q->t[synth];
    int old_len = t->len[pat];
    if (old_len <= 0 || old_len >= ACID_SEQ_STEPS) {
        return;
    }
    int new_len = old_len * 2;
    if (new_len > ACID_SEQ_STEPS) {
        new_len = ACID_SEQ_STEPS;
    }
    int copy_n = new_len - old_len;
    for (int i = 0; i < copy_n; i++) {
        t->pat[pat][old_len + i] = t->pat[pat][i % old_len];
    }
    // Duplicate locks from [0..old_len-1] to [old_len..new_len-1] if space permits
    int existing_locks = t->nlocks[pat];
    for (int i = 0; i < existing_locks && t->nlocks[pat] < ACID_SEQ_PAT_LOCKS; i++) {
        acid_seq_lock_t l = t->locks[pat][i];
        if (l.step < old_len) {
            int target_step = l.step + old_len;
            if (target_step < new_len) {
                acid_seq_set_lock(q, synth, pat, target_step, l.enc, l.val);
            }
        }
    }
    t->len[pat] = (uint8_t)new_len;
}

void acid_seq_set_div(acid_seq_t *q, int synth, int pat, int div)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1) && in(div, 0, ACID_SEQ_DIVS - 1)) {
        q->t[synth].div[pat] = (uint8_t)div;
    }
}

void acid_seq_set_row(acid_seq_t *q, int synth, int row, const uint8_t cells[ACID_SEQ_CELLS], int rep)
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1) || !in(row, 0, ACID_SEQ_ROWS - 1) || !in(rep, 1, ACID_SEQ_REP_MAX)) {
        return;
    }
    acid_seq_track_t *t = &q->t[synth];
    for (int i = 0; i < ACID_SEQ_CELLS; i++) {
        t->cell[row][i] = cells[i] < ACID_SEQ_PATS ? cells[i] : ACID_SEQ_EMPTY;
    }
    t->rep[row] = (uint8_t)rep;
}

void acid_seq_set_edit(acid_seq_t *q, int synth, int pat)
{
    if (in(synth, 0, ACID_SEQ_SYNTHS - 1) && in(pat, 0, ACID_SEQ_PATS - 1)) {
        q->t[synth].edit = (uint8_t)pat;
    }
}

void acid_seq_set_bpm(acid_seq_t *q, int bpm)
{
    if (in(bpm, ACID_SEQ_BPM_MIN, ACID_SEQ_BPM_MAX)) {
        q->bpm = (uint8_t)bpm;
    }
}

// Первая непустая ячейка строки не раньше from, иначе -1.
static int cell_from(const acid_seq_track_t *t, int row, int from)
{
    for (int c = from; c < ACID_SEQ_CELLS; c++) {
        if (t->cell[row][c] != ACID_SEQ_EMPTY) {
            return c;
        }
    }
    return -1;
}

// Первая непустая строка начиная с from (по кругу), -1 - песня пустая.
static int row_from(const acid_seq_track_t *t, int from)
{
    for (int i = 0; i < ACID_SEQ_ROWS; i++) {
        int r = (from + i) % ACID_SEQ_ROWS;
        if (cell_from(t, r, 0) >= 0) {
            return r;
        }
    }
    return -1;
}

// Такт на позиции; позиция уже указывает на непустую ячейку или песня пуста.
static void latch(acid_seq_track_t *t)
{
    int r = row_from(t, t->row);
    if (r < 0) {
        t->cur_pat = t->edit;
        return;
    }
    if (r != t->row) {
        t->row = (uint8_t)r, t->n = 0, t->c = 0;
    }
    int c = cell_from(t, t->row, t->c);
    if (c < 0) {
        c = cell_from(t, t->row, 0);
    }
    t->c = (uint8_t)c;
    t->cur_pat = t->cell[t->row][t->c];
}

static void song_start(acid_seq_track_t *t)
{
    t->row = t->n = t->c = 0;
    t->step = t->tick = 0;
    t->lock_due = 0;
    latch(t);
}

// Следующий такт песни: ячейка, проход строки, строка по кругу. Правки посреди хода сюда приходят
// с любыми ячейками и повтором: индексы остаются в границах.
static void song_next(acid_seq_track_t *t)
{
    int c = cell_from(t, t->row, t->c + 1);
    if (c >= 0) {
        t->c = (uint8_t)c;
    } else if (++t->n < t->rep[t->row]) {
        t->c = 0;
    } else {
        t->n = 0, t->c = 0;
        t->row = (uint8_t)((t->row + 1) % ACID_SEQ_ROWS);
    }
    latch(t);
}

static int emit(acid_seq_ev_t *out, int k, int synth, int on, int note, int vel)
{
    out[k].synth = (uint8_t)synth;
    out[k].on = (uint8_t)on;
    out[k].note = (uint8_t)note;
    out[k].vel = (uint8_t)vel;
    out[k].rtg_ticks = 0;
    out[k].slide_note = 0;
    out[k].slide_steps = 0;
    out[k].slide_ticks = 0;
    return k + 1;
}

int acid_seq_run(acid_seq_t *q, int synth, int on, int beat_running, acid_seq_ev_t out[2])
{
    if (!in(synth, 0, ACID_SEQ_SYNTHS - 1)) {
        return 0;
    }
    acid_seq_track_t *t = &q->t[synth];
    int k = 0;
    if (t->sounding >= 0) {
        k = emit(out, k, synth, 0, t->sounding, 0);
        t->sounding = -1;
    }
    t->slid = 0;
    t->run = on ? 1 : 0;
    t->lock_due = 0;
    if (on) {
        song_start(t);
        t->armed = beat_running ? 1 : 0;
    }
    return k;
}

void acid_seq_rewind(acid_seq_t *q)
{
    for (int s = 0; s < ACID_SEQ_SYNTHS; s++) {
        song_start(&q->t[s]);
        q->t[s].slid = 0;
        q->t[s].armed = 0;
        q->t[s].lock_due = 0;
    }
}

static int step_note(const acid_seq_track_t *t, int synth, const acid_tonal_t *tonal, int pat, uint8_t v)
{
    int deg = v & ACID_SEQ_DEG;
    int base = ((synth & 1) ? 48 : 36) + tonal->tonic + 12 * t->oct[pat] + (v & ACID_SEQ_UP ? 12 : 0);
    int sc = t->scale[pat];
    int note = sc ? acid_tonal_scale_note(sc - 1, base, deg) : acid_tonal_degree_note(tonal, base, deg);
    return note < 0 ? 0 : (note > 127 ? 127 : note);
}

typedef struct {
    uint8_t cur_pat;
    uint8_t row;
    uint8_t c;
    uint8_t n;
    uint8_t step;
} song_cursor_t;

static void cursor_latch(const acid_seq_track_t *t, song_cursor_t *cur)
{
    int r = row_from(t, cur->row);
    if (r < 0) {
        cur->cur_pat = t->edit;
        return;
    }
    if (r != cur->row) {
        cur->row = (uint8_t)r;
        cur->n = 0;
        cur->c = 0;
    }
    int c = cell_from(t, cur->row, cur->c);
    if (c < 0) {
        c = cell_from(t, cur->row, 0);
    }
    cur->c = (uint8_t)c;
    cur->cur_pat = t->cell[cur->row][cur->c];
}

static void cursor_song_next(const acid_seq_track_t *t, song_cursor_t *cur)
{
    int c = cell_from(t, cur->row, cur->c + 1);
    if (c >= 0) {
        cur->c = (uint8_t)c;
    } else if (++cur->n < t->rep[cur->row]) {
        cur->c = 0;
    } else {
        cur->n = 0;
        cur->c = 0;
        cur->row = (uint8_t)((cur->row + 1) % ACID_SEQ_ROWS);
    }
    cursor_latch(t, cur);
}

static int next_real_note(const acid_seq_track_t *t, int synth, const acid_tonal_t *tonal,
                          uint8_t *out_note, uint8_t *out_steps, uint16_t *out_ticks)
{
    song_cursor_t p = {
        .cur_pat = t->cur_pat,
        .row = t->row,
        .c = t->c,
        .n = t->n,
        .step = t->step,
    };
    int max_d = 64;
    uint16_t ticks = 0;
    for (int d = 1; d <= max_d; d++) {
        ticks += acid_seq_div_ticks(t->div[p.cur_pat]);
        if (++p.step >= t->len[p.cur_pat]) {
            p.step = 0;
            cursor_song_next(t, &p);
        }
        uint8_t v = t->pat[p.cur_pat][p.step];
        if ((v & ACID_SEQ_DEG) != ACID_SEQ_REST) {
            *out_note = (uint8_t)step_note(t, synth, tonal, p.cur_pat, v);
            *out_steps = (uint8_t)d;
            *out_ticks = ticks;
            return 1;
        }
    }
    return 0;
}

static int track_clock(acid_seq_track_t *t, int synth, int beat_step, const acid_tonal_t *tonal, acid_seq_ev_t *out)
{
    if (!t->run) {
        return 0;
    }
    if (t->armed) {
        if (beat_step != 0) {
            return 0;
        }
        t->armed = 0;
    }
    int k = 0;
    if (t->tick == 0 && t->step == 0) {
        latch(t); // песню или такт экрана правили посреди хода
    }
    if (t->step >= t->len[t->cur_pat]) {
        t->step = 0;
        t->tick = 0;
        song_next(t);
    }
    if (t->tick == 0) {
        if ((t->has_lock[t->cur_pat][t->step >> 5] >> (t->step & 31) & 1u) || t->locked_mask != 0) {
            t->lock_due = 1;
            t->lock_pat = t->cur_pat;
            t->lock_step = t->step;
        }
    }
    int step_ticks = acid_seq_div_ticks(t->div[t->cur_pat]);
    int gate_tick = step_ticks - 1;
    uint8_t v = t->pat[t->cur_pat][t->step];
    if (t->tick == 0) {
        int deg = v & ACID_SEQ_DEG;
        int hits = acid_seq_hits(v);
        int old = t->sounding;
        t->rtg = 0;
        if (old >= 0 && !t->slid) {
            k = emit(out, k, synth, 0, old, 0); // гейт не успел (rewind): гасим до новой, без глайда
            old = t->sounding = -1;
        }
        if (deg == ACID_SEQ_REST) {
            if (old >= 0 && !t->slid) {
                k = emit(out, k, synth, 0, old, 0);
                t->sounding = -1;
            }
        } else {
            int note = step_note(t, synth, tonal, t->cur_pat, v);
            int vel = (v & ACID_SEQ_ACC) ? VEL_ACC : VEL;
            int on_idx = -1;
            if (note != old) {
                on_idx = k;
                k = emit(out, k, synth, 1, note, vel); // новая раньше старой: глайд
                if (old >= 0) {
                    k = emit(out, k, synth, 0, old, 0);
                }
                t->sounding = (int8_t)note;
            } else if (hits > 1) {
                k = emit(out, k, synth, 0, old, 0); // та же нота пришла слайдом: ретриггер бьёт заново
                on_idx = k;
                k = emit(out, k, synth, 1, note, vel);
            }
            t->rtg = (uint8_t)(hits > 1 ? (step_ticks == 3 && hits == 2 ? 2 : step_ticks / hits) : 0);
            if (t->rtg && on_idx >= 0) {
                out[on_idx].rtg_ticks = t->rtg;
            }
            t->rtg_note = (uint8_t)note;
            t->rtg_vel = (uint8_t)vel;
            t->slid = (v & ACID_SEQ_SLIDE) && hits == 1 && t->sounding >= 0;
            if (t->slid) {
                uint8_t sn = 0, ss = 0;
                uint16_t st = 0;
                if (next_real_note(t, synth, tonal, &sn, &ss, &st) && sn != note) {
                    if (on_idx < 0) {
                        on_idx = k;
                        k = emit(out, k, synth, 2, note, vel); // та же нота, но дальше слайд к новой
                    }
                    out[on_idx].slide_note = sn;
                    out[on_idx].slide_steps = ss;
                    out[on_idx].slide_ticks = st;
                }
            }
        }
    } else if (t->rtg) {
        // Повторы идут по защёлкнутому на тике 0: правка шага посреди хода их не ломает.
        if (t->tick % t->rtg == 0) {
            if (t->sounding >= 0 && t->rtg == 1) {
                k = emit(out, k, synth, 0, t->sounding, 0);
            }
            k = emit(out, k, synth, 1, t->rtg_note, t->rtg_vel);
            out[k - 1].rtg_ticks = t->rtg;
            t->sounding = (int8_t)t->rtg_note;
        } else if (t->tick % t->rtg == t->rtg - 1 && t->sounding >= 0 && t->rtg > 1) {
            k = emit(out, k, synth, 0, t->sounding, 0);
            t->sounding = -1;
        }
    } else if (t->tick == gate_tick && t->sounding >= 0 && !t->slid) {
        k = emit(out, k, synth, 0, t->sounding, 0);
        t->sounding = -1;
    }
    if (++t->tick >= step_ticks) {
        t->tick = 0;
        if (++t->step >= t->len[t->cur_pat]) {
            t->step = 0;
            song_next(t);
        }
    }
    return k;
}

int acid_seq_clock(acid_seq_t *q, int beat_step, const acid_tonal_t *tonal, acid_seq_ev_t out[8])
{
    int k = 0;
    for (int s = 0; s < ACID_SEQ_SYNTHS; s++) {
        k += track_clock(&q->t[s], s, beat_step, tonal, out + k);
    }
    return k;
}

static const uint8_t SEQ_MAGIC[4] = {'S', 'Q', '1', 6};
#define TRACK_BLOB_V1 (16 * ACID_SEQ_PATS + ACID_SEQ_PATS + ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS + 2)
#define TRACK_BLOB_V2 (16 * ACID_SEQ_PATS + 2 * ACID_SEQ_PATS + ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS + 2)
#define TRACK_BLOB_V3 (16 * ACID_SEQ_PATS + 4 * ACID_SEQ_PATS + ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS + 2)
#define TRACK_BLOB_V4 ACID_SEQ_TRACK_BLOB
#define BLOB_V1_LEN (4 + 2 * TRACK_BLOB_V1 + 1)
#define BLOB_V2_LEN (4 + 2 * TRACK_BLOB_V2 + 1)
#define BLOB_V3_LEN (4 + 2 * TRACK_BLOB_V3 + 1)
#define BLOB_V4_LEN (4 + 2 * TRACK_BLOB_V4 + 1)

size_t acid_seq_export(const acid_seq_t *q, void *buf, size_t cap)
{
    if (cap < ACID_SEQ_BLOB) {
        return 0;
    }
    uint8_t *p = buf;
    memcpy(p, SEQ_MAGIC, 4);
    p += 4;
    for (int s = 0; s < ACID_SEQ_SYNTHS; s++) {
        const acid_seq_track_t *t = &q->t[s];
        memcpy(p, t->pat, sizeof t->pat), p += sizeof t->pat;
        memcpy(p, t->oct, sizeof t->oct), p += sizeof t->oct;
        memcpy(p, t->scale, sizeof t->scale), p += sizeof t->scale;
        memcpy(p, t->len, sizeof t->len), p += sizeof t->len;
        memcpy(p, t->div, sizeof t->div), p += sizeof t->div;
        for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
            *p++ = t->nlocks[pat];
            for (int i = 0; i < ACID_SEQ_PAT_LOCKS; i++) {
                *p++ = t->locks[pat][i].step;
                *p++ = t->locks[pat][i].enc;
                *p++ = t->locks[pat][i].val;
            }
        }
        memcpy(p, t->cell, sizeof t->cell), p += sizeof t->cell;
        memcpy(p, t->rep, sizeof t->rep), p += sizeof t->rep;
        *p++ = t->run;
        *p++ = t->edit;
    }
    *p++ = q->bpm;
    return ACID_SEQ_BLOB;
}

int acid_seq_import(acid_seq_t *q, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    int ver = 0;
    int stored_synths = 0;
    if (len == BLOB_V1_LEN && memcmp(p, "SQ1", 3) == 0 && p[3] == 1) {
        ver = 1; stored_synths = 2;
    } else if (len == BLOB_V2_LEN && memcmp(p, "SQ1", 3) == 0 && p[3] == 2) {
        ver = 2; stored_synths = 2;
    } else if (len == BLOB_V3_LEN && memcmp(p, "SQ1", 3) == 0 && p[3] == 3) {
        ver = 3; stored_synths = 2;
    } else if (len == BLOB_V4_LEN && memcmp(p, "SQ1", 3) == 0 && p[3] == 4) {
        ver = 4; stored_synths = 2;
    } else if (len == ACID_SEQ_BLOB && memcmp(p, SEQ_MAGIC, 4) == 0 && p[3] == 6) {
        ver = 6; stored_synths = ACID_SEQ_SYNTHS;
    } else if (memcmp(p, "SQ1", 3) == 0 && p[3] >= 1 && p[3] <= 5 && len == ACID_SEQ_BLOB) {
        // Handle older v5 or similar block sizes if any
        ver = p[3]; stored_synths = ACID_SEQ_SYNTHS;
    }
    // Fallback checks for blob lengths
    if (!ver) {
        if (len == ACID_SEQ_BLOB && memcmp(p, "SQ1", 3) == 0) {
            ver = p[3];
            stored_synths = ACID_SEQ_SYNTHS;
        }
    }
    if (!ver) {
        return 0;
    }
    p += 4;
    acid_seq_init(q);
    for (int s = 0; s < stored_synths && s < ACID_SEQ_SYNTHS; s++) {
        acid_seq_track_t *t = &q->t[s];
        int steps_to_read = (ver <= 3) ? 16 : ACID_SEQ_STEPS;
        for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
            for (int st = 0; st < steps_to_read; st++) {
                acid_seq_set_step(q, s, pat, st, *p++);
            }
            for (int st = steps_to_read; st < ACID_SEQ_STEPS; st++) {
                t->pat[pat][st] = ACID_SEQ_REST;
            }
        }
        for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
            acid_seq_set_oct(q, s, pat, (int8_t)*p++);
        }
        for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
            if (ver >= 2) {
                acid_seq_set_scale(q, s, pat, *p++);
            }
        }
        if (ver >= 3) {
            for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
                uint8_t l = *p++;
                if (in(l, 1, ver <= 3 ? 16 : ACID_SEQ_STEPS)) {
                    t->len[pat] = l;
                }
            }
            for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
                acid_seq_set_div(q, s, pat, *p++);
            }
        } else {
            for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
                t->len[pat] = 16;
                t->div[pat] = ACID_SEQ_DIV_16;
            }
        }

        if (ver >= 6) {
            for (int pat = 0; pat < ACID_SEQ_PATS; pat++) {
                t->nlocks[pat] = *p++;
                if (t->nlocks[pat] > ACID_SEQ_PAT_LOCKS) {
                    t->nlocks[pat] = ACID_SEQ_PAT_LOCKS;
                }
                for (int i = 0; i < ACID_SEQ_PAT_LOCKS; i++) {
                    t->locks[pat][i].step = *p++;
                    t->locks[pat][i].enc = *p++;
                    t->locks[pat][i].val = *p++;
                }
                rebuild_has_lock(t, pat);
            }
        }

        for (int r = 0; r < ACID_SEQ_ROWS; r++) {
            acid_seq_set_row(q, s, r, p + r * ACID_SEQ_CELLS, p[ACID_SEQ_ROWS * ACID_SEQ_CELLS + r]);
        }
        p += ACID_SEQ_ROWS * ACID_SEQ_CELLS + ACID_SEQ_ROWS;
        t->run = *p++ ? 1 : 0;
        acid_seq_set_edit(q, s, *p++);
        song_start(t);
    }
    acid_seq_set_bpm(q, *p);
    return 1;
}

void acid_seq_clk_init(acid_seq_clk_t *c)
{
    c->acc = 0;
    c->ext_left = 0;
}

void acid_seq_clk_ext(acid_seq_clk_t *c, int sr)
{
    c->ext_left = (uint32_t)sr / 2;
    c->acc = 0;
}

int acid_seq_clk_run(acid_seq_clk_t *c, int bpm, int n, int sr)
{
    if (c->ext_left > 0) {
        c->ext_left = c->ext_left > (uint32_t)n ? c->ext_left - (uint32_t)n : 0;
        return 0;
    }
    uint32_t period = (uint32_t)sr * 60u;
    c->acc += (uint32_t)n * (uint32_t)bpm * 24u;
    int ticks = 0;
    while (c->acc >= period) {
        c->acc -= period;
        ticks++;
    }
    return ticks;
}
