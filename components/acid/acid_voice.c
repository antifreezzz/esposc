#include "acid_voice.h"

#include <math.h>
#include <string.h>

#include "acid_engine.h"
#include "acid_math.h"
#include "acid_vfilt.h"

#define CTRL_BLOCK 16 // управляющая частота sr/16: высота, автоматизация, коэффициент фильтра
#define FADE_N 192    // 4 мс ухода и столько же прихода при смене типа синтеза
#define PLAITS_GAIN 1.0f // уровень Plaits относительно 303
#define IDLE_BLOCKS 400  // 100 мс тишины без гейта: молчащий Plaits не считаем
// Тишина Plaits: его выход после ноты не ноль, а +1 LSB (Clip16(1 + x)), у six-op хвост +-6 LSB. 8 LSB ~ -72 дБFS.
#define PLAITS_QUIET (8.0f / 32768.0f)
#define AMP_SLEEP 1e-5f // 303 без гейта тише -100 дБ: движок молчит
#define VFILT_SLEEP 1e-4f // порог тишины состояния ladder (амплитуда ~ -80 дБ): троекратное правило сна
#define TAIL_SLEEP 1e-7f // порог спада VCA-хвоста 303: ниже него вход перегруза точный ноль
#define PETRI_GAIN 1.0f    // уровень PETRI относительно 303 (подобрать на слух)
#define DRAW_GAIN 0.6f     // уровень DRAW: как out_gain 0.6 прежнего движка Plaits
#define POLY_VA_GAIN 0.9f  // уровень суммы POLY VA относительно 303
#define POLY_EP_GAIN 0.85f // уровень суммы POLY EP относительно 303
#define PVA_CHUNK 32       // максимальный кусок рендера POLY VA/EP (коэффициенты фильтра - раз на кусок)
#define PETRI_MOD_K 0.022f // сглаживание модуляций за CTRL_BLOCK: ~15 мс
#define MIX_CHUNK ACID_SPLIT_MAX // кусок буфера слота 1 в общем рендере

// Строи: отклонение ступени (полутонов от тоники страницы 9) от равномерного, в центах. Чистый - 5-предельный,
// пифагоров и среднетоновый (1/4 коммы) - цепью квинт от Eb до G#; RAST и BAYATI - четвертьтона макамов.
static const float TUNING_CENTS[ACID_TUNINGS][12] = {
    [ACID_TUNING_JUST] = {0, 11.73f, 3.91f, 15.64f, -13.69f, -1.96f, -17.49f, 1.96f, 13.69f, -15.64f, 17.60f, -11.73f},
    [ACID_TUNING_PYTHAG] = {0, -9.78f, 3.91f, -5.87f, 7.82f, -1.96f, 11.73f, 1.96f, -7.82f, 5.87f, -3.91f, 9.78f},
    [ACID_TUNING_MEANTONE] = {0, -23.95f, -6.84f, 10.26f, -13.69f, 3.42f, -20.53f, -3.42f, -27.37f, -10.26f, 6.84f,
                              -17.11f},
    [ACID_TUNING_RAST] = {[4] = -50, [11] = -50}, // E и B на четверть тона ниже
    [ACID_TUNING_BAYATI] = {[2] = -50},           // вторая ступень на четверть тона ниже
};

static inline float smooth_step(float cur, float target, float coef)
{
    float d = target - cur;
    return fabsf(d) < 1e-5f ? target : cur + d * coef;
}

// Отклонение строя для ноты, в октавах; у равномерного - 0 (и высота считается как раньше).
static float tune_oct(const acid_synth_t *s, int note)
{
    int t = s->pitch_raw[2];
    return t ? TUNING_CENTS[t][((note - s->tonal.tonic) % 12 + 12) % 12] * (1.0f / 1200.0f) : 0.0f;
}

static float note_log2(const acid_synth_t *s, int note)
{
    // Не заменять на log2(440) + полутоны: powf округляет иначе, 29 нот расходятся на ulp, фаза генератора
    // уползает за трек (замер: разница демо -59 dBFS).
    float x = (unsigned)note < 128 ? s->midi_log2[note] : log2f(acid_midi_to_hz(note));
    return s->pitch_raw[2] ? x + tune_oct(s, note) : x;
}

static float note_hz(const acid_synth_t *s, int note)
{
    float hz = (unsigned)note < 128 ? s->midi_hz[note] : acid_midi_to_hz(note);
    return s->pitch_raw[2] ? hz * exp2f(tune_oct(s, note)) : hz;
}

// Нота BSP со сдвигом слоя тональности и транспозицией синта.
static int slot_note(const acid_synth_t *s, const acid_voice_t *v, int note)
{
    if (s->drone) {
        if (s->tonal.target == 0 || s->tonal.target == v->idx + 1) {
            note = acid_tonal_drone_note(&s->tonal, note);
        }
    } else if (acid_tonal_moves(&s->tonal, v->idx)) {
        note = acid_tonal_note(&s->tonal, note);
    }
    note += v->transpose + 12 * (v->shape.raw[SH_OCT] - 64);
    if (v->type == ACID_TYPE_PETRI) note += v->shape.raw[SH_TRANS] - 64;
    return note > 127 ? 127 : note < 0 ? 0 : note;
}

float acid_voice_note_log2(const acid_synth_t *s, const acid_voice_t *v, int note)
{
    return note_log2(s, note) + v->shape.fine;
}

float acid_voice_note_hz(const acid_synth_t *s, const acid_voice_t *v, int note)
{
    float hz = note_hz(s, note);
    return v->shape.fine ? hz * acid_exp2_acc(v->shape.fine) : hz;
}

int acid_voice_slot_note(const acid_synth_t *s, const acid_voice_t *v, int note)
{
    return slot_note(s, v, note);
}

static void held_remove(acid_voice_t *v, int note)
{
    int j = 0;
    for (int i = 0; i < v->nheld; i++) {
        if (v->held[i] != note) {
            v->held_at[j] = v->held_at[i];
            v->held_src[j] = v->held_src[i];
            v->held[j++] = v->held[i];
        }
    }
    v->nheld = j;
}

void acid_voice_held_remove(acid_voice_t *v, int note)
{
    held_remove(v, note);
}

static void note_release(acid_synth_t *s, acid_voice_t *v, int note)
{
    int top = v->nheld > 0 && v->held[v->nheld - 1] == note;
    held_remove(v, note);
    if (v->nheld == 0) {
        v->release_at = v->now;
    }
    if (v->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_note_off(&v->poly.va, note);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_note_off(&v->poly.ep, note);
    }
    if (v->pet) {
        acid_petri_note_off(v->pet, note); // и после смены типа: голос не залипнет
    }
    if (top && v->nheld > 0) {
        // Отпустили верхнюю при зажатой нижней: глайд обратно, как в 303.
        v->target_log2 = acid_voice_note_log2(s, v, slot_note(s, v, v->held[v->nheld - 1]));
        v->gliding = 1;
    }
}

void acid_voice_note_release(acid_synth_t *s, acid_voice_t *v, int note)
{
    note_release(s, v, note);
}

// Пересчёт дорогих величин раз в CTRL_BLOCK сэмплов.
static float shape_attack(acid_voice_t *v, float sr)
{
    int a = v->shape.raw[SH_ATK];
    if (!a) return 1;
    v->shape.attack = fminf(1, v->shape.attack + CTRL_BLOCK * 254.0f * acid_rcp(sr * a));
    return v->shape.attack;
}

static float control_update(acid_synth_t *s, acid_voice_t *v)
{
    // exp2f из libm - сотни тактов на плате: пока высота стоит (нет слайда), берём прошлую частоту.
    float pitch = acid_voice_pitch_out(v);
    if (pitch != v->ctl_log2) {
        v->ctl_log2 = pitch;
#ifdef __XTENSA__
        // На плате точный полином (0.0005 цента) вместо libm. На ПК exp2f: демо сравнивается с эталоном,
        // и любая работа над частотой сдвигает фазу генератора (замер: ряд Тейлора 3e-5 дал -14 dBFS).
        v->ctl_hz = acid_exp2_acc(pitch);
#else
        v->ctl_hz = exp2f(pitch);
#endif
    }
    float hz = v->ctl_hz;
    acid_osc_set_freq(&v->osc, hz, acid_voice_slot_sr(s, v));
    if (acid_drive_on(&v->drv)) {
        acid_drive_pitch(&v->drv, hz);
    }

    float cutoff = v->cut_base + v->fenv_amount * v->fenv.value;
    float sr = acid_voice_slot_sr(s, v);
    if (v->shape.mode) {
        float env = v->fenv.value * shape_attack(v, sr);
        if (v->shape.mode == SH_DIODE) {
            v->shape.duty = fminf(0.5f, fmaxf(0.33f, 0.41f + 0.028f * (pitch - 6.78f)));
            // Экспоненциальная развёртка, глубина зависит от акцента.
            cutoff = v->cut_base * acid_exp2_acc(env * v->fenv_amount * (5.0f / 6000));
        } else {
            cutoff = v->cut_base + env * v->fenv_amount;
        }
        acid_shape_prepare(&v->shape, cutoff, v->res, sr, pitch, CTRL_BLOCK);
        return 0;
    }
    return acid_vfilt_ladder_coef(cutoff, sr);
}

// Время слота: отложенное отпускание короткой ноты.
static void slot_tick(acid_synth_t *s, acid_voice_t *v)
{
    v->now++;
    if (v->pend_note >= 0 && (int32_t)(v->now - v->pend_at) >= 0) {
        note_release(s, v, v->pend_note);
        v->pend_note = -1;
    }
}

void acid_voice_slot_tick(acid_synth_t *s, acid_voice_t *v)
{
    slot_tick(s, v);
}

// Тишина фильтра и перегруза: тройное правило сна, все три условия должны выполняться одновременно.
static inline float voice_filter(acid_voice_t *v, float x)
{
    if (v->shape.mode) return acid_shape_tick(&v->shape, x);
    return acid_vfilt_ladder_tick(&v->flt, x, &v->lc);
}

static inline int voice_filter_quiet(const acid_voice_t *v)
{
    if (v->shape.mode) return acid_shape_quiet(&v->shape);
    return acid_vfilt_ladder_quiet(&v->flt, VFILT_SLEEP);
}

static inline int voice_drive_asleep(const acid_voice_t *v)
{
    return !acid_drive_on(&v->drv) || v->drv.quiet >= ACID_DRIVE_SLEEP;
}

// Следующий блок Plaits в pbuf: 12 сэмплов, молчащий голос не считаем.
static void plaits_refill(acid_voice_t *v, int gate)
{
    v->ppos = 0;
    if (acid_drive_on(&v->drv)) {
        acid_drive_pitch(&v->drv, acid_exp2(acid_voice_pitch_out(v)));
    }
    if (!gate && v->idle >= IDLE_BLOCKS) {
        if (voice_drive_asleep(v)) {
            v->gain_s = v->gain; // все условия сна: громкость можно приравнять к цели
        }
        memset(v->pbuf, 0, sizeof v->pbuf);
        return;
    }
    acid_plaits_params_t *p = &v->pp;
    p->note = 12.0f * (acid_voice_pitch_out(v) - log2f(440.0f)) + 69.0f;
    p->trigger = gate && !v->retrig;
    v->retrig = 0;
    p->level = gate ? (v->accented ? 1.0f : 1.0f - v->p_accent) : 0.0f;
    acid_plaits_params_t pp = *p;
    if (v->half) { // Plaits на 24 кГц: октава вверх (мотор ждёт 48 кГц) и компенсация спада
        pp.note += 12.0f;
        pp.decay = pp.decay > 0.15f ? pp.decay - 0.15f : 0.0f;
    }
    acid_plaits_render(v->plaits, &pp, v->pbuf, ACID_PLAITS_BLOCK);
    int quiet = !gate;
    for (int i = 0; i < ACID_PLAITS_BLOCK && quiet; i++) {
        quiet = fabsf(v->pbuf[i]) <= PLAITS_QUIET;
    }
    v->idle = quiet ? v->idle + 1 : 0;
}

static inline int slot_glide_advance(acid_voice_t *v, int *gate)
{
    if (!v->gliding) {
        return 0;
    }
    if (v->gstep_inc > 0.0f) {
        float base_inc = v->seq_step_inc > 0.0f ? v->seq_step_inc : v->gstep_inc;
        float inc = v->half ? 2.0f * base_inc : base_inc;
        v->gphase += inc;
        int stepped = 0;
        if (v->gphase >= 1.0f - 0.5f * inc) {
            v->gphase -= 1.0f;
            if (v->gphase < 0.0f) {
                v->gphase = 0.0f;
            }
            float diff = v->target_log2 - v->pitch_log2;
            if (fabsf(diff) <= v->gstep * 1.0001f) {
                v->pitch_log2 = v->target_log2;
                v->gphase = 0.0f;
                v->gliding = 0;
                v->seq_step_inc = 0.0f;
            } else {
                v->pitch_log2 += diff > 0.0f ? v->gstep : -v->gstep;
            }
            stepped = v->gart;
        }
        if (v->gliding && v->ggate < 1.0f && v->gphase >= v->ggate) {
            *gate = 0;
        }
        return stepped;
    }
    if (v->seq_inc != 0.0f) {
        float inc = v->half ? 2.0f * v->seq_inc : v->seq_inc;
        float diff = v->target_log2 - v->pitch_log2;
        if (fabsf(diff) <= fabsf(inc)) {
            v->pitch_log2 = v->target_log2;
            v->gliding = 0;
            v->seq_inc = 0.0f;
        } else {
            v->pitch_log2 += inc;
        }
        return 0;
    }
    float gc = v->half ? v->glide_coef * v->glide_coef : v->glide_coef; // полюс за два сэмпла
    v->pitch_log2 = v->target_log2 + (v->pitch_log2 - v->target_log2) * gc;
    return 0;
}

// Сэмпл голоса Plaits с громкостью слота: блоки по 12.
static float plaits_next(acid_voice_t *v, int gate)
{
    if (slot_glide_advance(v, &gate)) {
        v->retrig = 1;
    }
    if (v->rtg_gate_left > 0) {
        v->rtg_gate_left--;
    } else if (v->rtg_gate_left == 0) {
        gate = 0;
    }
    if (v->ppos == ACID_PLAITS_BLOCK) {
        plaits_refill(v, gate);
    }
    float y = v->pbuf[v->ppos++];
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y * PLAITS_GAIN) * g; // громкость слота после: не меняет характер
    }
    return y * (PLAITS_GAIN * g);
}

// Кусок голоса Plaits: те же сэмплы, что n вызовов plaits_next, но блок pbuf уходит в выход одним проходом.
static void plaits_run(acid_voice_t *v, int gate, float *out, int n)
{
    while (n > 0) {
        if (v->gliding || v->rtg_gate_left >= 0 || (v->drv.drive == 0 && v->drv.wet > 0.0f)) {
            *out++ = plaits_next(v, gate); // слайд, гейт ретриггера или затухание выключенного перегруза считают по сэмплу
            n--;
            continue;
        }
        if (v->ppos == ACID_PLAITS_BLOCK) {
            plaits_refill(v, gate);
        }
        int m = ACID_PLAITS_BLOCK - v->ppos;
        m = m > n ? n : m;
        const float *y = &v->pbuf[v->ppos];
        float gs = v->gain_s, gt = v->gain;
        if (gs == gt) {
            if (acid_drive_on(&v->drv)) {
                for (int i = 0; i < m; i++) {
                    out[i] = y[i] * PLAITS_GAIN;
                }
                acid_drive_run_n(&v->drv, out, m);
                for (int i = 0; i < m; i++) {
                    out[i] = out[i] * gt;
                }
            } else {
                float g = PLAITS_GAIN * gt;
                for (int i = 0; i < m; i++) {
                    out[i] = y[i] * g;
                }
            }
        } else {
            float c = v->half ? 2.0f * v->gain_coef : v->gain_coef;
            if (acid_drive_on(&v->drv)) {
                for (int i = 0; i < m; i++) {
                    out[i] = y[i] * PLAITS_GAIN;
                }
                acid_drive_run_n(&v->drv, out, m);
                for (int i = 0; i < m; i++) {
                    gs = smooth_step(gs, gt, c);
                    out[i] = out[i] * gs;
                }
            } else {
                for (int i = 0; i < m; i++) {
                    gs = smooth_step(gs, gt, c);
                    out[i] = y[i] * (PLAITS_GAIN * gs);
                }
            }
            v->gain_s = gs;
        }
        v->ppos += m;
        out += m;
        n -= m;
    }
}

// Один сэмпл 303 до громкости голоса и перегруза: общий для voice_next и кускового пути.
static inline __attribute__((always_inline)) int voice_sample(acid_synth_t *s, acid_voice_t *v, int gate, float *y_out,
                                                             float *amp_out)
{
    if (slot_glide_advance(v, &gate)) {
        acid_vfilt_decay_trigger(&v->fenv, 1.0f);
    }
    if (v->rtg_gate_left > 0) {
        v->rtg_gate_left--;
    } else if (v->rtg_gate_left == 0) {
        gate = 0;
    }
    acid_vfilt_amp_gate(&v->amp, gate);
    if (!gate && v->amp.value < AMP_SLEEP) {
        v->amp.value = 0.0f; // движок молчит: фильтр и перегруз досчитываются нулевым входом
        return 0;
    }
    if (v->ctrl_left == 0) {
        v->g = control_update(s, v);
        if (!v->shape.mode) acid_vfilt_ladder_prep(&v->lc, v->g, v->res);
        v->ctrl_left = CTRL_BLOCK;
    }
    v->ctrl_left--;

    float x;
    if (v->wave && v->shape.mode == SH_DIODE) {
        // Несимметричный импульс с зависящей от высоты скважностью, без DC.
        acid_osc_t *o = &v->osc;
        float duty = v->shape.duty;
        float t = o->phase - duty;
        x = (t < 0 ? 2.0f : 0.0f) - 2 * duty + acid_osc_blep(o->phase, o->inc, o->idt)
            - acid_osc_blep(t < 0 ? t + 1 : t, o->inc, o->idt);
        acid_osc_advance(o);
    } else {
        x = v->wave ? acid_osc_square(&v->osc) : acid_osc_saw(&v->osc);
    }
    float amp;
    if (v->half) {
        acid_vfilt_decay_next2(&v->fenv);
        amp = acid_vfilt_amp_next2(&v->amp);
    } else {
        acid_vfilt_decay_next(&v->fenv);
        amp = acid_vfilt_amp_next(&v->amp);
    }
    float y = voice_filter(v, x);
    amp *= v->accent_gain;
    *y_out = y;
    *amp_out = amp;
    return 1;
}

// Хвост ladder 303 после остановки движка: нулевой вход, коэффициенты фильтра и огибающая доживают.
static float voice_filter_tail_303(acid_synth_t *s, acid_voice_t *v)
{
    if (v->ctrl_left == 0) {
        v->g = control_update(s, v);
        if (!v->shape.mode) acid_vfilt_ladder_prep(&v->lc, v->g, v->res);
        v->ctrl_left = CTRL_BLOCK;
    }
    v->ctrl_left--;
    if (v->half) {
        acid_vfilt_decay_next2(&v->fenv);
    } else {
        acid_vfilt_decay_next(&v->fenv);
    }
    return voice_filter(v, 0.0f);
}

// Сэмпл голоса 303 с громкостью голоса. Пока фильтр или перегруз активны, вход в них нулевой.
static inline __attribute__((always_inline)) float voice_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    float y, amp;
    int engine_on = voice_sample(s, v, gate, &y, &amp);
    if (engine_on) {
        v->tail_gain = amp;
    } else {
        // VCA-хвост спадает сам, даже если лесенка на RES=127 звенит вечно: затем вход перегруза точный ноль.
        v->tail_gain *= (v->half ? v->amp.rel * v->amp.rel : v->amp.rel);
        if (!voice_filter_quiet(v) && v->tail_gain >= TAIL_SLEEP) {
            y = voice_filter_tail_303(s, v);
            amp = v->tail_gain;
        } else {
            v->tail_gain = 0.0f;
            if (voice_drive_asleep(v)) {
                v->gain_s = v->gain;
                return 0.0f; // все три условия: движок, фильтр и перегруз спят
            }
            y = 0.0f;
            amp = 0.0f;
        }
    }
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y * amp) * g; // акцент бьёт в перегруз сильнее, громкость голоса после
    }
    return y * (amp * g);
}

// Коэффициенты фильтра PETRI раз в CTRL_BLOCK: срез и огибающая в октавах, маршруты из модуляций таблицы.
static void petri_ctrl(acid_synth_t *s, acid_voice_t *v)
{
    acid_petri_t *p = v->pet;
    for (int i = 0; i < ACID_PETRI_MODS; i++) {
        v->pet_mod[i] += (acid_petri_mod(p, i) - v->pet_mod[i]) * PETRI_MOD_K;
    }
    if (acid_petri_jumped(p)) {
        acid_vfilt_decay_trigger(&v->fenv, 1.0f); // прыжок сеятеля бьёт огибающую
    }
    const float *d = s->petri_depth, *m = v->pet_mod;
    float env = v->pet_env + d[2] * (m[2] + m[4]); // вихрь рядом и прыжок
    env = env < 0.0f ? 0.0f : env > 1.0f ? 1.0f : env;
    float res = v->res + d[1] * m[1];
    res = res < 0.0f ? 0.0f : res > 0.97f ? 0.97f : res;
    float oct = v->pet_cut_oct + env * v->fenv.value * 6.0f + d[0] * m[0] * 4.0f;
    float sr = acid_voice_slot_sr(s, v);
    if (v->shape.mode) {
        float extra = v->accented ? v->shape.raw[SH_ACC] * (2.0f / 127) : 0;
        oct = v->pet_cut_oct + (env * 6 + extra) * v->fenv.value * shape_attack(v, sr) + d[0] * m[0] * 4;
        acid_shape_prepare(&v->shape, acid_exp2(oct), res, sr, v->pitch_log2, CTRL_BLOCK);
        return;
    }
    float hz = acid_exp2(oct); // на половинной частоте слот идёт на 24 кГц
    hz = hz > 0.42f * sr ? 0.42f * sr : hz;
    v->g = acid_vfilt_ladder_coef(hz, sr);
    acid_vfilt_ladder_prep(&v->lc, v->g, res);
}

// Один сэмпл PETRI до громкости голоса и перегруза: общий для petri_next и кускового пути.
static inline __attribute__((always_inline)) int petri_sample(acid_synth_t *s, acid_voice_t *v, float *y_out)
{
    if (!v->pet || !acid_petri_active(v->pet)) {
        return 0; // движок молчит: хвост фильтра и перегруза досчитывается ниже
    }
    if (v->ctrl_left == 0) {
        petri_ctrl(s, v);
        v->ctrl_left = CTRL_BLOCK;
    }
    v->ctrl_left--;
    if (v->half) {
        acid_vfilt_decay_next2(&v->fenv);
    } else {
        acid_vfilt_decay_next(&v->fenv);
    }
    *y_out = voice_filter(v, acid_petri_osc(v->pet));
    return 1;
}

// Хвост ladder PETRI после остановки движка: нулевой вход, коэффициенты и огибающая доживают.
static float petri_filter_tail(acid_synth_t *s, acid_voice_t *v)
{
    if (v->ctrl_left == 0) {
        if (v->pet) {
            petri_ctrl(s, v);
        }
        v->ctrl_left = CTRL_BLOCK;
    }
    v->ctrl_left--;
    if (v->half) {
        acid_vfilt_decay_next2(&v->fenv);
    } else {
        acid_vfilt_decay_next(&v->fenv);
    }
    return voice_filter(v, 0.0f);
}

// Сэмпл голоса PETRI с громкостью голоса: сумма голосов чашки -> ladder -> перегруз.
static inline __attribute__((always_inline)) float petri_next(acid_synth_t *s, acid_voice_t *v)
{
    float y;
    if (!petri_sample(s, v, &y)) {
        if (voice_filter_quiet(v)) {
            y = 0.0f;
            if (voice_drive_asleep(v)) {
                v->gain_s = v->gain;
                return 0.0f;
            }
        } else {
            y = petri_filter_tail(s, v);
        }
    }
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y * PETRI_GAIN) * g;
    }
    return y * (PETRI_GAIN * g);
}

// Модуляция ручки огибающей как в Plaits: слабый ход давится, ноль остаётся нулём.
static inline float draw_amt(float amount)
{
    float m = fabsf(amount) - 0.05f;
    if (m < 0.05f) {
        m = 0.05f;
    }
    return amount * m * 1.05f;
}

// Модуляция X/Y огибающей с ограничением в 0..1.
static inline float draw_mod(float base, float amount, float env)
{
    float v = base + draw_amt(amount) * env;
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

// Управляющая частота DRAW раз в CTRL_BLOCK: высота с P ENV, частота для slot_sr (48 или 24 кГц),
// срез SVF по цвету LPG. При полностью открытом фильтре - байпас без работы.
static void draw_ctrl(acid_synth_t *s, acid_voice_t *v)
{
    float env = v->wvf.decay.value;
    float p_oct;
    if (v->pp.sustained) {
        p_oct = draw_amt(v->pp.fm_env) * (1.0f / 12.0f);
    } else {
        p_oct = draw_amt(v->pp.fm_env) * (env * env * 4.0f);
    }
    float hz = acid_exp2_acc(acid_voice_pitch_out(v) + p_oct);
    v->ctl_hz = hz;
    if (acid_drive_on(&v->drv)) {
        acid_drive_pitch(&v->drv, hz);
    }
    float sr = acid_voice_slot_sr(s, v);
    v->wt_f0 = hz * acid_rcp(sr);

    float lpg = v->pp.lpg_colour;
    if (lpg < 0.0f) {
        lpg = 0.0f;
    } else if (lpg > 1.0f) {
        lpg = 1.0f;
    }
    float cutoff = 500.0f * acid_exp2_acc(lpg * 6.5f);
    if (cutoff >= 0.45f * sr) {
        if (v->wvf.mode != ACID_VFILT_BYPASS) {
            v->wvf.svf.ic1 = 0.0f;
            v->wvf.svf.ic2 = 0.0f;
        }
        v->wvf.mode = ACID_VFILT_BYPASS;
    } else {
        acid_vfilt_prep_svf(&v->wvf, acid_vfilt_svf_g(cutoff, sr), 0.7f);
        v->wvf.mode = ACID_VFILT_SVF_LP;
    }
}

static inline int draw_filter_quiet(const acid_voice_t *v)
{
    return acid_vfilt_quiet(&v->wvf, VFILT_SLEEP);
}

// Один сэмпл DRAW до громкости голоса и перегруза: осциллятор, VCA, SVF LP (или байпас).
static inline __attribute__((always_inline)) int draw_sample(acid_synth_t *s, acid_voice_t *v, int gate, float *y_out)
{
    if (slot_glide_advance(v, &gate)) {
        acid_vfilt_decay_trigger(&v->wvf.decay, 1.0f);
    }
    if (v->retrig) {
        v->retrig = 0;
        acid_vfilt_decay_trigger(&v->wvf.decay, 1.0f);
    }
    if (v->rtg_gate_left > 0) {
        v->rtg_gate_left--;
    } else if (v->rtg_gate_left == 0) {
        gate = 0;
    }
    acid_vfilt_amp_gate(&v->wvf.amp, gate);
    if (!gate && v->wvf.amp.value < AMP_SLEEP) {
        v->wvf.amp.value = 0.0f;
        v->wvf.decay.value = 0.0f;
        return 0; // движок молчит: фильтр и перегруз доживают нулевым входом
    }
    if (v->ctrl_left == 0) {
        draw_ctrl(s, v);
        v->ctrl_left = CTRL_BLOCK;
    }
    v->ctrl_left--;
    float amp;
    if (v->half) {
        acid_vfilt_decay_next2(&v->wvf.decay);
        amp = acid_vfilt_amp_next2(&v->wvf.amp);
    } else {
        acid_vfilt_decay_next(&v->wvf.decay);
        amp = acid_vfilt_amp_next(&v->wvf.amp);
    }
    float env_xy = v->pp.sustained ? 0.0f : v->wvf.decay.value;
    float timbre = draw_mod(v->pp.timbre, v->pp.timbre_env, env_xy);
    float morph = draw_mod(v->pp.morph, v->pp.morph_env, env_xy);
    float osc;
    acid_wt_engine_tick(&v->wt, v->wt_f0, timbre, morph, v->pp.harmonics, &osc);
    float y = osc * amp;
    if (!v->accented) {
        y *= 1.0f - v->p_accent;
    }
    if (v->wvf.mode == ACID_VFILT_SVF_LP) {
        y = acid_vfilt_svf_tick_lp(&v->wvf, y);
    } else if (v->wvf.mode == ACID_VFILT_SVF_BP) {
        y = acid_vfilt_svf_tick_bp(&v->wvf, y);
    } else if (v->wvf.mode == ACID_VFILT_SVF_HP) {
        y = acid_vfilt_svf_tick_hp(&v->wvf, y);
    }
    *y_out = y;
    return 1;
}

// Хвост SVF DRAW после остановки движка: нулевой вход, состояние доживает.
static float draw_filter_tail(acid_voice_t *v)
{
    if (v->wvf.mode == ACID_VFILT_SVF_LP) {
        return acid_vfilt_svf_tick_lp(&v->wvf, 0.0f);
    }
    if (v->wvf.mode == ACID_VFILT_SVF_BP) {
        return acid_vfilt_svf_tick_bp(&v->wvf, 0.0f);
    }
    if (v->wvf.mode == ACID_VFILT_SVF_HP) {
        return acid_vfilt_svf_tick_hp(&v->wvf, 0.0f);
    }
    return 0.0f;
}

// Сэмпл голоса DRAW с громкостью голоса: осциллятор -> VCA -> SVF -> перегруз.
static inline __attribute__((always_inline)) float draw_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    float y;
    if (!draw_sample(s, v, gate, &y)) {
        if (draw_filter_quiet(v)) {
            y = 0.0f;
            if (voice_drive_asleep(v)) {
                v->gain_s = v->gain;
                return 0.0f; // все три условия: движок, фильтр и перегруз спят
            }
        } else {
            y = draw_filter_tail(v);
        }
    }
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y * DRAW_GAIN) * g;
    }
    return y * (DRAW_GAIN * g);
}

// Один сэмпл POLY VA до громкости голоса и перегруза.
static float poly_va_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    (void)s;
    (void)gate;
    float y = 0.0f;
    int on = acid_poly_va_render(&v->poly.va, &y, 1);
    if (!on && voice_drive_asleep(v)) {
        v->gain_s = v->gain;
        return 0.0f;
    }
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    y *= POLY_VA_GAIN;
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y) * g;
    }
    return y * g;
}

// Кусок POLY VA: движок отдаёт сумму 6 голосов кусками, перегруз и громкость - поверх нулевого хвоста до сна.
static void poly_va_run(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    (void)s;
    int done = 0;
    float tmp[PVA_CHUNK];
    while (done < n) {
        int sub = n - done < PVA_CHUNK ? n - done : PVA_CHUNK;
        int on = acid_poly_va_render(&v->poly.va, tmp, sub);
        if (!on && voice_drive_asleep(v)) {
            v->gain_s = v->gain;
            memset(out + done, 0, (size_t)(n - done) * sizeof *out);
            return;
        }
        for (int i = 0; i < sub; i++) {
            tmp[i] *= POLY_VA_GAIN;
        }
        int drive_on = acid_drive_on(&v->drv);
        int single = v->drv.drive == 0 && v->drv.wet > 0.0f;
        float g = v->gain_s;
        float gc = v->half ? 2.0f * v->gain_coef : v->gain_coef;
        if (drive_on && !single) {
            acid_drive_run_n(&v->drv, tmp, sub);
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = tmp[i] * g;
            }
        } else if (drive_on) {
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = acid_drive_run(&v->drv, tmp[i]) * g;
            }
        } else {
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = tmp[i] * g;
            }
        }
        v->gain_s = g;
        done += sub;
    }
}

// Один сэмпл POLY EP до громкости голоса и перегруза.
static float poly_ep_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    (void)s;
    (void)gate;
    float y = 0.0f;
    int on = acid_poly_ep_render(&v->poly.ep, &y, 1);
    if (!on && voice_drive_asleep(v)) {
        v->gain_s = v->gain;
        return 0.0f;
    }
    float g = v->gain_s;
    if (g != v->gain) {
        g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
        v->gain_s = g;
    }
    y *= POLY_EP_GAIN;
    if (acid_drive_on(&v->drv)) {
        return acid_drive_run(&v->drv, y) * g;
    }
    return y * g;
}

static void poly_ep_run(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    (void)s;
    int done = 0;
    float tmp[PVA_CHUNK];
    while (done < n) {
        int sub = n - done < PVA_CHUNK ? n - done : PVA_CHUNK;
        int on = acid_poly_ep_render(&v->poly.ep, tmp, sub);
        if (!on && voice_drive_asleep(v)) {
            v->gain_s = v->gain;
            memset(out + done, 0, (size_t)(n - done) * sizeof *out);
            return;
        }
        for (int i = 0; i < sub; i++) {
            tmp[i] *= POLY_EP_GAIN;
        }
        int drive_on = acid_drive_on(&v->drv);
        int single = v->drv.drive == 0 && v->drv.wet > 0.0f;
        float g = v->gain_s;
        float gc = v->half ? 2.0f * v->gain_coef : v->gain_coef;
        if (drive_on && !single) {
            acid_drive_run_n(&v->drv, tmp, sub);
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = tmp[i] * g;
            }
        } else if (drive_on) {
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = acid_drive_run(&v->drv, tmp[i]) * g;
            }
        } else {
            for (int i = 0; i < sub; i++) {
                if (g != v->gain) {
                    g = smooth_step(g, v->gain, gc);
                }
                out[done + i] = tmp[i] * g;
            }
        }
        v->gain_s = g;
        done += sub;
    }
}

// Громкость смены типа: уход, приход. Уход до нуля только ставит switch_pending: смена типа идёт в фазе событий.
static float fade_step(acid_voice_t *v)
{
    int step = v->half ? 2 : 1; // на половинной частоте сэмпл слоя - за два
    if (v->fade > 0) {
        float g = (float)v->fade / FADE_N;
        v->fade -= step;
        if (v->fade <= 0) {
            v->fade = 0;
            v->switch_pending = 1;
        }
        return g;
    }
    float g = (float)(FADE_N + v->fade) / FADE_N;
    v->fade = v->fade + step > 0 ? 0 : v->fade + step;
    return g;
}

// Сэмпл слота с громкостью: голос его типа, при смене типа - с уходом и приходом.
static float slot_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    if (v->switch_pending) {
        return 0.0f; // ждём смены типа в фазе событий: старый движок не считаем
    }
    float y;
    if (v->type == 0) {
        y = voice_next(s, v, gate);
    } else if (v->type == ACID_TYPE_OFF) {
        y = 0.0f;
    } else if (v->type == ACID_TYPE_PETRI) {
        y = v->pet ? petri_next(s, v) : 0.0f;
    } else if (v->type == ACID_TYPE_DRAW) {
        y = draw_next(s, v, gate);
    } else if (v->type == ACID_TYPE_POLY_VA) {
        y = poly_va_next(s, v, gate);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        y = poly_ep_next(s, v, gate);
    } else {
        y = plaits_next(v, gate);
    }
    return y;
}

// Меняем схему только в нуле усиления. Не запускаем два фильтра одновременно.
static inline void shape_output(const acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    acid_shape_t *f = &v->shape;
    int changing = f->mode != f->raw[SH_FILTER];
    if (!f->mode && !changing && f->wet == 1) return;
    float sr = acid_voice_slot_sr(s, v);
    if (f->mode && v->type != 0 && v->type != ACID_TYPE_PETRI && v->type != ACID_TYPE_OFF)
        acid_shape_post(f, out, n, sr, v->pitch_log2, v->accented);
    if (!changing && f->wet == 1) return;
    float step = 500 * acid_rcp(sr);
    for (int i = 0; i < n; i++) {
        f->wet = changing ? fmaxf(0, f->wet - step) : fminf(1, f->wet + step);
        out[i] *= f->wet;
    }
    if (changing && f->wet == 0) {
        float env = f->env, attack = f->attack;
        acid_shape_reset(f);
        f->wet = 0;
        f->env = env;
        f->attack = attack;
        acid_vfilt_ladder_reset(&v->flt);
        v->ctrl_left = 0;
    }
}

float acid_voice_next(acid_synth_t *s, acid_voice_t *v, int gate)
{
    float y = slot_next(s, v, gate);
    shape_output(s, v, &y, 1);
    return v->switch_pending ? 0 : v->fade ? y * fade_step(v) : y;
}

static inline void drive_flush_run(acid_drive_t *d, float *out, const float *gs, int start, int len)
{
    if (len <= 0) {
        return;
    }
    acid_drive_run_n(d, out + start, len);
    for (int j = 0; j < len; j++) {
        out[start + j] *= gs[j];
    }
}

// Кусок 303: подкуски до границы control_update (CTRL_BLOCK), перегруз куском по активным сэмплам.
// После остановки движка фильтр и перегруз досчитываются нулевым входом до полной тишины (тройное правило сна).
static void voice_run(acid_synth_t *s, acid_voice_t *v, int gate, float *out, int n)
{
    // При выключении перегруза wet убывает и acid_drive_on меняется по сэмплу: тогда гоним перегруз по одному.
    int single = v->drv.drive == 0 && v->drv.wet > 0.0f;
    int on = acid_drive_on(&v->drv);
    float gs[CTRL_BLOCK];
    int done = 0;
    while (done < n) {
        int sub = v->ctrl_left > 0 ? v->ctrl_left : CTRL_BLOCK;
        if (sub > n - done) {
            sub = n - done;
        }
        int run_start = -1, run_len = 0;
        for (int i = 0; i < sub; i++) {
            float y, amp;
            int engine_on = voice_sample(s, v, gate, &y, &amp);
            if (engine_on) {
                v->tail_gain = amp;
            } else {
                if (run_len > 0) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
                v->tail_gain *= (v->half ? v->amp.rel * v->amp.rel : v->amp.rel);
                int filt_on = 0;
                if (!voice_filter_quiet(v) && v->tail_gain >= TAIL_SLEEP) {
                    y = voice_filter_tail_303(s, v);
                    filt_on = 1;
                } else {
                    v->tail_gain = 0.0f;
                    y = 0.0f;
                }
                amp = v->tail_gain;
                if (!filt_on && voice_drive_asleep(v)) {
                    v->gain_s = v->gain;
                    out[done + i] = 0.0f;
                    continue;
                }
            }
            float g = v->gain_s;
            if (g != v->gain) {
                g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
                v->gain_s = g;
            }
            int drive_on = single ? acid_drive_on(&v->drv) : on;
            if (drive_on) {
                if (run_len == 0) {
                    run_start = i;
                }
                out[done + i] = y * amp;
                gs[run_len++] = g;
                if (single) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
            } else {
                out[done + i] = y * (amp * g);
            }
        }
        if (run_len > 0) {
            drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
        }
        done += sub;
    }
}

// Кусок PETRI: подкуски до границы petri_ctrl (CTRL_BLOCK), перегруз куском по активным сэмплам.
static void petri_run(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    int single = v->drv.drive == 0 && v->drv.wet > 0.0f;
    int on = acid_drive_on(&v->drv);
    float gs[CTRL_BLOCK];
    int done = 0;
    while (done < n) {
        int sub = v->ctrl_left > 0 ? v->ctrl_left : CTRL_BLOCK;
        if (sub > n - done) {
            sub = n - done;
        }
        int run_start = -1, run_len = 0;
        for (int i = 0; i < sub; i++) {
            float y;
            int engine_on = petri_sample(s, v, &y);
            if (!engine_on) {
                if (run_len > 0) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
                int filt_on = 0;
                if (!voice_filter_quiet(v)) {
                    y = petri_filter_tail(s, v);
                    filt_on = 1;
                } else {
                    y = 0.0f;
                }
                if (!filt_on && voice_drive_asleep(v)) {
                    v->gain_s = v->gain;
                    out[done + i] = 0.0f;
                    continue;
                }
            }
            float g = v->gain_s;
            if (g != v->gain) {
                g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
                v->gain_s = g;
            }
            int drive_on = single ? acid_drive_on(&v->drv) : on;
            if (drive_on) {
                if (run_len == 0) {
                    run_start = i;
                }
                out[done + i] = y * PETRI_GAIN;
                gs[run_len++] = g;
                if (single) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
            } else {
                out[done + i] = y * (PETRI_GAIN * g);
            }
        }
        if (run_len > 0) {
            drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
        }
        done += sub;
    }
}

// Кусок DRAW: подкуски до границы draw_ctrl (CTRL_BLOCK), перегруз куском по активным сэмплам.
// После остановки движка SVF и перегруз досчитываются нулевым входом до полной тишины.
static void draw_run(acid_synth_t *s, acid_voice_t *v, int gate, float *out, int n)
{
    int single = v->drv.drive == 0 && v->drv.wet > 0.0f;
    int on = acid_drive_on(&v->drv);
    float gs[CTRL_BLOCK];
    int done = 0;
    while (done < n) {
        int sub = v->ctrl_left > 0 ? v->ctrl_left : CTRL_BLOCK;
        if (sub > n - done) {
            sub = n - done;
        }
        int run_start = -1, run_len = 0;
        for (int i = 0; i < sub; i++) {
            float y;
            int engine_on = draw_sample(s, v, gate, &y);
            if (!engine_on) {
                if (run_len > 0) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
                int filt_on = 0;
                if (!draw_filter_quiet(v)) {
                    y = draw_filter_tail(v);
                    filt_on = 1;
                } else {
                    y = 0.0f;
                }
                if (!filt_on && voice_drive_asleep(v)) {
                    v->gain_s = v->gain;
                    out[done + i] = 0.0f;
                    continue;
                }
            }
            float g = v->gain_s;
            if (g != v->gain) {
                g = smooth_step(g, v->gain, v->half ? 2.0f * v->gain_coef : v->gain_coef);
                v->gain_s = g;
            }
            int drive_on = single ? acid_drive_on(&v->drv) : on;
            if (drive_on) {
                if (run_len == 0) {
                    run_start = i;
                }
                out[done + i] = y * DRAW_GAIN;
                gs[run_len++] = g;
                if (single) {
                    drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
                    run_start = -1;
                    run_len = 0;
                }
            } else {
                out[done + i] = y * (DRAW_GAIN * g);
            }
        }
        if (run_len > 0) {
            drive_flush_run(&v->drv, out, gs, done + run_start, run_len);
        }
        done += sub;
    }
}

// Гасим целый кусок только после полного затухания, без сдвига атаки следующей ноты.
static int silent_chunk(acid_voice_t *v, int n)
{
    if (v->nheld || v->gliding || v->rtg_gate_left > 0 || !voice_drive_asleep(v)) return 0;
    switch (v->type) {
    case 0:
        if (v->amp.value != 0 || v->tail_gain != 0) return 0;
        v->amp.gate = 0;
        break;
    case ACID_TYPE_DRAW:
        if (v->retrig || v->wvf.amp.value != 0 || !draw_filter_quiet(v)) return 0;
        v->wvf.amp.gate = 0;
        v->wvf.decay.value = 0;
        break;
    case ACID_TYPE_PETRI:
        return 0; // у чашки остаётся собственное время
    case ACID_TYPE_POLY_VA:
        if (acid_poly_va_active(&v->poly.va)) return 0;
        break;
    case ACID_TYPE_POLY_EP:
        if (acid_poly_ep_active(&v->poly.ep)) return 0;
        break;
    case ACID_TYPE_OFF:
        break;
    default:
        if (v->idle < IDLE_BLOCKS || acid_drive_on(&v->drv)) return 0;
        if (v->idle == IDLE_BLOCKS) {
            if (v->ppos != ACID_PLAITS_BLOCK) return 0;
            memset(v->pbuf, 0, sizeof v->pbuf);
            v->idle++; // теперь весь остаток pbuf гарантированно нулевой
        }
        v->ppos = 1 + (v->ppos + n - 1) % ACID_PLAITS_BLOCK;
        break;
    }
    v->gain_s = v->gain;
    return 1;
}

// n сэмплов слота со временем слота: то же, что на каждом сэмпле slot_tick и slot_next, но разбор типа - раз на
// кусок, а не на сэмпл (на плате обвязка сэмпла стоила слоту ~45 мкс на блок 2 мс). Гейт внутри куска не
// меняется: ноты приходят между кусками, а отложенное отпускание и смена типа идут по сэмплу.
static void slot_run_raw(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    while (n > 0) {
        int m = n;
        if (v->pend_note >= 0) {
            int32_t d = (int32_t)(v->pend_at - v->now); // отпускание - на d-м сэмпле отсюда
            m = d > 1 ? (d - 1 < n ? d - 1 : n) : 0;
        }
        if (m == 0 || v->switch_pending) {
            slot_tick(s, v);
            *out++ = slot_next(s, v, v->nheld > 0);
            n--;
            continue;
        }
        int gate = v->nheld > 0;
        v->now += (uint32_t)m;
        if (!gate && silent_chunk(v, m)) {
            memset(out, 0, (size_t)m * sizeof *out);
        } else if (v->type == 0) {
            voice_run(s, v, gate, out, m);
        } else if (v->type == ACID_TYPE_OFF || (v->type == ACID_TYPE_PETRI && !v->pet)) {
            memset(out, 0, (size_t)m * sizeof *out);
        } else if (v->type == ACID_TYPE_PETRI) {
            petri_run(s, v, out, m);
        } else if (v->type == ACID_TYPE_DRAW) {
            draw_run(s, v, gate, out, m);
        } else if (v->type == ACID_TYPE_POLY_VA) {
            poly_va_run(s, v, out, m);
        } else if (v->type == ACID_TYPE_POLY_EP) {
            poly_ep_run(s, v, out, m);
        } else {
            plaits_run(v, gate, out, m);
        }
        out += m;
        n -= m;
    }
}

static void slot_run(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    // Смена типа гасит и хвост выходного фильтра. Делим на границе
    // фейда, чтобы после неё не продвигать состояние старого голоса.
    while (n > 0) {
        int m = n;
        if (v->fade) {
            int left = v->fade > 0 ? v->fade : -v->fade;
            if (v->half) left = (left + 1) / 2;
            if (left < m) m = left;
        }
        slot_run_raw(s, v, out, m);
        if (!v->switch_pending) {
            shape_output(s, v, out, m);
            if (v->fade) {
                for (int i = 0; i < m; i++) out[i] *= fade_step(v);
            }
        }
        out += m;
        n -= m;
    }
}

void acid_voice_run(acid_synth_t *s, acid_voice_t *v, float *out, int n)
{
    slot_run(s, v, out, n);
}

// Голос на половинную частоту или обратно: перегруз под новую частоту, высота и фильтр - на ближайшем сэмпле.
static void voice_rate(acid_synth_t *s, acid_voice_t *lv, int half)
{
    lv->half = half;
    lv->hph = 0;
    acid_drive_set_rate(&lv->drv, acid_voice_slot_sr(s, lv));
    if (lv->pet) {
        acid_petri_set_rate(lv->pet, acid_voice_slot_sr(s, lv));
    }
    if (lv->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_set_rate(&lv->poly.va, acid_voice_slot_sr(s, lv));
    } else if (lv->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_set_rate(&lv->poly.ep, acid_voice_slot_sr(s, lv));
    }
    lv->ctrl_left = 0;
}

static int duck_first_idx(const acid_synth_t *s)
{
    int l0 = acid_voice_layer_on(&s->voice[ACID_SLOTS]), l1 = acid_voice_layer_on(&s->voice[ACID_SLOTS + 1]);
    if (!l0) {
        return 1;
    }
    if (!l1) {
        return 0;
    }
    return acid_sched_layer_prio(s, 0) <= acid_sched_layer_prio(s, 1) ? 0 : 1;
}

// Сэмпл голоса vk, добавить к y. Время голоса идёт всегда; у слоёв (2..3) выключенный голос не трогаем.
static inline float voice_add(acid_synth_t *s, int vk, float y)
{
    acid_voice_t *lv = &s->voice[vk];
    int layer = vk >= ACID_SLOTS;
    if (layer && !acid_voice_layer_on(lv)) {
        return y; // выключенный слой не трогаем вовсе: стек нот возьмёт у синта при включении
    }
    slot_tick(s, lv);
    float duck = 1.0f;
    if (layer) {
        // Защита на ступенях 3-4: слой плавно уходит и, затихнув, не считается.
        int k = vk - ACID_SLOTS;
        float *d = &s->layer_duck[k];
        int ducked = s->tight >= 4 || (s->tight == 3 && k == duck_first_idx(s));
        if (ducked) {
            if (*d == 0.0f) {
                return y;
            }
            *d = *d > ACID_DUCK_DOWN ? *d - ACID_DUCK_DOWN : 0.0f;
        } else if (*d < 1.0f) {
            *d = *d < 1.0f - ACID_DUCK_UP ? *d + ACID_DUCK_UP : 1.0f;
        }
        duck = *d;
    }
    int half = s->auto_half[vk] || (layer && s->tight >= 2); // Auto-Eco или защита
    if (half != lv->half) {
        voice_rate(s, lv, half);
    }
    float out;
    if (!lv->half) {
        out = acid_voice_next(s, lv, lv->nheld > 0);
        lv->hlast = out;
    } else if ((lv->hph ^= 1) != 0) {
        // Половинная частота: считаем каждый второй сэмпл, между ними середина.
        float n = acid_voice_next(s, lv, lv->nheld > 0);
        out = 0.5f * (lv->hlast + n);
        lv->hlast = n;
    } else {
        out = lv->hlast;
    }
    return y + duck * out; // громкость, панорама и посылы шины - в acid_synth_render_mix_lr
}

// Голос vk куском: полная и половинная частота (при обычных условиях) считаются кусками.
// Один путь для всех 4 голосов: у слоёв дополнительно защита по приоритету и выключение в OFF.
static void voice_mix(acid_synth_t *s, int vk, float *out, size_t n)
{
    acid_voice_t *lv = &s->voice[vk];
    int layer = vk >= ACID_SLOTS;
    int k = layer ? vk - ACID_SLOTS : 0;
    float tmp[MIX_CHUNK];
    size_t i = 0;
    while (i < n) {
        if (layer && !acid_voice_layer_on(lv)) {
            return;
        }
        int half = s->auto_half[vk] || (layer && s->tight >= 2);
        int ducked = layer && (s->tight >= 4 || (s->tight == 3 && k == duck_first_idx(s)));
        float d = layer ? s->layer_duck[k] : 1.0f;
        if (half && lv->half && !ducked && d == 1.0f && lv->fade == 0 && lv->pend_note < 0 && lv->hph == 0 &&
            (n - i) >= 2) {
            size_t pairs = (n - i) / 2;
            if (pairs > MIX_CHUNK) {
                pairs = MIX_CHUNK;
            }
            slot_run(s, lv, tmp, (int)pairs);
            lv->now += (uint32_t)pairs; // slot_run прибавил pairs, а выходных сэмплов 2 * pairs
            float prev = lv->hlast;
            for (size_t j = 0; j < pairs; j++) {
                float cur = tmp[j];
                out[i + 2 * j] += 0.5f * (prev + cur);
                out[i + 2 * j + 1] += cur;
                prev = cur;
            }
            lv->hlast = prev;
            i += 2 * pairs;
            continue;
        }
        if (half || lv->half || ducked || d != 1.0f || lv->fade != 0) {
            out[i] = voice_add(s, vk, out[i]);
            i++;
            continue;
        }
        size_t m = n - i < MIX_CHUNK ? n - i : MIX_CHUNK;
        slot_run(s, lv, tmp, (int)m);
        for (size_t j = 0; j < m; j++) {
            out[i + j] = out[i + j] + tmp[j];
        }
        lv->hlast = tmp[m - 1];
        i += m;
    }
}

void acid_voice_voice_mix(acid_synth_t *s, int k, float *out, size_t n)
{
    voice_mix(s, k, out, n);
}

void acid_voice_layer_mix(acid_synth_t *s, int k, float *out, size_t n)
{
    voice_mix(s, ACID_SLOTS + k, out, n);
}
