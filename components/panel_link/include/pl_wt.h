#pragma once
#include <stdint.h>

#include "pl_proto.h"

// 2D-вейвтейбл 4x4 для типа синта DRAW: общие таблицы и математика панели и синта.
// Ячейка (x, y) лежит по индексу y * PL_WT_X + x (0..15). Точки 0..255, 128 - ноль.

#define PL_WT_HARMS 16 // число гармоник в спектральной плоскости SPEC

static inline int pl_wt_cell(int x, int y)
{
    return y * PL_WT_X + x;
}

// Заполнение по умолчанию: 4 угла SIN / TRI / SAW / SQR и билинейный морфинг между ними.
void pl_wt_init(uint8_t pt[PL_WT_CELLS][PL_WT_POINTS]);

// Билинейная интерполяция всех 16 ячеек по 4 углам (0,0), (3,0), (0,3), (3,3).
void pl_wt_fill_corners(uint8_t pt[PL_WT_CELLS][PL_WT_POINTS]);

// Анализ спектра (ДПФ): амплитуды первых PL_WT_HARMS гармоник (1..16), нормированные в 0..255.
void pl_wt_to_spec(const uint8_t pt[PL_WT_POINTS], uint8_t harms[PL_WT_HARMS]);

// Синтез волны из спектра (обратное ДПФ по синусам гармоник 1..16), нормировка вокруг 128.
void pl_wt_from_spec(const uint8_t harms[PL_WT_HARMS], uint8_t pt[PL_WT_POINTS]);

// Преобразование замкнутой 2D-кривой (XY-петли) в периодическую волну:
// равномерная передискретизация по длине дуги и проекция на ось (cos(angle), sin(angle)).
void pl_wt_from_xy(const int16_t *xs, const int16_t *ys, int n, float angle_rad, uint8_t pt[PL_WT_POINTS]);
