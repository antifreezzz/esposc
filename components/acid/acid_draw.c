#include "acid_draw.h"

#include <string.h>

#include "pl_wave.h"

_Static_assert(ACID_DRAW_POINTS == PL_WAVE_POINTS && ACID_DRAW_SLOTS == PL_WAVE_SLOTS,
               "panel and synth waveform sizes must match");

static const uint8_t MAGIC[4] = {'D', 'W', '1', 1};

static uint8_t clamp255(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

int acid_draw_slot_ok(int slot)
{
    return slot >= 0 && slot < ACID_DRAW_SLOTS;
}

void acid_draw_init(acid_draw_t *d)
{
    memset(d, 0, sizeof *d);
    pl_wave_init(d->pt);
    d->save = 0;
    d->used = 0;
}

int acid_draw_preset(acid_draw_t *d, int slot, int p)
{
    if (!acid_draw_slot_ok(slot) || p < 0 || p >= ACID_DRAW_PRESETS) {
        return 0;
    }
    pl_wave_preset(d->pt[slot], p);
    d->save = 1;
    d->used = 1;
    return 1;
}

int acid_draw_put(acid_draw_t *d, int slot, int idx, int v)
{
    if (!acid_draw_slot_ok(slot) || idx < 0 || idx >= ACID_DRAW_POINTS) {
        return 0;
    }
    uint8_t n = clamp255(v);
    if (d->pt[slot][idx] != n) {
        d->pt[slot][idx] = n;
        d->save = 1;
    }
    d->used = 1;
    return 1;
}

int acid_draw_set(acid_draw_t *d, int slot, const uint8_t pts[ACID_DRAW_POINTS], int user_edit)
{
    if (!acid_draw_slot_ok(slot) || !pts) {
        return 0;
    }
    if (memcmp(d->pt[slot], pts, ACID_DRAW_POINTS) != 0) {
        memcpy(d->pt[slot], pts, ACID_DRAW_POINTS);
        d->save = 1;
    }
    if (user_edit && !d->used) {
        d->used = 1;
        d->save = 1;
    }
    return 1;
}

void acid_draw_clear(acid_draw_t *d, int slot)
{
    if (!acid_draw_slot_ok(slot)) {
        return;
    }
    pl_wave_clear(d->pt[slot]);
    d->save = 1;
    d->used = 1;
}

void acid_draw_smooth(acid_draw_t *d, int slot)
{
    if (!acid_draw_slot_ok(slot)) {
        return;
    }
    pl_wave_smooth(d->pt[slot]);
    d->save = 1;
    d->used = 1;
}

void acid_draw_normalize(acid_draw_t *d, int slot)
{
    if (!acid_draw_slot_ok(slot)) {
        return;
    }
    pl_wave_normalize(d->pt[slot]);
    d->save = 1;
    d->used = 1;
}

float acid_draw_value(const acid_draw_t *d, int slot, float phase)
{
    if (!acid_draw_slot_ok(slot)) {
        return 0.0f;
    }
    return pl_wave_value(d->pt[slot], phase);
}

int acid_draw_take_save(acid_draw_t *d)
{
    int s = d->save;
    d->save = 0;
    return s;
}

size_t acid_draw_export(const acid_draw_t *d, void *buf, size_t cap)
{
    if (cap < ACID_DRAW_BLOB) {
        return 0;
    }
    uint8_t *b = buf;
    memcpy(b, MAGIC, sizeof MAGIC);
    b += sizeof MAGIC;
    *b++ = d->used ? 1 : 0;
    memcpy(b, d->pt, sizeof d->pt);
    return ACID_DRAW_BLOB;
}

int acid_draw_import(acid_draw_t *d, const void *buf, size_t len)
{
    const uint8_t *b = buf;
    if (len != ACID_DRAW_BLOB || memcmp(b, MAGIC, sizeof MAGIC) != 0 || b[4] > 1) {
        return 0;
    }
    acid_draw_t t;
    memset(&t, 0, sizeof t);
    t.used = b[4];
    memcpy(t.pt, b + 5, sizeof t.pt);
    t.save = 0;
    *d = t;
    return 1;
}
