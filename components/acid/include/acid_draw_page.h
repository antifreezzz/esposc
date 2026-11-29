#pragma once
#include <stdint.h>

#include "acid_draw.h"

// Страница user data для WAVETABLE (Plaits): 64 байта карты и 15 интегрированных волн по 132 int16.
// Буфер должен быть выровнен на 4: движок читает из него int16.
#define ACID_DRAW_PAGE_SIZE 4096
#define ACID_DRAW_PAGE_WAVES 15

void acid_draw_page_build(const acid_draw_t *d, uint8_t *page);
