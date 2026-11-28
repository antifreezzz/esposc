#pragma once

// Полоса из восьми барабанов для вкладок DRUMS SOUND и SEQ. Таблица ручек ведёт на настоящие
// страницы синта и энкодеры BSP (индексы с 1), поэтому правка, модуляция и link_page идут как раньше.

#define PL_DRUM_CARDS 12 // карточек на странице DRUMS SOUND (3x4 под полосой барабанов)

enum { PL_DRUM_KICK, PL_DRUM_SNARE, PL_DRUM_CLAP, PL_DRUM_HATS, PL_DRUM_CYM, PL_DRUM_TOMS, PL_DRUM_RIM,
       PL_DRUM_BELL, PL_DRUMS };

const char *pl_drum_name(int drum); // NULL вне 0..7
int pl_drum_page(int drum);         // страница ручек барабана, -1 вне 0..7
int pl_drum_count(int drum);        // число ручек барабана, 0 вне 0..7
// Сколько карточек барабана видно на странице pg (0..1), 0 вне диапазона.
int pl_drum_page_count(int drum, int pg);
// Ручка слота 0..count-1: страница и энкодер BSP (с 1). 1 - слот есть, 0 - вне диапазона.
int pl_drum_knob(int drum, int slot, int *page, int *enc);
// Ручка слота 0..PL_DRUM_CARDS-1 на странице pg барабана: 1 - слот есть, 0 - вне диапазона.
int pl_drum_page_knob(int drum, int pg, int slot, int *page, int *enc);
// Барабан страницы 1..5 по энкодеру BSP: для страницы 1 по таблице ручек, для 2..5 - единственный.
// enc < 1 или чужой для страницы 1 - первый барабан страницы. -1 - страница не барабанная.
int pl_drum_find(int page, int enc);
