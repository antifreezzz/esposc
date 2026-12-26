#include "acid_router.h"

#include <math.h>
#include <string.h>

#include "acid_engine.h"
#include "acid_mod.h"
#include "acid_poly_va.h"
#include "acid_poly_ep.h"
#include "acid_vfilt.h"
#include "acid_voice.h"

#define FENV_NORMAL_HZ 3000.0f
#define FENV_ACCENT_HZ 5000.0f
#define FENV_ACCENT_RATIO 0.48f // спад акцента относительно обычной ноты (0.12 с при 0.25)
#define BASS_CH 4      // MIDI канал 5: дорожка V1
#define SEQ2_CH 5      // MIDI канал 6: дорожка V2
#define SEQ3_CH 6      // MIDI канал 7: дорожка V3
#define SEQ4_CH 7      // MIDI канал 8: дорожка V4
#define ACCENT_VEL 100 // velocity выше этого - акцент (у шагов BSP по умолчанию 100)
#define HELD_MAX 8
#define BOUNCE_S 0.025f // нота короче этого - возможно дребезг пэда BSP
#define MERGE_S 0.05f   // повтор той же ноты в этом окне от нажатия склеивается с ней
#define EARLY_NOTE 480  // нота моложе 10 мс на границе шага - на новый шаг сразу (джиттер MIDI)

static int voice_of(const acid_synth_t *s, const acid_voice_t *v)
{
    return (int)(v - s->voice);
}

// Запуск события ноты голоса voice: NOTE1..4 для OWN дорожки, ACC1/ACC2 для V1/V2.
static void note_trig(acid_synth_t *s, acid_voice_t *v, int vel)
{
    int k = voice_of(s, v);
    if (k < 0 || k >= ACID_VOICES || s->route[k].mode != ACID_ROUTE_OWN) {
        return;
    }
    static const unsigned NOTE[ACID_VOICES] = {ACID_TRIG_NOTE1, ACID_TRIG_NOTE2, ACID_TRIG_NOTE3, ACID_TRIG_NOTE4};
    s->trig |= NOTE[k];
    if (k < 2 && vel > ACCENT_VEL) {
        s->trig |= k ? ACID_TRIG_ACC2 : ACID_TRIG_ACC1;
    }
}

// Новая нота голоса: со слайдом только глайд, без него перезапуск огибающих.
void acid_router_voice_note(acid_synth_t *s, acid_voice_t *v, int note, int accent, int slide)
{
    v->target_log2 = acid_voice_note_log2(s, v, note);
    // Акцент громкости действует и на слайде, огибающие при этом не перезапускаются.
    v->accent_gain = accent ? v->accent_amt : 1.0f;
    v->accented = accent != 0;
    if (!slide || v->type == ACID_TYPE_PETRI || v->type == ACID_TYPE_POLY_VA || v->type == ACID_TYPE_POLY_EP) {
        v->shape.env = 1;
        v->shape.attack = 0;
    }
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

static void note_on_ex(acid_synth_t *s, acid_voice_t *v, int note, int vel, uint8_t src)
{
    if (s->drone && v->nheld > 0) {
        note_trig(s, v, vel);
        int old = v->held[v->nheld - 1];
        for (int i = 0; v->pet && i < v->nheld - 1; i++) {
            acid_petri_note_off(v->pet, v->held[i]);
        }
        v->pend_note = -1;
        v->held[0] = (int8_t)note;
        v->held_src[0] = src;
        v->held_at[0] = v->now;
        v->press_at = v->now;
        v->nheld = 1;
        int sn = acid_voice_slot_note(s, v, note);
        acid_router_voice_note(s, v, sn, vel > ACCENT_VEL, 1);
        if (v->type == ACID_TYPE_PETRI && v->pet) {
            acid_petri_move(v->pet, old, note, acid_voice_note_hz(s, v, sn));
        } else if (v->type == ACID_TYPE_POLY_VA) {
            acid_poly_va_notes_off(&v->poly.va);
            acid_poly_va_note_on(&v->poly.va, note, acid_voice_note_hz(s, v, sn), (float)vel / 127.0f, vel > ACCENT_VEL);
        } else if (v->type == ACID_TYPE_POLY_EP) {
            acid_poly_ep_notes_off(&v->poly.ep);
            acid_poly_ep_note_on(&v->poly.ep, note, acid_voice_note_hz(s, v, sn), (float)vel / 127.0f, vel > ACCENT_VEL);
        }
        v->ctrl_left = 0;
        return;
    }
    if (v->pend_note == note) {
        // Дребезг: та же нота сразу после короткого нажатия - это продолжение той же ноты.
        v->pend_note = -1;
        return;
    }
    note_trig(s, v, vel);
    if (v->pend_note >= 0) {
        acid_voice_note_release(s, v, v->pend_note); // короткая нота закончилась, новая не слайдит из неё
        v->pend_note = -1;
    }
    acid_voice_held_remove(v, note);
    int slide = v->nheld > 0;
    if (v->nheld == HELD_MAX) {
        memmove(v->held, v->held + 1, HELD_MAX - 1); // вытесняем самую старую
        memmove(v->held_src, v->held_src + 1, HELD_MAX - 1);
        memmove(v->held_at, v->held_at + 1, (HELD_MAX - 1) * sizeof v->held_at[0]);
        v->nheld--;
    }
    v->held_at[v->nheld] = v->now;
    v->held_src[v->nheld] = src;
    v->held[v->nheld++] = (int8_t)note;
    v->press_at = v->now;
    acid_router_voice_note(s, v, acid_voice_slot_note(s, v, note), vel > ACCENT_VEL, slide);
    if (v->type == ACID_TYPE_PETRI && v->pet) {
        // Парафония: у каждой ноты свой голос, огибающая фильтра бьёт на каждой (слайда нет).
        acid_petri_note_on(v->pet, note, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, note)), vel);
        acid_vfilt_decay_trigger(&v->fenv, 1.0f);
    } else if (v->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_note_on(&v->poly.va, note, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, note)),
                             (float)vel / 127.0f, vel > ACCENT_VEL);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_note_on(&v->poly.ep, note, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, note)),
                             (float)vel / 127.0f, vel > ACCENT_VEL);
    }
    v->ctrl_left = 0; // новая нота: пересчитать сразу
}

static void note_on(acid_synth_t *s, acid_voice_t *v, int note, int vel)
{
    note_on_ex(s, v, note, vel, 0xFF);
}

static void note_off(acid_synth_t *s, acid_voice_t *v, int note)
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

// Аккорды из одной ноты по ладу страницы 9: 0 выкл, 1 квинта, 2 трезвучие, 3 септаккорд.
int acid_router_chord_notes(const acid_synth_t *s, int base, int *out)
{
    int v = s->chord;
    if (v == 0) {
        out[0] = base;
        return 1;
    }
    int st = v <= 42 ? 1 : v <= 85 ? 2 : 3;
    int scale = s->tonal.scale;
    if (scale <= 0 || scale >= ACID_TONAL_SCALES) {
        out[0] = base;
        if (st == 1) {
            out[1] = base + 7;
            return 2;
        }
        out[1] = base + 4;
        out[2] = base + 7;
        if (st == 2) {
            return 3;
        }
        out[3] = base + 10;
        return 4;
    }
    static const int8_t FIFTH[2] = {0, 4};
    static const int8_t TRIAD[3] = {0, 2, 4};
    static const int8_t SEVENTH[4] = {0, 2, 4, 6};
    const int8_t *off = st == 1 ? FIFTH : st == 2 ? TRIAD : SEVENTH;
    int n = st == 1 ? 2 : st == 2 ? 3 : 4;
    int deg = 0;
    acid_tonal_scale_floor(scale, s->tonal.tonic, base, &deg);
    for (int i = 0; i < n; i++) {
        out[i] = acid_tonal_scale_note(scale, s->tonal.tonic, deg + off[i]);
    }
    return n;
}

static int has_poly_followers(const acid_synth_t *s, int leader)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        if (k != leader && s->route[k].mode == ACID_ROUTE_POLY && s->route[k].target == leader) {
            return 1;
        }
    }
    return 0;
}

int acid_router_poly_active(const acid_synth_t *s, int synth)
{
    return synth >= 0 && synth < ACID_VOICES && s->route[synth].mode == ACID_ROUTE_OWN &&
           has_poly_followers(s, synth);
}

static int poly_pool(const acid_synth_t *s, int leader, int pool[ACID_VOICES])
{
    int n = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        int in = k == leader || (s->route[k].mode == ACID_ROUTE_POLY && s->route[k].target == leader);
        if (!in || s->voice[k].sel_type == ACID_TYPE_OFF) {
            continue;
        }
        pool[n++] = k;
    }
    return n;
}

static float steal_level(const acid_voice_t *v)
{
    float l = v->amp.value;
    if (v->wvf.amp.value > l) {
        l = v->wvf.amp.value;
    }
    if (v->pp.level > l) {
        l = v->pp.level;
    }
    if (v->pet) {
        for (int i = 0; i < ACID_PETRI_VOICES; i++) {
            if (v->pet->v[i].on && v->pet->v[i].env > l) {
                l = v->pet->v[i].env;
            }
        }
    }
    if (v->type == ACID_TYPE_POLY_VA) {
        for (int i = 0; i < ACID_POLY_VA_VOICES; i++) {
            const acid_poly_va_voice_t *pv = &v->poly.va.v[i];
            if (pv->active && pv->amp > l) {
                l = pv->amp;
            }
        }
    } else if (v->type == ACID_TYPE_POLY_EP) {
        for (int i = 0; i < ACID_POLY_EP_VOICES; i++) {
            const acid_poly_ep_voice_t *pv = &v->poly.ep.v[i];
            if (pv->active && pv->amp > l) {
                l = pv->amp;
            }
        }
    }
    return l;
}

// Выделение голоса POLY-группы: спящий/тихий свободный, иначе самый старый удерживаемый.
static int pick_poly_voice(const acid_synth_t *s, const int pool[ACID_VOICES], int n)
{
    int best = -1;
    float best_lvl = 0.0f;
    uint32_t best_at = 0;
    for (int i = 0; i < n; i++) {
        const acid_voice_t *v = &s->voice[pool[i]];
        if (v->nheld != 0 || v->pend_note >= 0) {
            continue;
        }
        float lvl = steal_level(v);
        if (best < 0 || lvl < best_lvl - 1e-6f || (fabsf(lvl - best_lvl) <= 1e-6f && v->release_at < best_at)) {
            best = pool[i];
            best_lvl = lvl;
            best_at = v->release_at;
        }
    }
    if (best >= 0) {
        return best;
    }
    uint32_t oldest = 0;
    for (int i = 0; i < n; i++) {
        const acid_voice_t *v = &s->voice[pool[i]];
        uint32_t at = v->nheld > 0 ? v->held_at[0] : v->press_at;
        if (best < 0 || at < oldest) {
            best = pool[i];
            oldest = at;
        }
    }
    return best;
}

static void poly_steal_clear(acid_voice_t *v)
{
    if (v->pet) {
        for (int i = 0; i < v->nheld; i++) {
            acid_petri_note_off(v->pet, v->held[i]);
        }
        acid_petri_notes_off(v->pet);
    }
    if (v->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_notes_off(&v->poly.va);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_notes_off(&v->poly.ep);
    }
    v->nheld = 0;
    v->pend_note = -1;
    v->gliding = 0;
    v->gphase = 0.0f;
    v->seq_inc = v->seq_step_inc = 0.0f;
    v->rtg_gate_left = -1;
}

static int poly_note_on(acid_synth_t *s, int leader, int note, int vel, uint8_t src)
{
    int pool[ACID_VOICES];
    int n = poly_pool(s, leader, pool);
    if (n <= 0) {
        return -1;
    }
    int k = pick_poly_voice(s, pool, n);
    if (k < 0) {
        return -1;
    }
    acid_voice_t *v = &s->voice[k];
    if (v->nheld > 0 || v->pend_note >= 0) {
        poly_steal_clear(v);
    }
    note_on_ex(s, v, note, vel, src);
    return k;
}

// Отпускание ноты источника: у аккорда/поли-группы это все голоса с held_src == src.
static int release_source_voice(acid_synth_t *s, acid_voice_t *v, int src, int exact)
{
    int notes[HELD_MAX];
    int n = 0;
    for (int i = 0; i < v->nheld; i++) {
        int hit = v->held_src[i] == 0xFF ? v->held[i] == src : v->held_src[i] == src;
        if (!hit) {
            continue;
        }
        int dup = 0;
        for (int j = 0; j < n; j++) {
            dup |= notes[j] == v->held[i];
        }
        if (!dup) {
            notes[n++] = v->held[i];
        }
    }
    for (int i = 0; i < n; i++) {
        if (exact) {
            if (v->pend_note == notes[i]) {
                v->pend_note = -1;
            }
            acid_voice_note_release(s, v, notes[i]);
        } else {
            note_off(s, v, notes[i]);
        }
    }
    return n;
}

int acid_router_note_mask_ex(acid_synth_t *s, int synth, int on, int note, int vel, int exact)
{
    if (synth < 0 || synth >= ACID_VOICES || s->route[synth].mode != ACID_ROUTE_OWN) {
        return 0;
    }
    int idx = synth;
    int duo = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        if (k != idx && s->route[k].mode == ACID_ROUTE_DUO && s->route[k].target == idx) {
            duo = 1;
        }
    }
    int mask = 0;
    if (on) {
        if (duo) {
            acid_voice_t *pool[ACID_VOICES];
            int pool_n = 0;
            pool[pool_n++] = &s->voice[idx];
            for (int k = 0; k < ACID_VOICES; k++) {
                if (k != idx && s->route[k].mode == ACID_ROUTE_DUO && s->route[k].target == idx) {
                    pool[pool_n++] = &s->voice[k];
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
            acid_voice_t *v = pool[chosen];
            s->duo_last_voice[idx] = (int8_t)voice_of(s, v);
            note_on(s, v, note, vel);
            mask = 1 << (int)(v - s->voice);
        } else {
            int notes[4];
            int nc = acid_router_chord_notes(s, note, notes);
            if (has_poly_followers(s, idx)) {
                for (int i = 0; i < nc; i++) {
                    int k = poly_note_on(s, idx, notes[i], vel, (uint8_t)note);
                    if (k >= 0) {
                        mask |= 1 << k;
                    }
                }
                for (int k = 0; k < ACID_VOICES; k++) {
                    if (k != idx && s->route[k].mode == ACID_ROUTE_LAYER && s->route[k].target == idx) {
                        note_on(s, &s->voice[k], note, vel);
                        mask |= 1 << k;
                    }
                }
            } else {
                const acid_engine_ops_t *ops = acid_engine_get(s->voice[idx].type);
                int poly_eng = ops && ops->is_poly;
                if (nc > 1 && poly_eng) {
                    for (int i = 0; i < nc; i++) {
                        note_on_ex(s, &s->voice[idx], notes[i], vel, (uint8_t)note);
                    }
                    mask |= 1 << idx;
                } else {
                    note_on_ex(s, &s->voice[idx], note, vel, 0xFF);
                    mask |= 1 << idx;
                }
                for (int k = 0; k < ACID_VOICES; k++) {
                    if (k != idx && s->route[k].mode == ACID_ROUTE_LAYER && s->route[k].target == idx) {
                        note_on(s, &s->voice[k], note, vel);
                        mask |= 1 << k;
                    }
                }
            }
        }
        s->last_note_mask = (uint8_t)mask;
    } else if (!s->drone) {
        if (release_source_voice(s, &s->voice[idx], note, exact)) {
            mask |= 1 << idx;
        }
        for (int k = 0; k < ACID_VOICES; k++) {
            if (k != idx && s->route[k].mode != ACID_ROUTE_OWN && s->route[k].target == idx) {
                if (release_source_voice(s, &s->voice[k], note, exact)) {
                    mask |= 1 << k;
                }
            }
        }
    }
    return mask;
}

int acid_router_note_mask(acid_synth_t *s, int synth, int on, int note, int vel)
{
    return acid_router_note_mask_ex(s, synth, on, note, vel, 0);
}

// Нота дорожки synth (0..3): своих дорожек достойны только голоса в OWN; заметка уходит им и ведомым.
void acid_router_note(acid_synth_t *s, int synth, int on, int note, int vel)
{
    (void)acid_router_note_mask_ex(s, synth, on, note, vel, 0);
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
    if (synth < 0 || synth >= ACID_SEQ_SYNTHS) return;
    s->bsp_held[synth][(note >> 5) & 3] &= ~(1u << (note & 31));
    if (!acid_router_bsp_held(s, synth, note) && (!s->seq || s->seq->t[synth].sounding != note)) { // ту же ноту держит секвенсер: отпустит он
        acid_router_note(s, synth, 0, note, 0);
    }
}

int acid_router_bsp_held(const acid_synth_t *s, int synth, int note)
{
    if (synth < 0 || synth >= ACID_SEQ_SYNTHS) {
        return 0;
    }
    int word = (note >> 5) & 3;
    return (int)(((s->bsp_held[synth][word] | s->lid_held[synth][word]) >> (note & 31)) & 1u);
}

// Страница синта: выключенный слой не считается и время его стоит: при включении он берёт стек нот и время у синта.
void acid_router_layer_sync(acid_voice_t *lv, const acid_voice_t *v)
{
    memcpy(lv->held, v->held, sizeof lv->held);
    memcpy(lv->held_src, v->held_src, sizeof lv->held_src);
    memcpy(lv->held_at, v->held_at, sizeof lv->held_at);
    lv->nheld = v->nheld;
    lv->now = v->now;
    lv->pend_note = v->pend_note;
    lv->pend_at = v->pend_at;
}

static void route_clear_voice(acid_voice_t *v)
{
    if (v->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_notes_off(&v->poly.va);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_notes_off(&v->poly.ep);
    }
    v->nheld = 0;
    v->pend_note = -1;
    v->gliding = 0;
    v->seq_inc = v->seq_step_inc = 0.0f;
    v->rtg_gate_left = -1;
}

// Проверка маршрута: OWN свободен; LAYER/DUO/POLY требуют target != voice и target в OWN.
static int route_valid(const acid_synth_t *s, int voice, int mode, int target)
{
    if (voice < 0 || voice >= ACID_VOICES || mode < 0 || mode >= ACID_ROUTES) {
        return 0;
    }
    if (mode == ACID_ROUTE_OWN) {
        return 1;
    }
    if (target < 0 || target >= ACID_VOICES || target == voice) {
        return 0;
    }
    return s->route[target].mode == ACID_ROUTE_OWN;
}

void acid_router_set_route(acid_synth_t *s, int voice, int mode, int target)
{
    if (!route_valid(s, voice, mode, target)) {
        return;
    }
    if (mode == ACID_ROUTE_OWN) {
        target = voice; // цель у OWN не используется, держим сам голос
    }
    if (s->route[voice].mode == mode && s->route[voice].target == target) {
        return;
    }
    int was_own = s->route[voice].mode == ACID_ROUTE_OWN;
    if (was_own && mode != ACID_ROUTE_OWN) {
        // Уход из OWN: ведомые этого голоса теряют цель и становятся OWN.
        for (int k = 0; k < ACID_VOICES; k++) {
            if (k != voice && s->route[k].mode != ACID_ROUTE_OWN && s->route[k].target == voice) {
                s->route[k].mode = ACID_ROUTE_OWN;
                s->route[k].target = (uint8_t)k;
                route_clear_voice(&s->voice[k]);
            }
        }
    }
    s->route[voice].mode = (uint8_t)mode;
    s->route[voice].target = (uint8_t)target;
    route_clear_voice(&s->voice[voice]);
    for (int k = 0; k < ACID_VOICES; k++) {
        s->duo_last_voice[k] = -1;
    }
    // Новая собственная дорожка подключается к уже запущенному секвенсеру.
    if (mode == ACID_ROUTE_OWN && s->seq && !s->seq->t[voice].run) {
        for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
            if (s->seq->t[k].run) {
                acid_synth_seq_run(s, voice, 1);
                break;
            }
        }
    }
    s->save = 1;
    acid_synth_poly_sync_all(s);
    acid_sched_auto_eco(s);
}

int acid_router_route(const acid_synth_t *s, int voice)
{
    if (voice < 0 || voice >= ACID_VOICES) {
        return ACID_ROUTE_OWN;
    }
    return s->route[voice].mode;
}

int acid_router_route_target(const acid_synth_t *s, int voice)
{
    if (voice < 0 || voice >= ACID_VOICES) {
        return voice;
    }
    return s->route[voice].target;
}

void acid_router_notes_off(acid_synth_t *s)
{
    // Звучащие ноты отпускаются, хвосты доигрывают без щелчка.
    memset(s->lid_held, 0, sizeof s->lid_held);
    memset(s->bsp_held, 0, sizeof s->bsp_held);
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_voice_t *v = &s->voice[k];
        v->nheld = 0;
        v->pend_note = -1;
        v->gliding = 0;
        v->seq_inc = v->seq_step_inc = 0.0f;
        v->rtg_gate_left = -1;
        if (v->pet) {
            acid_petri_notes_off(v->pet);
        }
        if (v->type == ACID_TYPE_POLY_VA) {
            acid_poly_va_notes_off(&v->poly.va);
        } else if (v->type == ACID_TYPE_POLY_EP) {
            acid_poly_ep_notes_off(&v->poly.ep);
        }
    }
}

// Перестройка дрона по 9 TONAL и TRANS: на границе такта и сразу при повороте ручки.
void acid_router_drone_retune(acid_synth_t *s)
{
    acid_router_retune(s, -1);
}

void acid_router_retune(acid_synth_t *s, int leader)
{
    for (int i = 0; i < ACID_VOICES; i++) {
        acid_voice_t *v = &s->voice[i];
        if (v->nheld == 0) {
            continue;
        }
        if (leader >= 0 && i != leader &&
            !(s->route[i].mode == ACID_ROUTE_POLY && s->route[i].target == leader)) continue;
        int top = v->held[v->nheld - 1];
        float target = acid_voice_note_log2(s, v, acid_voice_slot_note(s, v, top));
        if (v->type == ACID_TYPE_PETRI && v->pet) {
            for (int k = 0; k < v->nheld; k++) {
                int n = v->held[k];
                acid_petri_retune(v->pet, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)));
            }
        } else if (v->type == ACID_TYPE_POLY_VA) {
            for (int k = 0; k < v->nheld; k++) {
                int n = v->held[k];
                acid_poly_va_retune(&v->poly.va, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)));
            }
        } else if (v->type == ACID_TYPE_POLY_EP) {
            for (int k = 0; k < v->nheld; k++) {
                int n = v->held[k];
                acid_poly_ep_retune(&v->poly.ep, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)));
            }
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
    for (int i = 0; i < ACID_VOICES; i++) {
        acid_voice_t *v = &s->voice[i];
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
    for (int k = 0; k < ACID_VOICES; k++) {
        if (s->route[k].mode == ACID_ROUTE_OWN && s->voice[k].nheld == 0) {
            note_on(s, &s->voice[k], ACID_DRONE_NOTE, 100);
        }
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (s->route[k].mode != ACID_ROUTE_OWN && s->voice[k].nheld == 0) {
            int t = s->route[k].target;
            if (t >= 0 && t < ACID_VOICES && s->voice[t].nheld > 0) {
                note_on(s, &s->voice[k], s->voice[t].held[s->voice[t].nheld - 1], 100);
            }
        }
    }
}

void acid_router_tonal_boundary(acid_synth_t *s)
{
    if (s->drone) {
        acid_router_drone_retune(s);
        return;
    }
    for (int i = 0; i < ACID_VOICES; i++) {
        acid_voice_t *v = &s->voice[i]; // слой - вслед за синтом
        if (v->nheld == 0 || !acid_tonal_moves(&s->tonal, v->idx)) {
            continue;
        }
        int young = v->now - v->held_at[v->nheld - 1] < EARLY_NOTE;
        int mode = young ? 2 : s->tonal.held_mode;
        if (mode == 0) {
            continue;
        }
        v->target_log2 = acid_voice_note_log2(s, v, acid_voice_slot_note(s, v, v->held[v->nheld - 1]));
        for (int k = 0; v->type == ACID_TYPE_PETRI && v->pet && k < v->nheld; k++) {
            int n = v->held[k]; // у PETRI слайда нет: аккорд прыгает весь и в режиме глайда
            acid_petri_retune(v->pet, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)));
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
