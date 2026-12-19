#pragma once

#include "acid_synth.h"

// Раскладка работы двух ядер на кусок: ударка куска может считаться на ядре 0 (до первого барьера),
// слой синта - на ядре 1 (после эффектов, на кусок вперёд). На звук не влияет: владелец участка
// меняется только между кусками, барьеры те же.
typedef struct {
    int8_t drums_c0;  // 1 - ударка куска на ядре 0
    int8_t layer0_c1; // 1 - слой синта 1 на ядре 1
    int8_t layer1_c1; // 1 - слой синта 2 на ядре 1
} acid_split_t;

// Измеренная цена участков за кусок, мкс. Нули - участок молчит.
typedef struct {
    int side, rev, slot1, layer0, layer1; // что считает ядро 0
    int ev, v1, fx, drums;                // что считает ядро 1
} acid_split_cost_t;

// Раскладка с наименьшим худшим ядром. При равных ценах остаётся базовая (всё на своих местах),
// чтобы владение участками не дёргалось каждый блок.
acid_split_t acid_split_choose(const acid_split_cost_t *c);

// Цены моделей на ESP32-S3, мкс на блок 96 сэмплов.
#define ACID_CORE0_ECO_US 1650 // 3 * 550 мкс на блок 96 сэмплов: порог качества голосов ядра 0
#define ACID_303_COST_US 146   // встроенный 303
#define DRIVE_COST_US 195      // перегруз слота за блок 96 сэмплов
#define PETRI_COST_US 350      // чашка Петри за блок 96 сэмплов
#define DRAW_COST_US 180       // DRAW за блок 96 сэмплов
extern const uint16_t PLAITS_COST_US[24];

// Табличная цена голоса по выбранному типу и активному перегрузу (0 - выключен/вне диапазона).
int acid_sched_slot_cost_us(const acid_voice_t *v);

// Приоритет слоёв V3/V4: своя дорожка > DUO > слой, при равной роли V3 выше V4.
int acid_sched_layer_prio(const acid_synth_t *s, int k);

// Auto-Eco: приоритетное понижение частоты слоёв V3/V4 ядра 0 по ценам моделей.
void acid_sched_auto_eco(acid_synth_t *s);
