#pragma once

#include <stdint.h>

#include "acid_poly_tail.h"

// Нативный полифонический Rhodes/DX-FM электропиано (тип 28 POLY EP): 6 голосов внутри слота.
// 256-точечная таблица синуса (линейная интерполяция, 0 libm), FM-модулятор звона (tine, 14:1)
// с кейтрекингом индекса от ноты, bark-атака от силы, tremolo, tilt EQ, ноль сэмплов во флэше.
// 11 ручек E3..E13 (E9 - TRANS), E14..16 - общий перегруз. Ноль malloc/локов/логов.

#define ACID_POLY_EP_VOICES 6

enum {
    ACID_PEP_CHAR = 2,   // E3: Rhodes <-> DX-FM
    ACID_PEP_TINE = 3,   // E4: индекс FM / звон
    ACID_PEP_BARK = 4,   // E5: жёсткость bark-атаки от velocity
    ACID_PEP_BELL = 5,   // E6: спад звона
    ACID_PEP_DECAY = 6,  // E7: спад громкости
    ACID_PEP_REL = 7,    // E8: отпускание
    ACID_PEP_TRANS = 8,  // E9: транспозиция (обрабатывает синт)
    ACID_PEP_TREM_R = 9, // E10: скорость тремоло
    ACID_PEP_TREM_D = 10,// E11: глубина тремоло
    ACID_PEP_BRIGHT = 11,// E12: tilt EQ (яркость)
    ACID_PEP_DETUNE = 12,// E13: расстройка второго слоя
};

typedef struct {
    uint32_t age;
    int note, gate, stage, active;
    float hz, vel, accent;
    float keytrack;  // множитель индекса FM по высоте ноты
    float fm_index;  // индекс FM после кейтрекинга
    float phase1, phase2, mod_phase;
    float inc1, inc2, incm;
    float amp, tine_env, bark_env;
    int ctrl;
    float last; // последний вклад голоса в сумму до общей обработки
} acid_poly_ep_voice_t;

typedef struct {
    float sr, inv_sr;
    uint8_t raw[16];
    float char_norm, tine_norm, bark_norm;
    float bell_coef, bark_coef, decay_coef, rel_coef, att_rate;
    float trem_inc, trem_depth, trem_phase;
    float tilt, tilt_coef, detune;
    float lp;        // состояние моно tilt EQ
    uint32_t age;
    acid_poly_ep_voice_t v[ACID_POLY_EP_VOICES];
    acid_poly_tail_t tail;
} acid_poly_ep_t;

void acid_poly_ep_init(acid_poly_ep_t *e, float sr);
void acid_poly_ep_reset(acid_poly_ep_t *e);
void acid_poly_ep_set_rate(acid_poly_ep_t *e, float sr);
void acid_poly_ep_note_on(acid_poly_ep_t *e, int note, float hz, float vel, int accent);
void acid_poly_ep_note_off(acid_poly_ep_t *e, int note);
void acid_poly_ep_notes_off(acid_poly_ep_t *e);
// Перестройка удерживаемого голоса ноты note на новую частоту без перезапуска.
void acid_poly_ep_retune(acid_poly_ep_t *e, int note, float hz);
void acid_poly_ep_set_param(acid_poly_ep_t *e, int param_id, uint8_t raw_val);
int acid_poly_ep_render(acid_poly_ep_t *e, float *out, int n);
int acid_poly_ep_active(const acid_poly_ep_t *e);
int acid_poly_ep_voices_active(const acid_poly_ep_t *e);
