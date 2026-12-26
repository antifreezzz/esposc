#pragma once

#include <stdint.h>

#include "acid_poly_tail.h"

// Нативный полифонический VA-движок (тип 27 POLY VA): 6 голосов внутри одного слота.
// Голос: два PolyBLEP-осциллятора (пила/импульс/треугольник, расстройка и ширина),
// суб-осциллятор на октаву ниже, 2-полюсный TPT SVF (LP) с AD-огибающей фильтра
// и ADSR-огибающей громкости. 11 ручек движка: E3..E13 (E9 - TRANS), E14..16 - общий перегруз.
// Ноль malloc/локов/логов, без libm и делений в сэмпле (только acid_rcp/tan_fine/exp2).
// 6 голосов выбрано под бюджет 250-350 мкс/блок и RAM ~1 КБ на голос синта (в union).

#define ACID_POLY_VA_VOICES 6

// Индексы ручек = энкодеры страницы синта (E1 индекс 0).
enum {
    ACID_PVA_WAVE = 2,   // E3: пила / импульс / треугольник
    ACID_PVA_PW_DET = 3, // E4: ширина импульса / расстройка второго осциллятора
    ACID_PVA_CUTOFF = 4, // E5: срез
    ACID_PVA_RESO = 5,   // E6: резонанс
    ACID_PVA_FENV = 6,   // E7: глубина огибающей фильтра
    ACID_PVA_FDEC = 7,   // E8: спад огибающей фильтра
    ACID_PVA_TRANS = 8,  // E9: транспозиция (обрабатывает синт, движок хранит сырое)
    ACID_PVA_ATK = 9,    // E10: атака громкости
    ACID_PVA_DEC = 10,   // E11: спад громкости
    ACID_PVA_SUS = 11,   // E12: sustain
    ACID_PVA_REL = 12,   // E13: отпускание
};

typedef struct {
    uint32_t age;    // порядок нажатия для voice stealing
    int note;        // сырая MIDI-нота голоса, -1 свободен
    int gate;        // 1 удерживается, 0 релиз
    int stage;       // 0 атака, 1 спад, 2 sustain, 3 релиз
    int active;      // голос ещё звучит
    float hz;        // частота ноты
    float vel;       // 0..1
    float accent;    // множитель акцента
    float phase1, phase2, phase3;
    float inc1, inc2, inc3;
    float idt1, idt2, idt3;
    float amp;       // ADSR-огибающая громкости
    float fenv;      // AD-огибающая фильтра 0..1
    float ic1, ic2;  // состояние TPT SVF
    float g, k, a1, a2, a3;
    int ctrl;        // сброшен в 0 при смене частоты/параметров (совместимость)
    int wave_mode;   // снимок формы голоса
    float last; // последний вклад голоса в сумму до общей обработки
} acid_poly_va_voice_t;

typedef struct {
    float sr, inv_sr;
    uint8_t raw[16]; // ручки E1..E16, используются 2..12
    int wave_mode;   // 0 пила, 1 импульс, 2 треугольник
    float pw;        // ширина импульса
    float detune;    // отношение частоты второго осциллятора
    float cutoff_hz; // базовый срез
    float res_k;     // 1/Q для SVF
    float fenv_oct;  // глубина огибающей фильтра, октав
    float fdec_coef; // спад фильтра за сэмпл
    float att_rate;  // прирост атаки за сэмпл (линейная)
    float dec_coef;  // коэффициент спада громкости
    float rel_coef;  // коэффициент отпускания
    float sus;       // уровень sustain 0..1
    float base_a1, base_a2, base_a3; // кеш SVF при fenv = 0 (без exp2/tan/rcp)
    uint32_t age;    // счётчик нажатий
    acid_poly_va_voice_t v[ACID_POLY_VA_VOICES];
    acid_poly_tail_t tail;
} acid_poly_va_t;

void acid_poly_va_init(acid_poly_va_t *e, float sr);
void acid_poly_va_reset(acid_poly_va_t *e);
void acid_poly_va_set_rate(acid_poly_va_t *e, float sr);
void acid_poly_va_note_on(acid_poly_va_t *e, int note, float hz, float vel, int accent);
void acid_poly_va_note_off(acid_poly_va_t *e, int note);
void acid_poly_va_notes_off(acid_poly_va_t *e);
// Перестройка удерживаемого голоса ноты note на новую частоту без перезапуска.
void acid_poly_va_retune(acid_poly_va_t *e, int note, float hz);
void acid_poly_va_set_param(acid_poly_va_t *e, int param_id, uint8_t raw_val);
// Заполняет out[n] суммой голосов; возвращает 1, если в куске был хоть один активный голос (0 - тишина с начала).
int acid_poly_va_render(acid_poly_va_t *e, float *out, int n);
int acid_poly_va_active(const acid_poly_va_t *e);
int acid_poly_va_voices_active(const acid_poly_va_t *e);
