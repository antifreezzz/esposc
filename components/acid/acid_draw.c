#include "acid_draw.h"

#include <math.h>
#include <string.h>

static const uint8_t MAGIC[4] = {'D', 'W', '1', 1};

static uint8_t clamp255(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

int acid_draw_slot_ok(int slot)
{
    return slot >= 0 && slot < ACID_DRAW_SLOTS;
}

static void preset(acid_draw_t *d, int slot, int p)
{
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        int v;
        switch (p) {
        case ACID_DRAW_SIN:
            v = 128 + (int)lrintf(100.0f * sinf(2.0f * (float)M_PI * (float)i / (float)ACID_DRAW_POINTS));
            break;
        case ACID_DRAW_TRI:
            if (i < 32) {
                v = 128 + 100 * i / 32;
            } else if (i < 64) {
                v = 228 - 100 * (i - 32) / 32;
            } else if (i < 96) {
                v = 128 - 100 * (i - 64) / 32;
            } else {
                v = 28 + 100 * (i - 96) / 32;
            }
            break;
        case ACID_DRAW_SAW:
            v = 228 - 200 * i / 127;
            break;
        default:
            v = i < ACID_DRAW_POINTS / 2 ? 228 : 28;
            break;
        }
        d->pt[slot][i] = clamp255(v);
    }
}

void acid_draw_init(acid_draw_t *d)
{
    memset(d, 0, sizeof *d);
    for (int s = 0; s < ACID_DRAW_SLOTS; s++) {
        preset(d, s, s < ACID_DRAW_PRESETS ? s : ACID_DRAW_SIN);
    }
    d->save = 0;
    d->used = 0;
}

int acid_draw_preset(acid_draw_t *d, int slot, int p)
{
    if (!acid_draw_slot_ok(slot) || p < 0 || p >= ACID_DRAW_PRESETS) {
        return 0;
    }
    preset(d, slot, p);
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
    memset(d->pt[slot], 128, ACID_DRAW_POINTS);
    d->save = 1;
    d->used = 1;
}

void acid_draw_smooth(acid_draw_t *d, int slot)
{
    if (!acid_draw_slot_ok(slot)) {
        return;
    }
    uint8_t tmp[ACID_DRAW_POINTS];
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        int a = d->pt[slot][(i + ACID_DRAW_POINTS - 1) % ACID_DRAW_POINTS];
        int b = d->pt[slot][i];
        int c = d->pt[slot][(i + 1) % ACID_DRAW_POINTS];
        tmp[i] = (uint8_t)((a + 2 * b + c + 2) / 4);
    }
    memcpy(d->pt[slot], tmp, sizeof tmp);
    d->save = 1;
    d->used = 1;
}

void acid_draw_normalize(acid_draw_t *d, int slot)
{
    if (!acid_draw_slot_ok(slot)) {
        return;
    }
    int lo = 255, hi = 0;
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        lo = d->pt[slot][i] < lo ? d->pt[slot][i] : lo;
        hi = d->pt[slot][i] > hi ? d->pt[slot][i] : hi;
    }
    int center = (lo + hi) / 2;
    int half = center - lo > hi - center ? center - lo : hi - center;
    if (half < 1) {
        half = 1;
    }
    for (int i = 0; i < ACID_DRAW_POINTS; i++) {
        d->pt[slot][i] = clamp255(128 + ((int)d->pt[slot][i] - center) * 120 / half);
    }
    d->save = 1;
    d->used = 1;
}

float acid_draw_value(const acid_draw_t *d, int slot, float phase)
{
    if (!acid_draw_slot_ok(slot)) {
        return 0.0f;
    }
    while (phase < 0.0f) {
        phase += 1.0f;
    }
    while (phase >= 1.0f) {
        phase -= 1.0f;
    }
    float x = phase * (float)ACID_DRAW_POINTS;
    int i = (int)x;
    float f = x - (float)i;
    int a = d->pt[slot][i & (ACID_DRAW_POINTS - 1)];
    int b = d->pt[slot][(i + 1) & (ACID_DRAW_POINTS - 1)];
    return ((float)a + ((float)b - (float)a) * f - 128.0f) * (1.0f / 127.0f);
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
