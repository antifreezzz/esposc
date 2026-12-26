#pragma once
#include <stdint.h>

// Отдельный банк на голос. Страницы 0..31 и номера ручек старых проектов неизменны.
#define PL_SHAPE1 32
#define PL_TYPE_PETRI 25
#define PL_VOICES 4
enum {
    SH_OCT = 1, SH_TRANS, SH_FINE, SH_FILTER, SH_CUT, SH_RES, SH_ENV, SH_ATK,
    SH_DEC, SH_TRACK, SH_SAT, SH_ACC, SH_DRIVE, SH_TONE, SH_HOWL
};
enum {
    SH_NATIVE, SH_LP, SH_HP, SH_BP, SH_LP24, SH_LADDER, SH_FAT, SH_DIODE, SH_MODES
};
#define PL_SHAPE_DEFAULT {0, 64, 64, 64, SH_NATIVE, 82, 32, 0, 0, 64, 0, 0, 32, 0, 64, 0}

static inline int pl_is_shape(int page)
{
    return page >= PL_SHAPE1 && page < PL_SHAPE1 + PL_VOICES;
}

static inline int pl_shape_ok(int e, int v)
{
    if (e <= 0 || e >= 16 || v < 0 || v > 127) return 0;
    if (e == SH_FILTER) return v < SH_MODES;
    if (e == SH_OCT) return v >= 61 && v <= 67;
    if (e == SH_TRANS) return v >= 52 && v <= 76;
    return 1;
}

// Номер штатной ручки или 0, если параметр живёт только на SHAPE.
static inline int pl_shape_alias(int type, int e)
{
    if (e >= SH_DRIVE) return e;
    if (e == SH_TRANS && type != PL_TYPE_PETRI) return type == 0 ? 9 : 8;
    if (type == 0 || type == PL_TYPE_PETRI) {
        if (e >= SH_CUT && e <= SH_ENV) return e - SH_CUT + 2;
        if (e == SH_DEC) return 5;
        if (type == 0 && e == SH_ACC) return 6;
    }
    return 0;
}
