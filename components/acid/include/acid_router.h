#pragma once

#include "acid_synth.h"

// Маршрутизация нот и голосов (слоты 0-1, слои 2-3): OWN / LAYER / DUO, стек удерживаемых нот,
// дребезг пэдов BSP, дрон и перестройка по тональности. Только фаза событий: без локов, аллокаций и логов.

// Новая нота голоса: со слайдом только глайд, без него перезапуск огибающих.
void acid_router_voice_note(acid_synth_t *s, acid_voice_t *v, int note, int accent, int slide);

// Нота синта/дорожки (0..3): слот и слои с учетом layer_route.
void acid_router_note(acid_synth_t *s, int synth, int on, int note, int vel);

// Канал MIDI -> синт/дорожка 0..3 (каналы 5..8), -1 - не нота синта.
int acid_router_midi_channel(int ch);

// MIDI note-on/off: ведение bsp_held и отпускание с оглядкой на секвенсер.
void acid_router_midi_on(acid_synth_t *s, int synth, int note, int vel);
void acid_router_midi_off(acid_synth_t *s, int synth, int note);

// Удерживает ли BSP эту ноту на синте/дорожке synth (0..3).
int acid_router_bsp_held(const acid_synth_t *s, int synth, int note);

// Синхронизация стека нот слоя с синтом при включении слоя.
void acid_router_layer_sync(acid_voice_t *lv, const acid_voice_t *v);

// Смена маршрута слоя: сбрасывает залипшие ноты слоя и подключает свою дорожку секвенсера.
void acid_router_set_route(acid_synth_t *s, int layer_idx, int route);
int acid_router_route(const acid_synth_t *s, int layer_idx);

// Отпустить все ноты и сбросить bsp_held (паника, хвосты доигрывают без щелчка).
void acid_router_notes_off(acid_synth_t *s);

// Дрон: 1 - бесконечное звучание синтов и слоёв под управлением TONAL, 0 - отпустить.
void acid_router_set_drone(acid_synth_t *s, int on);
// Перестройка дрона по TONAL и TRANS (граница такта, ручки, строй).
void acid_router_drone_retune(acid_synth_t *s);

// Граница шага слоя тональности: звучащие ноты по режиму энкодера 6, свежая нота - сразу на новый шаг.
void acid_router_tonal_boundary(acid_synth_t *s);
