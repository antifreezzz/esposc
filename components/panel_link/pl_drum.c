#include "pl_drum.h"

#include <stddef.h>
#include <stdint.h>

// Порядок и состав полосы: KICK | SNARE | CLAP | HATS | CYM | TOMS | RIM | BELL.
static const char *const NAME[PL_DRUMS] = {"KICK", "SNARE", "CLAP", "HATS", "CYM", "TOMS", "RIM", "BELL"};
static const uint8_t PAGE[PL_DRUMS] = {1, 1, 1, 1, 2, 3, 4, 5};

// Ручки барабана по порядку энкодеров BSP (с 1). Пустые подписи страницы пропущены.
static const uint8_t KNOB[PL_DRUMS][15] = {
    [PL_DRUM_KICK] = {1, 2, 3, 4},
    [PL_DRUM_SNARE] = {10, 11, 12, 15},
    [PL_DRUM_CLAP] = {8, 9, 14},
    [PL_DRUM_HATS] = {5, 6, 7, 13},
    [PL_DRUM_CYM] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10},
    [PL_DRUM_TOMS] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    [PL_DRUM_RIM] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13},
    [PL_DRUM_BELL] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13},
};
static const uint8_t COUNT[PL_DRUMS] = {4, 4, 3, 4, 10, 15, 13, 13};

const char *pl_drum_name(int drum)
{
    return drum >= 0 && drum < PL_DRUMS ? NAME[drum] : NULL;
}

int pl_drum_page(int drum)
{
    return drum >= 0 && drum < PL_DRUMS ? PAGE[drum] : -1;
}

int pl_drum_count(int drum)
{
    return drum >= 0 && drum < PL_DRUMS ? COUNT[drum] : 0;
}

int pl_drum_page_count(int drum, int pg)
{
    if (drum < 0 || drum >= PL_DRUMS || pg < 0) {
        return 0;
    }
    int left = COUNT[drum] - pg * PL_DRUM_CARDS;
    return left <= 0 ? 0 : left > PL_DRUM_CARDS ? PL_DRUM_CARDS : left;
}

int pl_drum_knob(int drum, int slot, int *page, int *enc)
{
    if (drum < 0 || drum >= PL_DRUMS || slot < 0 || slot >= COUNT[drum]) {
        return 0;
    }
    if (page) {
        *page = PAGE[drum];
    }
    if (enc) {
        *enc = KNOB[drum][slot];
    }
    return 1;
}

int pl_drum_page_knob(int drum, int pg, int slot, int *page, int *enc)
{
    if (pg < 0 || slot < 0 || slot >= PL_DRUM_CARDS) {
        return 0;
    }
    return pl_drum_knob(drum, pg * PL_DRUM_CARDS + slot, page, enc);
}

int pl_drum_find(int page, int enc)
{
    int first = -1;
    for (int d = 0; d < PL_DRUMS; d++) {
        if (PAGE[d] != page) {
            continue;
        }
        if (first < 0) {
            first = d;
        }
        if (enc >= 1 && enc <= 15) {
            for (int s = 0; s < COUNT[d]; s++) {
                if (KNOB[d][s] == enc) {
                    return d;
                }
            }
        }
    }
    return first;
}
