#pragma once
#include <stdint.h>

// Деление float на S3 - программный вызов (у FPU нет инструкции, GCC её не строит ни с какими флагами).
// На Xtensa: затравка recip0.s (8 бит) и два шага Ньютона, дальше точность float. Знак - по модулю:
// затравка считается от положительного, минус возвращается в конце.
// Иначе (ПК и тесты): начальное приближение битовым трюком (~5%), три шага Ньютона.
// x не 0, не бесконечность.
static inline float acid_rcp(float x)
{
#ifdef __XTENSA__
    float a = x < 0.0f ? -x : x, y;
    __asm__("recip0.s %0, %1" : "=f"(y) : "f"(a));
    y = y * (2.0f - a * y);
    y = y * (2.0f - a * y);
    return x < 0.0f ? -y : y;
#else
    union {
        float f;
        uint32_t i;
    } u = {x < 0.0f ? -x : x};
    u.i = 0x7EF311C3u - u.i;
    float a = x < 0.0f ? -x : x, y = u.f;
    y = y * (2.0f - a * y);
    y = y * (2.0f - a * y);
    y = y * (2.0f - a * y);
    return x < 0.0f ? -y : y;
#endif
}

// sin(2 pi p) для p в [0, 1) без libm: отражение в четверть периода, ряд до t^11 (ошибка ~1e-7).
static inline float acid_sin2pi(float p)
{
    float x = p - 0.5f; // sin(2 pi p) = -sin(2 pi x), x в [-0.5, 0.5)
    x = x > 0.25f ? 0.5f - x : (x < -0.25f ? -0.5f - x : x);
    float t = 6.28318531f * x, t2 = t * t;
    float s = t * (1.0f + t2 * (-1.6666667e-1f + t2 * (8.3333333e-3f + t2 * (-1.9841270e-4f +
                                                             t2 * (2.7557319e-6f + t2 * -2.5052108e-8f)))));
    return -s;
}

// Быстрый tanh (Паде 3/2), точен до ~2% и ровно +/-1 за |x| >= 3.
static inline float acid_tanh(float x)
{
    if (x > 3.0f) {
        return 1.0f;
    }
    if (x < -3.0f) {
        return -1.0f;
    }
    float x2 = x * x;
    return x * (27.0f + x2) * acid_rcp(27.0f + 9.0f * x2); // без программного деления
}

// Без libm в рендере: на плате вызовы tanf, exp2f, floorf из флэша стоили больше всего голоса (замер этапа 10).
// 2^x: целая часть в показатель, дробная - ряд Тейлора 4-й степени (ошибка до 7.5e-4 у f -> 1).
// Кривая зашита в эталонный звук: коэффициенты реверба и модальной ударки посчитаны ею, поэтому менять
// коэффициенты нельзя без пересъёмки эталонов (замер: разница демо -52 dBFS). Точный вариант ниже.
static inline float acid_exp2(float x)
{
    x = x < -60.0f ? -60.0f : x > 60.0f ? 60.0f : x;
#ifdef __XTENSA__
    // floor.s ar, fs, 0 пишет округлённое вниз целое в обычный регистр (AR), не в FPU: одна инструкция
    // вместо (int) с поправкой. Так же и в acid_exp2_acc.
    int i;
    __asm__("floor.s %0, %1, 0" : "=a"(i) : "f"(x));
#else
    int i = (int)x;
    i -= x < (float)i;
#endif
    float f = x - (float)i;
    float m = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
    union {
        float f;
        int32_t i;
    } u = {m};
    u.i += i * (1 << 23); // не сдвиг: у отрицательного i он не определён стандартом
    return u.f;
}

// 2^x для ручек и усилений (ошибка 3e-7): там 7.5e-4 прежней кривой слышны как сдвиг высоты слайда и воя.
// Минимакс 5-й степени на [0, 1), МНК с весом 1/2^f, свободный член нормирован в 1.
static inline float acid_exp2_acc(float x)
{
    x = x < -60.0f ? -60.0f : x > 60.0f ? 60.0f : x;
#ifdef __XTENSA__
    int i;
    __asm__("floor.s %0, %1, 0" : "=a"(i) : "f"(x));
#else
    int i = (int)x;
    i -= x < (float)i;
#endif
    float f = x - (float)i;
    float m = 1.0f + f * (0.693154853f + f * (0.240146535f + f * (0.0558359747f + f * (0.00898726068f +
                                                                                   f * 0.00187537688f))));
    union {
        float f;
        int32_t i;
    } u = {m};
    u.i += i * (1 << 23);
    return u.f;
}

// tan(x) для 0 <= x < 1.42 (частота до 0.45 sr): Паде 3/2, ошибка до ~3% у верхнего края.
static inline float acid_tan(float x)
{
    float x2 = x * x;
    return x * (15.0f - x2) * acid_rcp(15.0f - 6.0f * x2); // без программного деления
}

// tan(x) с точностью float для 0 <= x < 1.42: Паде 5/6 (ошибка ~4e-7) и acid_rcp вместо деления. Для срезов на
// управляющей частоте, где 3% у acid_tan слышны как сдвиг среза.
static inline float acid_tan_fine(float x)
{
    float x2 = x * x;
    float num = x * (10395.0f + x2 * (-1260.0f + 21.0f * x2));
    float den = 10395.0f + x2 * (-4725.0f + x2 * (210.0f - x2));
    return num * acid_rcp(den);
}
