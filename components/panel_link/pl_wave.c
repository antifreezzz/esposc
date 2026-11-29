#include "pl_wave.h"

#include <math.h>
#include <string.h>

static uint8_t clamp255(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

void pl_wave_preset(uint8_t pt[PL_WAVE_POINTS], int preset)
{
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        int v;
        switch (preset) {
        case PL_WAVE_SIN:
            v = 128 + (int)lrintf(100.0f * sinf(2.0f * (float)M_PI * (float)i / (float)PL_WAVE_POINTS));
            break;
        case PL_WAVE_TRI:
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
        case PL_WAVE_SAW:
            v = 228 - 200 * i / 127;
            break;
        case PL_WAVE_SQR:
            v = i < PL_WAVE_POINTS / 2 ? 228 : 28;
            break;
        default:
            v = 128;
            break;
        }
        pt[i] = clamp255(v);
    }
}

void pl_wave_init(uint8_t pt[PL_WAVE_SLOTS][PL_WAVE_POINTS])
{
    for (int s = 0; s < PL_WAVE_SLOTS; s++) {
        pl_wave_preset(pt[s], s);
    }
}

void pl_wave_clear(uint8_t pt[PL_WAVE_POINTS])
{
    memset(pt, 128, PL_WAVE_POINTS);
}

void pl_wave_smooth(uint8_t pt[PL_WAVE_POINTS])
{
    uint8_t tmp[PL_WAVE_POINTS];
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        int a = pt[(i + PL_WAVE_POINTS - 1) % PL_WAVE_POINTS];
        int b = pt[i];
        int c = pt[(i + 1) % PL_WAVE_POINTS];
        tmp[i] = (uint8_t)((a + 2 * b + c + 2) / 4);
    }
    memcpy(pt, tmp, sizeof tmp);
}

void pl_wave_normalize(uint8_t pt[PL_WAVE_POINTS])
{
    int lo = 255, hi = 0;
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        lo = pt[i] < lo ? pt[i] : lo;
        hi = pt[i] > hi ? pt[i] : hi;
    }
    int center = (lo + hi) / 2;
    int half = center - lo > hi - center ? center - lo : hi - center;
    if (half < 1) {
        half = 1;
    }
    for (int i = 0; i < PL_WAVE_POINTS; i++) {
        pt[i] = clamp255(128 + ((int)pt[i] - center) * 120 / half);
    }
}

float pl_wave_value(const uint8_t pt[PL_WAVE_POINTS], float phase)
{
    while (phase < 0.0f) {
        phase += 1.0f;
    }
    while (phase >= 1.0f) {
        phase -= 1.0f;
    }
    float x = phase * (float)PL_WAVE_POINTS;
    int i = (int)x;
    float f = x - (float)i;
    int a = pt[i & (PL_WAVE_POINTS - 1)];
    int b = pt[(i + 1) & (PL_WAVE_POINTS - 1)];
    float v = ((float)a + ((float)b - (float)a) * f - 128.0f) * (1.0f / 127.0f);
    return v < -1.0f ? -1.0f : v > 1.0f ? 1.0f : v;
}
