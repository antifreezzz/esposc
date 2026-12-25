#include "acid_dseq.h"

#include <string.h>

static int in(int v, int lo, int hi)
{
    return v >= lo && v <= hi;
}

int acid_dseq_note(int drum, int sub)
{
    static const uint8_t toms[6] = {41, 43, 45, 47, 48, 50};
    sub &= 7;
    switch (drum) {
    case 0: return 36; // бочка
    case 1: return 38; // малый
    case 2: return 39; // клэп
    case 3: return sub == 1 ? 46 : sub == 2 ? 44 : 42; // хэт: открытый, педаль, закрытый
    case 4: return sub == 1 ? 53 : sub == 2 ? 49 : 51; // тарелки: райд-колокол, крэш, райд
    case 5: return toms[sub > 5 ? 5 : sub];             // томы
    case 6: return 37; // рим
    case 7: return 56; // ковбелл
    default: return 36;
    }
}

int acid_dseq_vel(int lv)
{
    switch (lv & 3) {
    case ACID_DSEQ_GHOST: return ACID_DSEQ_VEL_GHOST;
    case ACID_DSEQ_HIT: return ACID_DSEQ_VEL_HIT;
    case ACID_DSEQ_ACCENT: return ACID_DSEQ_VEL_ACCENT;
    default: return 0;
    }
}

void acid_dseq_init(acid_dseq_t *d)
{
    memset(d, 0, sizeof *d);
    for (int p = 0; p < ACID_DSEQ_PATS; p++) {
        d->len[p] = 16;
        d->div[p] = ACID_DSEQ_DIV_16;
        d->swing[p] = 0;
    }
    memset(d->cell, ACID_SEQ_EMPTY, sizeof d->cell);
    memset(d->rep, 1, sizeof d->rep);
}

void acid_dseq_set_step(acid_dseq_t *d, int pat, int drum, int step, uint8_t v)
{
    if (in(pat, 0, ACID_DSEQ_PATS - 1) && in(drum, 0, ACID_DSEQ_DRUMS - 1) && in(step, 0, ACID_DSEQ_STEPS - 1)) {
        d->pat[pat][drum][step] = v & 0x7F;
    }
}

void acid_dseq_set_pat_drum(acid_dseq_t *d, int pat, int drum, const uint8_t steps[ACID_DSEQ_STEPS])
{
    if (in(pat, 0, ACID_DSEQ_PATS - 1) && in(drum, 0, ACID_DSEQ_DRUMS - 1)) {
        for (int s = 0; s < ACID_DSEQ_STEPS; s++) {
            d->pat[pat][drum][s] = steps[s] & 0x7F;
        }
    }
}

void acid_dseq_set_cfg(acid_dseq_t *d, int pat, int len, int div, int swing)
{
    if (!in(pat, 0, ACID_DSEQ_PATS - 1) || !in(len, 1, ACID_DSEQ_STEPS) || !in(div, 0, ACID_DSEQ_DIVS - 1) ||
        !in(swing, 0, ACID_DSEQ_SWING_MAX)) {
        return;
    }
    d->len[pat] = (uint8_t)len;
    d->div[pat] = (uint8_t)div;
    d->swing[pat] = (uint8_t)swing;
}

void acid_dseq_set_row(acid_dseq_t *d, int row, const uint8_t cell[ACID_DSEQ_CELLS], int rep)
{
    if (!in(row, 0, ACID_DSEQ_ROWS - 1) || !in(rep, 1, ACID_DSEQ_REP_MAX)) {
        return;
    }
    for (int c = 0; c < ACID_DSEQ_CELLS; c++) {
        d->cell[row][c] = cell[c] < ACID_DSEQ_PATS ? cell[c] : ACID_SEQ_EMPTY;
    }
    d->rep[row] = (uint8_t)rep;
}

void acid_dseq_set_edit(acid_dseq_t *d, int pat)
{
    if (in(pat, 0, ACID_DSEQ_PATS - 1)) {
        d->queue.next = 0;
        d->live_pat = 0;
        d->edit = (uint8_t)pat;
    }
}

// Первая непустая ячейка строки не раньше from, иначе -1.
static int cell_from(const acid_dseq_t *d, int row, int from)
{
    for (int c = from; c < ACID_DSEQ_CELLS; c++) {
        if (d->cell[row][c] != ACID_SEQ_EMPTY) {
            return c;
        }
    }
    return -1;
}

// Первая непустая строка начиная с from (по кругу), -1 - песня пустая.
static int row_from(const acid_dseq_t *d, int from)
{
    for (int i = 0; i < ACID_DSEQ_ROWS; i++) {
        int r = (from + i) % ACID_DSEQ_ROWS;
        if (cell_from(d, r, 0) >= 0) {
            return r;
        }
    }
    return -1;
}

// Такт на позиции; позиция уже указывает на непустую ячейку или песня пуста.
static void latch(acid_dseq_t *d)
{
    d->queue.next = 0;
    int r = d->live_pat ? -1 : row_from(d, d->row);
    if (r < 0) {
        d->cur_pat = d->edit;
        return;
    }
    if (r != d->row) {
        d->row = (uint8_t)r;
        d->n = 0;
        d->c = 0;
    }
    int c = cell_from(d, d->row, d->c);
    if (c < 0) {
        c = cell_from(d, d->row, 0);
    }
    d->c = (uint8_t)c;
    d->cur_pat = d->cell[d->row][d->c];
}

static void step_start(acid_dseq_t *d);

void acid_dseq_relatch(acid_dseq_t *d)
{
    latch(d);
    d->step %= d->len[d->cur_pat];
    memset(d->roll, 0, sizeof d->roll);
    step_start(d);
    d->tick %= d->step_ticks;
}

static void song_start(acid_dseq_t *d)
{
    d->row = d->n = d->c = 0;
    d->step = d->tick = 0;
    latch(d);
}

// Следующий такт песни: ячейка, проход строки, строка по кругу.
static void song_next(acid_dseq_t *d)
{
    int c = cell_from(d, d->row, d->c + 1);
    if (c >= 0) {
        d->c = (uint8_t)c;
    } else if (++d->n < d->rep[d->row]) {
        d->c = 0;
    } else {
        d->n = 0;
        d->c = 0;
        d->row = (uint8_t)((d->row + 1) % ACID_DSEQ_ROWS);
    }
    latch(d);
}

void acid_dseq_run(acid_dseq_t *d, int on, int beat_running)
{
    memset(d->roll, 0, sizeof d->roll);
    d->run = on ? 1 : 0;
    d->armed = 0;
    if (on) {
        song_start(d);
        d->armed = beat_running ? 1 : 0;
    }
}

void acid_dseq_rewind(acid_dseq_t *d)
{
    memset(d->roll, 0, sizeof d->roll);
    song_start(d);
    d->armed = 0;
}

static int emit(acid_hit_t out[16], int n, int note, int vel)
{
    if (n >= 16) {
        return n;
    }
    out[n].note = (uint8_t)(note < 0 ? 0 : note > 127 ? 127 : note);
    out[n].vel = (uint8_t)(vel < 0 ? 0 : vel > 127 ? 127 : vel);
    return n + 1;
}

static void step_start(acid_dseq_t *d)
{
    int div = d->div[d->cur_pat];
    int st = acid_seq_div_ticks(div);
    if (div == ACID_SEQ_DIV_16 && d->swing[d->cur_pat] > 0) {
        st += (d->step & 1) ? -(int)d->swing[d->cur_pat] : (int)d->swing[d->cur_pat];
    }
    if (st < 1) {
        st = 1;
    }
    d->step_ticks = (uint8_t)st;
}

static int step_hits(acid_dseq_t *d, acid_hit_t out[16])
{
    int n = 0;
    for (int k = 0; k < ACID_DSEQ_DRUMS; k++) {
        d->roll[k].left = 0;
    }
    for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
        uint8_t v = d->pat[d->cur_pat][drum][d->step];
        int lv = acid_dseq_step_lv(v);
        if (lv == ACID_DSEQ_OFF) {
            continue;
        }
        int sub = acid_dseq_step_sub(v);
        int note = acid_dseq_note(drum, sub);
        int vel = acid_dseq_vel(lv);
        n = emit(out, n, note, vel);

        int hits = acid_dseq_step_roll(v) + 1;
        if (hits > ACID_DSEQ_ROLLS) {
            hits = ACID_DSEQ_ROLLS;
        }
        while (hits > 1 && d->step_ticks / hits < 2) {
            hits--;
        }
        if (hits > 1) {
            int period = d->step_ticks / hits;
            d->roll[drum].note = (uint8_t)note;
            d->roll[drum].vel = (uint8_t)(vel * 3 / 4);
            d->roll[drum].left = (uint8_t)(hits - 1);
            d->roll[drum].every = (uint8_t)period;
            d->roll[drum].wait = (uint8_t)period;
        }
    }
    return n;
}

static int roll_hits(acid_dseq_t *d, acid_hit_t out[16])
{
    int n = 0;
    for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
        acid_dseq_roll_t *r = &d->roll[drum];
        if (r->left == 0) {
            continue;
        }
        if (r->wait > 0) {
            r->wait--;
        }
        if (r->wait == 0) {
            n = emit(out, n, r->note, r->vel);
            r->left--;
            r->wait = r->left ? r->every : 0;
        }
    }
    return n;
}

int acid_dseq_clock(acid_dseq_t *d, int beat_step, acid_hit_t out[16])
{
    if (!d->run) {
        return 0;
    }
    if (d->armed) {
        if (beat_step != 0) {
            return 0;
        }
        d->armed = 0;
    }
    int n = 0;
    if (d->tick == 0) {
        if (d->step == 0) {
            latch(d); // песню или такт экрана правили посреди хода
        }
        if (d->step >= d->len[d->cur_pat]) {
            d->step = 0;
            d->tick = 0;
            song_next(d);
        }
        step_start(d);
        n = step_hits(d, out);
    } else {
        n = roll_hits(d, out);
    }
    if (++d->tick >= d->step_ticks) {
        d->tick = 0;
        if ((int)d->step + 1 >= d->len[d->cur_pat]) {
            d->step = 0;
            song_next(d);
        } else {
            d->step++;
        }
    }
    return n;
}

static const uint8_t DSEQ_MAGIC[4] = {'D', 'Q', '1', 1};

size_t acid_dseq_export(const acid_dseq_t *d, void *buf, size_t cap)
{
    uint8_t mask = 0;
    uint8_t drum_mask[ACID_DSEQ_PATS];
    for (int p = 0; p < ACID_DSEQ_PATS; p++) {
        uint8_t dm = 0;
        for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
            for (int s = 0; s < ACID_DSEQ_STEPS; s++) {
                if (d->pat[p][drum][s] != 0) {
                    dm |= (uint8_t)(1u << drum);
                    break;
                }
            }
        }
        drum_mask[p] = dm;
        if (dm) {
            mask |= (uint8_t)(1u << p);
        }
    }
    size_t need = ACID_DSEQ_HEADER;
    for (int p = 0; p < ACID_DSEQ_PATS; p++) {
        if (mask & (1u << p)) {
            need += 1;
            for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
                if (drum_mask[p] & (1u << drum)) {
                    need += ACID_DSEQ_STEPS;
                }
            }
        }
    }
    if (cap < need) {
        return 0;
    }
    uint8_t *q = buf;
    memcpy(q, DSEQ_MAGIC, 4), q += 4;
    *q++ = d->run ? 1 : 0;
    *q++ = d->edit;
    memcpy(q, d->len, sizeof d->len), q += sizeof d->len;
    memcpy(q, d->div, sizeof d->div), q += sizeof d->div;
    memcpy(q, d->swing, sizeof d->swing), q += sizeof d->swing;
    memcpy(q, d->cell, sizeof d->cell), q += sizeof d->cell;
    memcpy(q, d->rep, sizeof d->rep), q += sizeof d->rep;
    *q++ = mask;
    for (int p = 0; p < ACID_DSEQ_PATS; p++) {
        if (!(mask & (1u << p))) {
            continue;
        }
        *q++ = drum_mask[p];
        for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
            if (drum_mask[p] & (1u << drum)) {
                memcpy(q, d->pat[p][drum], ACID_DSEQ_STEPS);
                q += ACID_DSEQ_STEPS;
            }
        }
    }
    return need;
}

int acid_dseq_import(acid_dseq_t *d, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    if (len < ACID_DSEQ_HEADER || memcmp(p, "DQ1", 3) != 0 || p[3] != 1) {
        return 0;
    }
    const uint8_t *q = p + 4;
    q += 2; // run, edit: проверим после, длина уже известна
    const uint8_t *lenp = q;
    q += ACID_DSEQ_PATS;
    const uint8_t *divp = q;
    q += ACID_DSEQ_PATS;
    const uint8_t *swingp = q;
    q += ACID_DSEQ_PATS;
    q += ACID_DSEQ_ROWS * ACID_DSEQ_CELLS;
    q += ACID_DSEQ_ROWS;
    if ((size_t)(q - p) >= len) {
        return 0;
    }
    uint8_t mask = *q++;
    if (mask & 0xF0) {
        return 0;
    }
    for (int pat = 0; pat < ACID_DSEQ_PATS; pat++) {
        if (!(mask & (1u << pat))) {
            continue;
        }
        if (q >= p + len) {
            return 0;
        }
        uint8_t dm = *q++;
        if (dm & 0xF0) {
            return 0;
        }
        for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
            if (dm & (1u << drum)) {
                if ((size_t)(p + len - q) < ACID_DSEQ_STEPS) {
                    return 0;
                }
                q += ACID_DSEQ_STEPS;
            }
        }
    }
    if (q != p + len) {
        return 0;
    }

    acid_dseq_init(d);
    d->run = p[4] ? 1 : 0;
    d->edit = p[5] < ACID_DSEQ_PATS ? p[5] : 0;
    for (int pat = 0; pat < ACID_DSEQ_PATS; pat++) {
        int l = lenp[pat];
        int dv = divp[pat];
        int sw = swingp[pat];
        acid_dseq_set_cfg(d, pat, l ? l : 16, dv < ACID_DSEQ_DIVS ? dv : 0, sw <= ACID_DSEQ_SWING_MAX ? sw : 0);
    }
    const uint8_t *cells = p + 4 + 2 + ACID_DSEQ_PATS * 3;
    const uint8_t *reps = cells + ACID_DSEQ_ROWS * ACID_DSEQ_CELLS;
    for (int row = 0; row < ACID_DSEQ_ROWS; row++) {
        int rep = reps[row];
        acid_dseq_set_row(d, row, cells + row * ACID_DSEQ_CELLS, in(rep, 1, ACID_DSEQ_REP_MAX) ? rep : 1);
    }
    q = reps + ACID_DSEQ_ROWS + 1; // маска паттернов
    for (int pat = 0; pat < ACID_DSEQ_PATS; pat++) {
        if (!(mask & (1u << pat))) {
            continue;
        }
        uint8_t dm = *q++;
        for (int drum = 0; drum < ACID_DSEQ_DRUMS; drum++) {
            if (dm & (1u << drum)) {
                acid_dseq_set_pat_drum(d, pat, drum, q);
                q += ACID_DSEQ_STEPS;
            }
        }
    }
    memset(d->roll, 0, sizeof d->roll);
    song_start(d);
    return 1;
}
