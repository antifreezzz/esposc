#pragma once

// При вытеснении голос начинает атаку с нуля. Сводим остаток прежнего
// сигнала к нулю за 1,33 мс, без второго осциллятора и задержки новой ноты.
typedef struct {
    float value, step;
    int left;
} acid_poly_tail_t;

static inline void acid_poly_tail_add(acid_poly_tail_t *tail, float last, float sr)
{
    if (last == 0.0f) return;
    tail->value += last; // несколько замен до следующего рендера
    tail->left = sr < 36000.0f ? 32 : 64;
    tail->step = tail->value * (tail->left == 32 ? 1.0f / 32.0f : 1.0f / 64.0f);
}

static inline void acid_poly_tail_mix(acid_poly_tail_t *tail, float *out, int n)
{
    if (!tail->left) return;
    int count = n < tail->left ? n : tail->left;
    float x = tail->value;
    for (int i = 0; i < count; i++) {
        out[i] += x;
        x -= tail->step;
    }
    tail->left -= count;
    tail->value = tail->left ? x : 0.0f;
}
