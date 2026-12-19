#pragma once

#include <stddef.h>
#include <stdint.h>

// Управление голосом на подкусок: высота, глайд, гейт, ретриггер и акцент.
typedef struct {
    float pitch_log2;      // высота в начале подкуска
    float pitch_inc;       // приращение log2 за сэмпл (глайд / seq_inc)
    int gate;              // открыт ли гейт в этом подкуске
    int retrig;            // флаг ретриггера в начале подкуска
    int accent;            // акцент текущей ноты
} acid_voice_ctl_t;

// Модуляция общего фильтра голоса на подкусок (например, от PETRI).
typedef struct {
    float cut_oct_mod;     // модуляция среза
    float res_mod;         // модуляция резонанса
    float env_mod;         // модуляция огибающей
} acid_vfilt_ctl_t;

// Движок голоса. Вызовы ops идут не чаще раза на подкусок (<= CTRL_BLOCK), никогда на сэмпл:
// иначе косвенные вызовы на Xtensa съедят бюджет рендера.
typedef struct {
    const char *name;
    uint8_t is_poly;       // 0: моно (общий стек нот/глайд), 1: внутренний поли/пара-аллокатор
    uint8_t uses_vfilt;    // 1: напрямую использует общий фильтр/огибающую голоса
    uint16_t cost_us_48k;  // табличная оценка стоимости блока 96 сэмплов на 48 кГц
    void (*init)(void *state, float sr);
    void (*reset)(void *state);
    void (*set_rate)(void *state, float sr);
    void (*note_on)(void *state, int note, float vel, int accent, int legato);
    void (*note_off)(void *state, int note);
    void (*set_param)(void *state, int param_id, uint8_t raw_val);
    void (*ctrl)(void *state, acid_vfilt_ctl_t *vctl); // опциональный хук раз в CTRL_BLOCK
    // Рендерит n сэмплов (подкусок без внутренних событий) в out; возвращает 1 если активен, 0 если спит.
    int (*render)(void *state, const acid_voice_ctl_t *ctl, float *out, int n);
} acid_engine_ops_t;

// Реестр типов движков: 0 - 303, 1..24 - модели Plaits, 25 - PETRI, 26 - DRAW,
// 27 - POLY VA, 28 - POLY EP (заглушки до 4b/4c). Вне диапазона и ACID_TYPE_OFF (29) возвращают NULL.
const acid_engine_ops_t *acid_engine_get(int type);
