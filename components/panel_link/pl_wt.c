#include "pl_wt.h"

#include <math.h>
#include <string.h>

#include "pl_wave.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static uint8_t clamp255(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

void pl_wt_fill_corners(uint8_t pt[PL_WT_CELLS][PL_WT_POINTS])
{
    uint8_t c00[PL_WT_POINTS], c10[PL_WT_POINTS], c01[PL_WT_POINTS], c11[PL_WT_POINTS];
    memcpy(c00, pt[pl_wt_cell(0, 0)], PL_WT_POINTS);
    memcpy(c10, pt[pl_wt_cell(PL_WT_X - 1, 0)], PL_WT_POINTS);
    memcpy(c01, pt[pl_wt_cell(0, PL_WT_Y - 1)], PL_WT_POINTS);
    memcpy(c11, pt[pl_wt_cell(PL_WT_X - 1, PL_WT_Y - 1)], PL_WT_POINTS);

    const int dx = PL_WT_X - 1;
    const int dy = PL_WT_Y - 1;
    const int denom = dx * dy;
    for (int y = 0; y < PL_WT_Y; y++) {
        int wy1 = y, wy0 = dy - y;
        for (int x = 0; x < PL_WT_X; x++) {
            int wx1 = x, wx0 = dx - x;
            uint8_t *dst = pt[pl_wt_cell(x, y)];
            for (int i = 0; i < PL_WT_POINTS; i++) {
                int v = c00[i] * wx0 * wy0 + c10[i] * wx1 * wy0 + c01[i] * wx0 * wy1 + c11[i] * wx1 * wy1;
                dst[i] = clamp255((v + denom / 2) / denom);
            }
        }
    }
}

void pl_wt_init(uint8_t pt[PL_WT_CELLS][PL_WT_POINTS])
{
    pl_wave_preset(pt[pl_wt_cell(0, 0)], PL_WAVE_SIN);
    pl_wave_preset(pt[pl_wt_cell(PL_WT_X - 1, 0)], PL_WAVE_TRI);
    pl_wave_preset(pt[pl_wt_cell(0, PL_WT_Y - 1)], PL_WAVE_SAW);
    pl_wave_preset(pt[pl_wt_cell(PL_WT_X - 1, PL_WT_Y - 1)], PL_WAVE_SQR);
    pl_wt_fill_corners(pt);
}

void pl_wt_to_spec(const uint8_t pt[PL_WT_POINTS], uint8_t harms[PL_WT_HARMS])
{
    float mag[PL_WT_HARMS];
    float peak = 0.0f;
    const float k2pi = 2.0f * (float)M_PI / (float)PL_WT_POINTS;

    for (int h = 0; h < PL_WT_HARMS; h++) {
        float re = 0.0f, im = 0.0f;
        float w = k2pi * (float)(h + 1);
        for (int i = 0; i < PL_WT_POINTS; i++) {
            float s = (float)pt[i] - 128.0f;
            float a = w * (float)i;
            re += s * cosf(a);
            im += s * sinf(a);
        }
        float m = sqrtf(re * re + im * im);
        mag[h] = m;
        if (m > peak) {
            peak = m;
        }
    }
    if (peak < 1e-3f) {
        memset(harms, 0, PL_WT_HARMS);
        return;
    }
    float inv = 255.0f / peak;
    for (int h = 0; h < PL_WT_HARMS; h++) {
        harms[h] = clamp255((int)lrintf(mag[h] * inv));
    }
}

void pl_wt_from_spec(const uint8_t harms[PL_WT_HARMS], uint8_t pt[PL_WT_POINTS])
{
    float buf[PL_WT_POINTS];
    memset(buf, 0, sizeof buf);
    const float k2pi = 2.0f * (float)M_PI / (float)PL_WT_POINTS;

    float sum_h = 0.0f;
    for (int h = 0; h < PL_WT_HARMS; h++) {
        if (!harms[h]) {
            continue;
        }
        float amp = (float)harms[h];
        sum_h += amp;
        float w = k2pi * (float)(h + 1);
        for (int i = 0; i < PL_WT_POINTS; i++) {
            buf[i] += amp * sinf(w * (float)i);
        }
    }
    if (sum_h < 1e-3f) {
        memset(pt, 128, PL_WT_POINTS);
        return;
    }
    float peak = 0.0f;
    for (int i = 0; i < PL_WT_POINTS; i++) {
        float a = fabsf(buf[i]);
        if (a > peak) {
            peak = a;
        }
    }
    if (peak < 1e-6f) {
        memset(pt, 128, PL_WT_POINTS);
        return;
    }
    float scale = 120.0f / peak;
    for (int i = 0; i < PL_WT_POINTS; i++) {
        pt[i] = clamp255(128 + (int)lrintf(buf[i] * scale));
    }
}

void pl_wt_from_xy(const int16_t *xs, const int16_t *ys, int n, float angle_rad, uint8_t pt[PL_WT_POINTS])
{
    if (!xs || !ys || n < 2) {
        memset(pt, 128, PL_WT_POINTS);
        return;
    }
    // Замыкаем петлю: n отрезков (включая возврат от последней точки к первой).
    float total = 0.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float dx = (float)(xs[j] - xs[i]);
        float dy = (float)(ys[j] - ys[i]);
        total += sqrtf(dx * dx + dy * dy);
    }
    if (total < 1e-3f) {
        memset(pt, 128, PL_WT_POINTS);
        return;
    }

    float ca = cosf(angle_rad);
    float sa = sinf(angle_rad);
    float raw[PL_WT_POINTS];
    float mean = 0.0f;

    int seg = 0;
    float acc = 0.0f;
    float seg_len = 0.0f;
    {
        float dx = (float)(xs[1 % n] - xs[0]);
        float dy = (float)(ys[1 % n] - ys[0]);
        seg_len = sqrtf(dx * dx + dy * dy);
    }

    for (int k = 0; k < PL_WT_POINTS; k++) {
        float target = total * (float)k / (float)PL_WT_POINTS;
        while (seg < n - 1 && acc + seg_len < target) {
            acc += seg_len;
            seg++;
            int j = (seg + 1) % n;
            float dx = (float)(xs[j] - xs[seg]);
            float dy = (float)(ys[j] - ys[seg]);
            seg_len = sqrtf(dx * dx + dy * dy);
        }
        int j = (seg + 1) % n;
        float t = seg_len > 1e-6f ? (target - acc) / seg_len : 0.0f;
        if (t < 0.0f) {
            t = 0.0f;
        } else if (t > 1.0f) {
            t = 1.0f;
        }
        float x = (float)xs[seg] + ((float)xs[j] - (float)xs[seg]) * t;
        float y = (float)ys[seg] + ((float)ys[j] - (float)ys[seg]) * t;
        raw[k] = x * ca + y * sa;
        mean += raw[k];
    }
    mean *= 1.0f / (float)PL_WT_POINTS;

    float peak = 0.0f;
    for (int k = 0; k < PL_WT_POINTS; k++) {
        raw[k] -= mean;
        float a = fabsf(raw[k]);
        if (a > peak) {
            peak = a;
        }
    }
    if (peak < 1e-6f) {
        memset(pt, 128, PL_WT_POINTS);
        return;
    }
    float scale = 120.0f / peak;
    for (int k = 0; k < PL_WT_POINTS; k++) {
        pt[k] = clamp255(128 + (int)lrintf(raw[k] * scale));
    }
}
