#pragma once

#include "acid_synth.h"

// Маршрутизация нот и голосов voice[0..3]: OWN / LAYER / DUO / POLY, стек удерживаемых нот,
// дребезг пэдов BSP, дрон и перестройка по тональности. Только фаза событий: без локов, аллокаций и логов.

// Новая нота голоса: со слайдом только глайд, без него перезапуск огибающих.
void acid_router_voice_note(acid_synth_t *s, acid_voice_t *v, int note, int accent, int slide);

// Нота дорожки synth (0..3): если голос в OWN, раздаётся ему и ведомым LAYER/DUO/POLY целевого голоса.
void acid_router_note(acid_synth_t *s, int synth, int on, int note, int vel);
// То же с маской затронутых голосов (для артикуляции секвенсера) и exact отпусканием без окна дребезга.
int acid_router_note_mask_ex(acid_synth_t *s, int synth, int on, int note, int vel, int exact);
int acid_router_note_mask(acid_synth_t *s, int synth, int on, int note, int vel);
// Аккорды CHORD (страница BUS 13) по ладу TONAL: notes[0..3], возвращает число нот.
int acid_router_chord_notes(const acid_synth_t *s, int base, int *out);
// У лидера synth есть POLY-ведомые.
int acid_router_poly_active(const acid_synth_t *s, int synth);

// Канал MIDI -> синт/дорожка 0..3 (каналы 5..8), -1 - не нота синта.
int acid_router_midi_channel(int ch);

// MIDI note-on/off: ведение bsp_held и отпускание с оглядкой на секвенсер.
void acid_router_midi_on(acid_synth_t *s, int synth, int note, int vel);
void acid_router_midi_off(acid_synth_t *s, int synth, int note);

// Удерживает ли BSP эту ноту на синте/дорожке synth (0..3).
int acid_router_bsp_held(const acid_synth_t *s, int synth, int note);

// Синхронизация стека нот слоя с синтом при включении слоя.
void acid_router_layer_sync(acid_voice_t *lv, const acid_voice_t *v);

// Смена маршрута голоса: mode ACID_ROUTE_*, target 0..3. Цель LAYER/DUO/POLY обязана быть в OWN и не равна
// самому голосу; уход голоса из OWN сбрасывает зависимые голоса в OWN. Сбрасывает залипшие ноты и подключает
// свою дорожку секвенсера при переходе в OWN.
void acid_router_set_route(acid_synth_t *s, int voice, int mode, int target);
int acid_router_route(const acid_synth_t *s, int voice);
int acid_router_route_target(const acid_synth_t *s, int voice);

// Отпустить все ноты и сбросить bsp_held (паника, хвосты доигрывают без щелчка).
void acid_router_notes_off(acid_synth_t *s);

// Дрон: 1 - бесконечное звучание синтов и слоёв под управлением TONAL, 0 - отпустить.
void acid_router_set_drone(acid_synth_t *s, int on);
// Перестройка дрона по TONAL и TRANS (граница такта, ручки, строй).
void acid_router_retune(acid_synth_t *s, int leader);
void acid_router_drone_retune(acid_synth_t *s);

// Граница шага слоя тональности: звучащие ноты по режиму энкодера 6, свежая нота - сразу на новый шаг.
void acid_router_tonal_boundary(acid_synth_t *s);
