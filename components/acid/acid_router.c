#include "acid_router.h"

#include <math.h>
#include <string.h>

#include "acid_mod.h"
#include "acid_vfilt.h"
#include "acid_voice.h"

#define FENV_NORMAL_HZ 3000.0f
#define FENV_ACCENT_HZ 5000.0f
#define FENV_ACCENT_RATIO 0.48f // спад акцента относительно обычной ноты (0.12 с при 0.25)
#define BASS_CH 4      // MIDI канал 5: SEQ1, синт 1
#define SEQ2_CH 5      // MIDI канал 6: SEQ2, синт 2
#define SEQ3_CH 6      // MIDI канал 7: SEQ3, слой 0 OWN TRACK
#define SEQ4_CH 7      // MIDI канал 8: SEQ4, слой 1 OWN TRACK
#define ACCENT_VEL 100 // velocity выше этого - акцент (у шагов BSP по умолчанию 100)
#define HELD_MAX 8
#define BOUNCE_S 0.025f // нота короче этого - возможно дребезг пэда BSP
#define MERGE_S 0.05f   // повтор той же ноты в этом окне от нажатия склеивается с ней
#define EARLY_NOTE 480  // нота моложе 10 мс на границе шага - на новый шаг сразу (джиттер MIDI)

// Новая нота голоса: со слайдом только глайд, без него перезапуск огибающих.
void acid_router_voice_note(acid_synth_t *s, acid_slot_t *v, int note, int accent, int slide)
{
    v->target_log2 = acid_voice_note_log2(s, note);
    // Акцент громкости действует и на слайде, огибающие при этом не перезапускаются.
    v->accent_gain = accent ? v->accent_amt : 1.0f;
    v->accented = accent != 0;
    if (slide) {
        v->gphase = 0.0f;
        v->gliding = 1;
        v->seq_inc = v->seq_step_inc = 0.0f;
        return;
    }
    v->gliding = 0;
    v->gphase = 0.0f;
    v->seq_inc = v->seq_step_inc = 0.0f;
    v->pitch_log2 = v->target_log2;
    v->retrig = 1;
    acid_vfilt_decay_set(&v->fenv, accent ? v->decay_s * FENV_ACCENT_RATIO : v->decay_s, s->sr);
    acid_vfilt_decay_trigger(&v->fenv, 1.0f);
    float env = accent ? v->env_hz * (FENV_ACCENT_HZ / FENV_NORMAL_HZ) : v->env_hz;
    v->fenv_amount = env;
}

static void note_on(acid_synth_t *s, acid_slot_t *v, int note, int vel)
{
    if (s->drone && v->nheld > 0) {
        if (v == &s->slot[v->idx]) {
            s->trig |= (v->idx ? ACID_TRIG_NOTE2 : ACID_TRIG_NOTE1) |
                       (vel > ACCENT_VEL ? (v->idx ? ACID_TRIG_ACC2 : ACID_TRIG_ACC1) : 0);
        }
        int old = v->held[v->nheld - 1];
        for (int i = 0; v->pet && i < v->nheld - 1; i++) {
            acid_petri_note_off(v->pet, v->held[i]);
        }
        v->pend_note = -1;
        v->held[0] = (int8_t)note;
        v->held_at[0] = v->now;
        v->nheld = 1;
        int sn = acid_voice_slot_note(s, v, note);
        acid_router_voice_note(s, v, sn, vel > ACCENT_VEL, 1);
        if (v->type == ACID_TYPE_PETRI && v->pet) {
            acid_petri_move(v->pet, old, note, acid_voice_note_hz(s, sn));
        }
        v->ctrl_left = 0;
        return;
    }
    if (v->pend_note == note) {
        // Дребезг: та же нота сразу после короткого нажатия - это продолжение той же ноты.
        v->pend_note = -1;
        return;
    }
    if (v == &s->slot[v->idx]) {
        s->trig |= (v->idx ? ACID_TRIG_NOTE2 : ACID_TRIG_NOTE1) |
                   (vel > ACCENT_VEL ? (v->idx ? ACID_TRIG_ACC2 : ACID_TRIG_ACC1) : 0);
    }
    if (v->pend_note >= 0) {
        acid_voice_note_release(s, v, v->pend_note); // короткая нота закончилась, новая не слайдит из неё
        v->pend_note = -1;
    }
    acid_voice_held_remove(v, note);
    int slide = v->nheld > 0;
    if (v->nheld == HELD_MAX) {
        memmove(v->held, v->held + 1, HELD_MAX - 1); // вытесняем самую старую
        memmove(v->held_at, v->held_at + 1, (HELD_MAX - 1) * sizeof v->held_at[0]);
        v->nheld--;
    }
    v->held_at[v->nheld] = v->now;
    v->held[v->nheld++] = (int8_t)note;
    acid_router_voice_note(s, v, acid_voice_slot_note(s, v, note), vel > ACCENT_VEL, slide);
    if (v->type == ACID_TYPE_PETRI && v->pet) {
        // Парафония: у каждой ноты свой голос, огибающая фильтра бьёт на каждой (слайда нет).
        acid_petri_note_on(v->pet, note, acid_voice_note_hz(s, acid_voice_slot_note(s, v, note)), vel);
        acid_vfilt_decay_trigger(&v->fenv, 1.0f);
    }
    v->ctrl_left = 0; // новая нота: пересчитать сразу
}

static void note_off(acid_synth_t *s, acid_slot_t *v, int note)
{
    for (int i = 0; i < v->nheld; i++) {
        if (v->held[i] == note && v->now - v->held_at[i] < (uint32_t)(BOUNCE_S * s->sr)) {
            // Слишком короткое нажатие: отпустим позже, если не придёт повтор. Отложенная - одна: прежнюю
            // другую ноту отпускаем сразу, иначе в коротком аккорде PETRI она висела бы до конца.
            // Время нажатия - до отпускания: оно сдвигает held_at.
            uint32_t at = v->held_at[i] + (uint32_t)(MERGE_S * s->sr);
            if (v->pend_note >= 0 && v->pend_note != note) {
                acid_voice_note_release(s, v, v->pend_note);
            }
            v->pend_note = note;
            v->pend_at = at;
            return;
        }
    }
    acid_voice_note_release(s, v, note);
}

// Нота синта/дорожки (0..3): слот и слои с учетом layer_route.
void acid_router_note(acid_synth_t *s, int synth, int on, int note, int vel)
{
    if (synth == 2) {
        if (s->layer_route[0] == ACID_ROUTE_OWN_TRACK) {
            if (on) note_on(s, &s->layer[0], note, vel);
            else if (!s->drone) note_off(s, &s->layer[0], note);
        }
        return;
    }
    if (synth == 3) {
        if (s->layer_route[1] == ACID_ROUTE_OWN_TRACK) {
            if (on) note_on(s, &s->layer[1], note, vel);
            else if (!s->drone) note_off(s, &s->layer[1], note);
        }
        return;
    }
    if (synth == 0 || synth == 1) {
        int idx = synth;
        int duo = (s->layer_route[0] == (idx == 0 ? ACID_ROUTE_DUO_S1 : ACID_ROUTE_DUO_S2)) ||
                  (s->layer_route[1] == (idx == 0 ? ACID_ROUTE_DUO_S1 : ACID_ROUTE_DUO_S2));
        if (on) {
            if (duo) {
                acid_slot_t *pool[3];
                int pool_n = 0;
                pool[pool_n++] = &s->slot[idx];
                for (int k = 0; k < ACID_SLOTS; k++) {
                    if (s->layer_route[k] == (idx == 0 ? ACID_ROUTE_DUO_S1 : ACID_ROUTE_DUO_S2)) {
                        pool[pool_n++] = &s->layer[k];
                    }
                }
                int chosen = -1;
                for (int i = 0; i < pool_n; i++) {
                    int cand = (s->duo_rr[idx] + i) % pool_n;
                    if (pool[cand]->nheld == 0) {
                        chosen = cand;
                        break;
                    }
                }
                if (chosen < 0) {
                    chosen = s->duo_rr[idx] % pool_n;
                }
                s->duo_rr[idx] = (uint8_t)((chosen + 1) % pool_n);
                acid_slot_t *v = pool[chosen];
                s->duo_last_voice[idx] = (int8_t)(v == &s->slot[idx] ? 0 : (v == &s->layer[0] ? 1 : 2));
                note_on(s, v, note, vel);
            } else {
                note_on(s, &s->slot[idx], note, vel);
                for (int k = 0; k < ACID_SLOTS; k++) {
                    if (s->layer_route[k] == (idx == 0 ? ACID_ROUTE_LAYER_S1 : ACID_ROUTE_LAYER_S2)) {
                        note_on(s, &s->layer[k], note, vel);
                    }
                }
            }
        } else if (!s->drone) {
            note_off(s, &s->slot[idx], note);
            for (int k = 0; k < ACID_SLOTS; k++) {
                if (s->layer_route[k] == (idx == 0 ? ACID_ROUTE_LAYER_S1 : ACID_ROUTE_LAYER_S2) ||
                    s->layer_route[k] == (idx == 0 ? ACID_ROUTE_DUO_S1 : ACID_ROUTE_DUO_S2)) {
                    note_off(s, &s->layer[k], note);
                }
            }
        }
    }
}

int acid_router_midi_channel(int ch)
{
    return ch == BASS_CH ? 0 : ch == SEQ2_CH ? 1 : ch == SEQ3_CH ? 2 : ch == SEQ4_CH ? 3 : -1;
}

void acid_router_midi_on(acid_synth_t *s, int synth, int note, int vel)
{
    s->bsp_held[synth][(note >> 5) & 3] |= 1u << (note & 31);
    acid_router_note(s, synth, 1, note, vel);
}

void acid_router_midi_off(acid_synth_t *s, int synth, int note)
{
    s->bsp_held[synth][(note >> 5) & 3] &= ~(1u << (note & 31));
    if (!s->seq || s->seq->t[synth].sounding != note) { // ту же ноту держит секвенсер: отпустит он
        acid_router_note(s, synth, 0, note, 0);
    }
}

int acid_router_bsp_held(const acid_synth_t *s, int synth, int note)
{
    if (synth < 0 || synth >= ACID_SEQ_SYNTHS) {
        return 0;
    }
    return (int)((s->bsp_held[synth][(note >> 5) & 3] >> (note & 31)) & 1u);
}

// Страница синта: выключенный слой не считается и время его стоит: при включении он берёт стек нот и время у синта.
void acid_router_layer_sync(acid_slot_t *lv, const acid_slot_t *v)
{
    memcpy(lv->held, v->held, sizeof lv->held);
    memcpy(lv->held_at, v->held_at, sizeof lv->held_at);
    lv->nheld = v->nheld;
    lv->now = v->now;
    lv->pend_note = v->pend_note;
    lv->pend_at = v->pend_at;
}

void acid_router_set_route(acid_synth_t *s, int layer_idx, int route)
{
    if (layer_idx < 0 || layer_idx >= ACID_SLOTS || route < 0 || route >= ACID_ROUTES) {
        return;
    }
    if (s->layer_route[layer_idx] != route) {
        s->layer_route[layer_idx] = (uint8_t)route;
        acid_slot_t *lv = &s->layer[layer_idx];
        lv->nheld = 0;
        lv->pend_note = -1;
        lv->gliding = 0;
        // Новая собственная дорожка подключается к уже запущенному секвенсеру.
        // Старые проекты содержат run только у S1/S2; выбор маршрута не должен
        // требовать незаметного пользователю повторного Stop/Play.
        if (route == ACID_ROUTE_OWN_TRACK && s->seq && !s->seq->t[layer_idx + 2].run) {
            for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
                if (s->seq->t[k].run) {
                    acid_synth_seq_run(s, layer_idx + 2, 1);
                    break;
                }
            }
        }
        s->save = 1;
        acid_sched_auto_eco(s);
    }
}

int acid_router_route(const acid_synth_t *s, int layer_idx)
{
    if (layer_idx < 0 || layer_idx >= ACID_SLOTS) {
        return ACID_ROUTE_LAYER_S1;
    }
    return s->layer_route[layer_idx];
}

void acid_router_notes_off(acid_synth_t *s)
{
    // Звучащие ноты отпускаются, хвосты доигрывают без щелчка.
    memset(s->bsp_held, 0, sizeof s->bsp_held);
    for (int k = 0; k < 2 * ACID_SLOTS; k++) {
        acid_slot_t *v = k < ACID_SLOTS ? &s->slot[k] : &s->layer[k - ACID_SLOTS];
        v->nheld = 0;
        v->pend_note = -1;
        v->gliding = 0;
        v->seq_inc = v->seq_step_inc = 0.0f;
        v->rtg_gate_left = -1;
        if (v->pet) {
            acid_petri_notes_off(v->pet);
        }
    }
}

// Перестройка дрона по 9 TONAL и TRANS: на границе такта и сразу при повороте ручки.
void acid_router_drone_retune(acid_synth_t *s)
{
    for (int i = 0; i < 2 * ACID_SLOTS; i++) {
        acid_slot_t *v = i < ACID_SLOTS ? &s->slot[i] : &s->layer[i - ACID_SLOTS];
        if (v->nheld == 0) {
            continue;
        }
        int top = v->held[v->nheld - 1];
        float target = acid_voice_note_log2(s, acid_voice_slot_note(s, v, top));
        for (int k = 0; v->type == ACID_TYPE_PETRI && v->pet && k < v->nheld; k++) {
            int n = v->held[k];
            acid_petri_retune(v->pet, n, acid_voice_note_hz(s, acid_voice_slot_note(s, v, n)));
        }
        if (target == v->target_log2) {
            if (s->tonal.held_mode != 1 && v->gliding) {
                v->pitch_log2 = target;
                v->gliding = 0;
                v->ctrl_left = 0;
            }
            continue;
        }
        v->target_log2 = target;
        if (s->tonal.held_mode == 1) {
            v->gliding = 1;
        } else {
            v->pitch_log2 = target;
            v->gliding = 0;
            v->ctrl_left = 0;
        }
    }
}

void acid_router_set_drone(acid_synth_t *s, int on)
{
    s->drone = on != 0;
    for (int i = 0; i < 2 * ACID_SLOTS; i++) {
        acid_slot_t *v = i < ACID_SLOTS ? &s->slot[i] : &s->layer[i - ACID_SLOTS];
        v->pp.sustained = s->drone;
        if (s->drone) {
            v->pend_note = -1;
        }
    }
    if (!s->drone) {
        acid_router_notes_off(s);
        return;
    }
    acid_router_drone_retune(s);
    for (int k = 0; k < ACID_SLOTS; k++) {
        if (s->slot[k].nheld == 0) {
            note_on(s, &s->slot[k], ACID_DRONE_NOTE, 100);
        }
        if (s->layer[k].nheld == 0) {
            int n = s->slot[k].held[s->slot[k].nheld - 1];
            note_on(s, &s->layer[k], n, 100);
        }
    }
}

void acid_router_tonal_boundary(acid_synth_t *s)
{
    if (s->drone) {
        acid_router_drone_retune(s);
        return;
    }
    for (int i = 0; i < 2 * ACID_SLOTS; i++) {
        acid_slot_t *v = i < ACID_SLOTS ? &s->slot[i] : &s->layer[i - ACID_SLOTS]; // слой - вслед за синтом
        if (v->nheld == 0 || !acid_tonal_moves(&s->tonal, v->idx)) {
            continue;
        }
        int young = v->now - v->held_at[v->nheld - 1] < EARLY_NOTE;
        int mode = young ? 2 : s->tonal.held_mode;
        if (mode == 0) {
            continue;
        }
        v->target_log2 = acid_voice_note_log2(s, acid_voice_slot_note(s, v, v->held[v->nheld - 1]));
        for (int k = 0; v->type == ACID_TYPE_PETRI && v->pet && k < v->nheld; k++) {
            int n = v->held[k]; // у PETRI слайда нет: аккорд прыгает весь и в режиме глайда
            acid_petri_retune(v->pet, n, acid_voice_note_hz(s, acid_voice_slot_note(s, v, n)));
        }
        if (mode == 1) {
            v->gliding = 1;
        } else {
            v->pitch_log2 = v->target_log2; // прыжок без перезапуска огибающих
            v->gliding = 0;
            v->ctrl_left = 0;
        }
    }
}
