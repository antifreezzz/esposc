#pragma once

// Вкладка MIX инструмента: встроенная страница псевдонимов (PL_PAGE_MIX_DRUMS, PL_PAGE_MIX_SYN1 и следом).
// Слот ведёт на ручку штатной страницы; своих значений у страницы нет, номера BSP тоже.

int pl_mix_is(int page);
// Цель слота enc (индекс энкодера 1..15) с учётом маршрута (для V3/V4 MIX). 1 - цель есть.
int pl_mix_target_route(int page, int enc, int type, int route, int *tpage, int *tenc);
// Цель слота enc (индекс энкодера 1..15). Совместимая обёртка без явного маршрута.
int pl_mix_target(int page, int enc, int type, int ltype, int *tpage, int *tenc);
