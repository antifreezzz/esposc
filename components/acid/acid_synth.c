#include "acid_synth.h"
#include "acid_prof.h"
#include "acid_vfilt.h"
#include "acid_engine.h"
#include "acid_voice.h"
#include "acid_router.h"

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define ACID_MIX_IRAM IRAM_ATTR
#else
#define ACID_MIX_IRAM
#endif

#ifdef ACID_PROFILE
uint32_t acid_prof[ACID_PROF_N];
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "acid_math.h"
#include "acid_mem.h"
#include "acid_mod.h"

#define RES 0.85f
#define FENV_NORMAL_HZ 3000.0f
#define FENV_NORMAL_S 0.25f
#define ACCENT_GAIN 1.4f
#define GLIDE_S 0.06f
#define CUTOFF_HZ 500.0f // база среза 303, пока ручку не трогали
#define HAT_GAIN 0.25f
#define CLAP_GAIN 0.6f
#define DRIVE 0.8f
#define OUT_PEAK 0.5f // -6 dBFS
#define KICK_GAIN 1.45f // +10% пика бочки на выходе после tanh
#define DRUM_CH 1      // MIDI канал 2: барабаны и пэды Control mode
#define DRUM_VEL_FLOOR 0.3f // громкость самого слабого удара пэда
#define SNARE_GAIN 0.8f
#define CYM_GAIN_MAX 1.5f
// Громкость тарелок после включения (крэш, райд, купол): пик удара ~0.8 пика закрытого хэта на Naked Drums.
static const uint8_t CYM_KNOB[ACID_CYM_N] = {28, 35, 40};
#define SYNTH_GAIN 0.9f // общая громкость синтов: на 10% тише прежнего (просьба пользователя)
// Панорамы после включения: синты в центре, ударка немного разведена.
static const uint8_t PAN_DEFAULT[ACID_PANS] = {64, 64, 80, 48, 64};
#define PAGE_DRUMS2 2 // ударка 2: тарелки
#define PAGE_TOMS 3   // перкуссия: томы, рим, ковбелл
#define PAGE_COW 5
#define PAGE_FX 8
#define PAGE_TONAL 9
#define PAGE_SYNTH1 6
#define MIX_CHUNK ACID_SPLIT_MAX // кусок буфера слота 1 в общем рендере
#define FADE_N 192     // 4 мс ухода и столько же прихода при смене типа синтеза
#define MIX_SMOOTH_S 0.006f // сглаживание громкостей, панорам и посылов (~6 мс)
#define IDLE_BLOCKS 400  // 100 мс тишины без гейта: молчащий Plaits не считаем
#define SEQ2_TYPE 11     // синт 2 по умолчанию: FM 2-op (модель Plaits 10)
#define PLAITS_ACCENT 0.4f // обычная нота Plaits тише акцентной на столько
#define RES_KNEE 112   // резонанс 303 выше - свист: самовозбуждение до ACID_LADDER_RES_MAX
#define DRIVE_TONE 64  // тон и вой, пока их не трогали
#define TYPE_ENC 1       // энкодер 2 на странице синта
// В v14 после маршрутов v13 добавлены банки SHAPE четырёх голосов.
static const uint8_t BLOB_MAGIC[4] = {'A', 'S', '5', 14};
static const uint8_t RV_DEFAULT[ACID_REVERB_KNOBS] = {64, 64, 64, 64, 64, 64, 50, 127};
#define PETRI_MODE_ENC 8   // энкодер 9 типа PETRI: режим рельефа 0-3 (список)
#define PETRI_SHAPE_ENC 10 // энкодер 11: форма орбиты 0-4 (список)

// Сырые значения ручек после init для панели: CC, ближайшие к умолчаниям (обратные к lin/expo, округлено).
// По индексу энкодера с 0; страницы 3-7 и 9 берут значения из своих knob[], здесь не используются.
static const uint8_t RAW_DEFAULT[ACID_PAGES][ACID_KNOBS] = {
    [0] = {0, 127, 54, 85, 85, 92, 53, 64, 68, 0, 60, 64, 0, 64, 64, 0},
    [1] = {0, 55, 42, 76, 35, 78, 64, 64, 55, 59, 48, 76, 54, 80, 48, 64},
    [2] = {0, 28, 127, 64, 64, 35, 127, 64, 64, 40, 100, 0, 0, 0, 0, 0},
    [8] = {0, 0, 0, 0, 0, 0, 2, 53, 83, 0, 0, 127, 0, 0, 0, 0},
    [9] = {0, 0, 4, 0, 0, 1, 0, 0, 64, 64, 64, 64, 64, 64, 64, 64},
    // Чашка: Митоз, F и k без сдвига, 4 шага, жители 3/1/2/1, аппетит 0.15, мутагены x1, маршруты -0.6/+0.7/+0.6.
    [ACID_PAGE_PETRI] = {0, 0, 64, 64, 4, 3, 1, 2, 1, 38, 42, 26, 108, 102, 0, 0},
    // Шины V1..V4: громкость 85 (~0.9), панорама по центру 64, посыл дилэя 0; CHORD выкл; 14-15 резерв.
    [ACID_PAGE_BUS] = {0, 85, 64, 0, 85, 64, 0, 85, 64, 0, 85, 64, 0, 0, 0, 0},
};
// Страницы без своих knob[] синтов: их ручки в blob после тональности.
static const uint8_t SAVED_PAGES[ACID_SAVED_PAGES] = {0, 1, 2, 3, 4, 5, 8, ACID_PAGE_GRIDS, ACID_PAGE_PETRI,
                                                     ACID_PAGE_BUS};
// Списки страницы «Чашка» (индекс энкодера с 0): пресет, шаги, численности. 0 - не список.
static const uint8_t PETRI_PAGE_MAX[ACID_KNOBS] = {0, 5, 0, 0, 6, 16, 4, 4, 3, 0, 0, 0, 0, 0, 0, 1};
#define PETRI_FREEZE_ENC 14 // энкодер 15: фриз (64 и выше вкл, каждый переход вверх - переснять)
#define FX_STUTTER_ENC 9    // энкодер 10 страницы эффектов: статтер

// Исполнительские ручки (статтер, фриз, сбивка Grids сейчас): из памяти не восстанавливаются, после включения
// не должны заиграть сами.
static int performance_knob(int page, int enc)
{
    return (page == PAGE_FX && enc == FX_STUTTER_ENC) || (page == ACID_PAGE_PETRI && enc == PETRI_FREEZE_ENC) ||
           (page == ACID_PAGE_GRIDS && enc == DRM_FILL_NOW);
}
// Нетронутые ручки синта по типу: 303 и Plaits (перегруз 0, тон 64, вой 0 у обоих).
static const uint8_t RAW_303[ACID_KNOBS] = {0, 0, 69, 111, 64, 60, 51, 0, 67, 64, 0, 0, 0, 0, 64, 0};
static const uint8_t RAW_PLAITS[ACID_KNOBS] = {0, 0, 64, 64, 64, 38, 64, 67, 64, 64, 64, 64, 68, 0, 64, 0};
// PETRI: срез ~540 Гц, рез 0.6, огибающая 0.5, спад 0.35 с, атака 10 мс, релиз 0.6 с, Высота, контраст 0, Круг,
// радиус 18 клеток, дрейф 2 клетки/с.
static const uint8_t RAW_PETRI[ACID_KNOBS] = {0, 0, 57, 79, 64, 74, 38, 86, 0, 0, 0, 44, 17, 0, 64, 0};
// DRAW: сгиб 0 (чистая форма), угол (0,0) X=0 Y=0, спад 0.3, LPG 0.5 - как у Plaits.
static const uint8_t RAW_DRAW[ACID_KNOBS] = {0, 0, 0, 0, 0, 38, 64, 67, 64, 64, 64, 64, 68, 0, 64, 0};
// POLY VA/EP (заглушки до 4b/4c): ручки по середине, TRANS 64, DRIVE 0, TONE 64, HOWL 0.
static const uint8_t RAW_POLY[ACID_KNOBS] = {0, 0, 64, 64, 64, 64, 64, 67, 64, 64, 64, 64, 64, 0, 64, 0};

// Auto-Eco вынесен в acid_sched.c; рендер зовёт ту же логику из фазы событий.
static void update_auto_eco(acid_synth_t *s)
{
    acid_sched_auto_eco(s);
}

static void type_defaults(acid_synth_t *s, acid_voice_t *v);
static int type_request(acid_synth_t *s, acid_voice_t *v, int t);

static inline float smooth_step(float cur, float target, float coef)
{
    float d = target - cur;
    return fabsf(d) < 1e-5f ? target : cur + d * coef;
}

// Умолчания шин голосов: общая громкость синтов, центр, без посылов дилэя, посыл реверба 64.
static void voice_bus_defaults(acid_voice_bus_t *b)
{
    b->gain = b->gain_s = SYNTH_GAIN;
    b->pan_l = b->pan_r = b->pan_l_s = b->pan_r_s = 1.0f;
    b->delay_send = b->delay_s = 0.0f;
    b->reverb_send = b->reverb_s = 64.0f / 127.0f;
}

static int voice_page_of(int k)
{
    return k < ACID_SLOTS ? PAGE_SYNTH1 + k : ACID_PAGE_LAYER1 + k - ACID_SLOTS;
}

static int synth_page_idx(int page);

// Активен ли голос как PETRI: звучит, выбран или ждёт переключения на PETRI.
static int voice_petri_wanted(const acid_voice_t *v)
{
    return v->pet != NULL || v->type == ACID_TYPE_PETRI || v->sel_type == ACID_TYPE_PETRI ||
           v->next_type == ACID_TYPE_PETRI;
}

// Свободный слот пула чашки Петри: не занят ни одним голосом.
static acid_petri_t *petri_acquire(acid_synth_t *s)
{
    for (int p = 0; p < ACID_PETRI_ACTIVE; p++) {
        int used = 0;
        for (int k = 0; k < ACID_VOICES; k++) {
            used |= s->voice[k].pet == &s->petri_pool[p];
        }
        if (!used) {
            return &s->petri_pool[p];
        }
    }
    return NULL;
}

static int petri_other_count(const acid_synth_t *s, const acid_voice_t *except)
{
    int n = 0;
    for (int k = 0; k < ACID_VOICES; k++) {
        if (&s->voice[k] != except && voice_petri_wanted(&s->voice[k])) {
            n++;
        }
    }
    return n;
}

static void slot_init(acid_voice_t *v, float sr, int type)
{
    acid_shape_init(&v->shape);
    v->type = v->sel_type = v->next_type = type;
    v->fade = 0;
    v->switch_pending = 0;
    v->half = v->hph = 0;
    v->hlast = 0.0f;
    v->tail_gain = 1.0f;
    v->pet = NULL;
    memset(&v->bus, 0, sizeof v->bus);
    memset(v->knob, KNOB_NONE, sizeof v->knob);
    if (!v->plaits) {
        v->plaits = acid_plaits_create(); // один раз: s обнулён до первого init
    } else {
        acid_plaits_init(v->plaits);
    }
    v->pp = (acid_plaits_params_t){0};
    v->ppos = ACID_PLAITS_BLOCK;
    v->retrig = 0;
    v->accented = 0;
    v->idle = IDLE_BLOCKS;
    v->osc = (acid_osc_t){0};
    v->ctl_log2 = NAN; // первый пересчёт считает частоту
    acid_vfilt_ladder_reset(&v->flt);
    acid_drive_init(&v->drv, sr);
    acid_vfilt_decay_init(&v->fenv, FENV_NORMAL_S, sr);
    acid_vfilt_amp_init(&v->amp, 0.003f, 0.01f, sr);
    memset(&v->poly, 0, sizeof v->poly);
    acid_wt_engine_init(&v->wt);
    acid_vfilt_init(&v->wvf, ACID_VFILT_BYPASS);
    acid_vfilt_amp_init(&v->wvf.amp, 0.002f, 0.01f, sr);
    acid_vfilt_decay_init(&v->wvf.decay, 0.013f, sr);
    v->wt_f0 = 0.0f;
    v->gstep = v->ginv = 0.0f;
    v->gstep_inc = v->gphase = 0.0f;
    v->glide_s = GLIDE_S;
    v->glide_coef = expf(-1.0f / (GLIDE_S * sr));
    v->gramp = 0;
    v->gart = 0;
    v->ggate = 1.0f;
    v->rtg_gate_left = -1;
    v->seq_inc = v->seq_step_inc = 0.0f;
    v->pitch_log2 = v->target_log2 = log2f(110.0f);
    v->gliding = 0;
    v->accent_gain = 1.0f;
    v->fenv_amount = FENV_NORMAL_HZ;
    v->res = RES;
    v->wave = 0;
    v->ctrl_left = 0;
    v->g = 0.0f;
    v->cut_base = CUTOFF_HZ;
    v->env_hz = FENV_NORMAL_HZ;
    v->decay_s = FENV_NORMAL_S;
    v->accent_amt = ACCENT_GAIN;
    v->gain = 1.0f; // громкость голоса - в шине voice[].bus, движок отдаёт единичный уровень
    v->gain_s = 1.0f;
    v->gain_coef = 1.0f - expf(-1.0f / (MIX_SMOOTH_S * sr));
    v->transpose = 0;
    v->nheld = 0;
    memset(v->held_src, 0xFF, sizeof v->held_src);
    v->press_at = v->release_at = 0;
    v->now = 0;
    v->pend_note = -1;
}

void acid_synth_set_route(acid_synth_t *s, int voice, int mode, int target)
{
    acid_router_set_route(s, voice, mode, target);
}

int acid_synth_route(const acid_synth_t *s, int voice)
{
    return acid_router_route(s, voice);
}

int acid_synth_route_target(const acid_synth_t *s, int voice)
{
    return acid_router_route_target(s, voice);
}

static void snap_mix_smooth(acid_synth_t *s)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_voice_bus_t *b = &s->voice[k].bus;
        s->voice[k].gain_s = s->voice[k].gain;
        b->gain_s = b->gain;
        b->pan_l_s = b->pan_l;
        b->pan_r_s = b->pan_r;
        b->delay_s = b->delay_send;
        b->reverb_s = b->reverb_send;
    }
    s->drive_s = s->drive;
    s->master_s = s->master;
    for (int k = 0; k < ACID_PANS; k++) {
        s->pan_l_s[k] = s->pan_l[k];
        s->pan_r_s[k] = s->pan_r[k];
    }
    s->send1_s = s->send1;
    s->send2_s = s->send2;
    s->send_drums_s = s->send_drums;
    s->rv_wet_s = s->rv_wet;
    s->rv_send1_s = s->rv_send1;
    s->rv_send2_s = s->rv_send2;
    s->rv_send_drums_s = s->rv_send_drums;
}

void acid_synth_init(acid_synth_t *s, float sr)
{
    s->sr = sr;
    // Сохраняем округление powf + log2f именно этой платформы. На атаке нескольких
    // голосов не надо вызывать powf и log2f из flash.
    for (int n = 0; n < 128; n++) {
        s->midi_hz[n] = acid_midi_to_hz(n);
        s->midi_log2[n] = log2f(s->midi_hz[n]);
    }
    s->mix_coef = 1.0f - expf(-1.0f / (MIX_SMOOTH_S * sr));
    s->seq = NULL;
    s->dseq = NULL;
    s->lid_mute = 0;
    memset(s->lid_held, 0, sizeof s->lid_held);
    memset(s->bsp_held, 0, sizeof s->bsp_held);
    memset(s->lock_base, KNOB_NONE, sizeof s->lock_base);
    memset(s->lock_mask, 0, sizeof s->lock_mask);
    s->drone = 0;
    for (int p = 0; p < ACID_PETRI_ACTIVE; p++) {
        acid_petri_init(&s->petri_pool[p], sr);
        acid_petri_use_baked(&s->petri_pool[p], acid_petri_baked, acid_petri_nbaked);
        acid_petri_set_rate(&s->petri_pool[p], sr);
    }
    s->route[0] = (acid_voice_route_t){ACID_ROUTE_OWN, 0};
    s->route[1] = (acid_voice_route_t){ACID_ROUTE_OWN, 1};
    s->route[2] = (acid_voice_route_t){ACID_ROUTE_LAYER, 0};
    s->route[3] = (acid_voice_route_t){ACID_ROUTE_LAYER, 1};
    for (int k = 0; k < ACID_VOICES; k++) {
        int type = k == 1 ? SEQ2_TYPE : k == 0 ? 0 : ACID_TYPE_OFF;
        slot_init(&s->voice[k], sr, type);
        s->voice[k].idx = k % ACID_SLOTS; // тональность по-прежнему ведёт пары V1/V3 и V2/V4
        type_defaults(s, &s->voice[k]);
        voice_bus_defaults(&s->voice[k].bus);
        s->duo_rr[k] = 0;
        s->duo_last_voice[k] = -1;
    }
    memset(s->auto_half, 0, sizeof s->auto_half);
    memset(s->sched_us, 0, sizeof s->sched_us);
    s->sched_drums_us = s->sched_side_us = s->sched_rev_us = s->sched_ev_us = s->sched_fx_us = 0;
    s->eco_calm = 0;
    s->petri_depth[0] = -0.6f;
    s->petri_depth[1] = 0.7f;
    s->petri_depth[2] = 0.6f;
    s->rv_both_layers = 0;
    s->chord = 0;
    s->last_note_mask = 0;
    s->save = 0;
    acid_kick_init(&s->kick, sr);
    acid_hat_init(&s->hat, sr);
    acid_clap_init(&s->clap, sr);
    acid_snare_init(&s->snare, sr);

    s->kick_gain = KICK_GAIN;
    s->hat_gain = HAT_GAIN;
    s->clap_gain = CLAP_GAIN;
    s->snare_gain = SNARE_GAIN;
    s->drive = DRIVE;
    s->master = 1.0f;
    s->kick_vel = s->hat_vel = s->clap_vel = s->snare_vel = 1.0f;
    s->kick_tune = ACID_KICK_LOW_HZ;
    s->kick_sweep = ACID_KICK_SWEEP_HZ;
    s->kick_pitch_s = ACID_KICK_PITCH_S;
    s->kick_amp_s = ACID_KICK_AMP_S;
    s->hat_tone = ACID_HAT_HZ;
    s->hat_closed_s = ACID_HAT_CLOSED_S;
    s->hat_open_s = ACID_HAT_OPEN_S;
    s->clap_tone = ACID_CLAP_HZ;
    s->clap_tail_s = ACID_CLAP_TAIL_S;
    s->snare_tune = ACID_SNARE_TUNE_HZ;
    s->snare_snappy = ACID_SNARE_SNAPPY;
    s->snare_decay_s = ACID_SNARE_DECAY_S;
    acid_pump_init(&s->pump, sr);
    acid_djf_init(&s->djf, sr);
    acid_clock_init(&s->clock, sr);
    acid_tonal_init(&s->tonal);
    s->clock_now = 0;
    acid_crush_init(&s->crush);
    if (!s->fx_mem) {
        // Дилэй читается каждый сэмпл: во внутреннюю память (в PSRAM он поднимал худший рендер).
        // Статтер работает, только пока включён: в PSRAM.
        s->fx_mem = acid_mem_big(2 * ACID_DELAY_LEN * sizeof *s->fx_mem, 1);
        s->st_mem = acid_mem_big(2 * ACID_STUTTER_LEN * sizeof *s->st_mem, 0);
    }
    if (!s->rv_mem) {
        s->rv_mem = acid_mem_big(ACID_REVERB_MEM * sizeof *s->rv_mem, 1);
    }
    if (!s->fx_mem || !s->st_mem || !s->rv_mem) {
        abort(); // без буферов эффектов играть нечем: лучше перезагрузка, чем запись по NULL
    }
    acid_delay_init(&s->delay, sr, s->fx_mem);
    acid_stutter_init(&s->stutter, sr, s->st_mem);
    acid_reverb_init(&s->reverb, s->rv_mem);
    memcpy(s->rv_raw, RV_DEFAULT, sizeof s->rv_raw);
    memset(s->pitch_raw, 0, sizeof s->pitch_raw);
    s->pitch_raw[3] = 127;
    s->pitch_raw[4] = 127;
    s->rv_wet = 0.0f;
    s->rv_send1 = s->rv_send2 = s->rv_send_drums = 64.0f / 127.0f;
    s->rv_send1_s = s->rv_send2_s = s->rv_send_drums_s = 64.0f / 127.0f;
    s->rv_duck = 1.0f;
    s->rv_narrow = 0.0f;
    memset(s->rv_prev, 0, sizeof s->rv_prev);
    s->send1 = s->send2 = s->send_drums = 0.0f;
    s->send1_s = s->send2_s = s->send_drums_s = 0.0f;
    for (int k = 0; k < ACID_PANS; k++) {
        acid_pan((float)PAN_DEFAULT[k], &s->pan_l[k], &s->pan_r[k]);
    }
    s->dl_time = s->delay.time_knob;
    s->dl_fb = 53;
    s->dl_tone = 83;
    acid_cym_init(&s->cym, sr);
    acid_perc_init(&s->perc, sr);
    s->tight = s->calm = s->hot = s->was2 = 0;
    s->calm_need = ACID_LOAD_CALM;
    for (int k = 0; k < ACID_SLOTS; k++) {
        s->layer_duck[k] = 1.0f;
    }
    s->load_avg = 0.0f;
    s->bank = NULL;
    for (int k = 0; k < 2; k++) {
        s->cym_tail[k] = 127;
        s->cym_tune[k] = 64;
        s->cym_pan[k] = 64;
    }
    for (int w = 0; w < ACID_CYM_N; w++) {
        s->cym.gain[w] = CYM_GAIN_MAX * (float)CYM_KNOB[w] / 127.0f;
    }
    memcpy(s->raw, RAW_DEFAULT, sizeof s->raw);
    acid_beat_init(&s->beat);
    acid_drummer_init(&s->drummer);
    memcpy(s->raw[ACID_PAGE_GRIDS], s->drummer.knob, ACID_KNOBS);
    s->grids_step = -1;
    s->grids_hits = 0;
    s->grids_swing = 0;
    s->page = PAGE_SYNTH1;
    memset(s->mod_base, KNOB_NONE, sizeof s->mod_base);
    memset(s->mod_mask, 0, sizeof s->mod_mask);
    memset(s->mod_unset, 0, sizeof s->mod_unset);
    s->trig = 0;
    update_auto_eco(s);
    snap_mix_smooth(s);
}

int acid_page_from_bsp(int v)
{
    if (v == ACID_BSP_PETRI) {
        return ACID_PAGE_PETRI;
    }
    if (v >= ACID_BSP_MOD_FIRST && v < ACID_BSP_MOD_FIRST + ACID_MODS) {
        return ACID_PAGE_MOD1 + v - ACID_BSP_MOD_FIRST;
    }
    if (v >= 0 && v < ACID_BSP_USER_FIRST) {
        return v;
    }
    if (v >= ACID_BSP_USER_FIRST && v < ACID_BSP_LAYER1) {
        return ACID_PAGES + v - ACID_BSP_USER_FIRST;
    }
    if (v >= ACID_BSP_LAYER1 && v < ACID_BSP_LAYER1 + ACID_SLOTS) {
        return ACID_PAGE_LAYER1 + v - ACID_BSP_LAYER1;
    }
    return -1;
}

int acid_page_to_bsp(int page)
{
    if (page == ACID_PAGE_PETRI) {
        return ACID_BSP_PETRI;
    }
    if (page >= ACID_PAGE_MOD1 && page < ACID_PAGE_MOD1 + ACID_MODS) {
        return ACID_BSP_MOD_FIRST + page - ACID_PAGE_MOD1;
    }
    if (page >= 0 && page < ACID_PAGE_LAYER1) {
        return page;
    }
    if (page >= ACID_PAGE_LAYER1 && page < ACID_PAGE_LAYER1 + ACID_SLOTS) {
        return ACID_BSP_LAYER1 + page - ACID_PAGE_LAYER1;
    }
    if (page >= ACID_PAGES && page < ACID_PAGES + ACID_BSP_LAYER1 - ACID_BSP_USER_FIRST) {
        return ACID_BSP_USER_FIRST + page - ACID_PAGES;
    }
    return -1;
}

void acid_synth_set_bank(acid_synth_t *s, const acid_bank_t *b)
{
    s->bank = b;
}

void acid_synth_set_load(acid_synth_t *s, float load)
{
    // Одиночный тяжёлый блок буфер выхода переживёт, лавину даёт устойчивый перегруз: смотрим на среднее.
    s->load_avg += (load - s->load_avg) * (1.0f / ACID_LOAD_AVG);
    load = s->load_avg;
    if (load >= ACID_LOAD_HIGH) {
        s->calm = 0;
        if (!s->tight) {
            s->tight = 1;
            s->hot = 0;
            acid_perc_set_limit(&s->perc, 1);
            acid_cym_set_limit(&s->cym, 1);
        }
        int l0 = acid_voice_layer_on(&s->voice[ACID_SLOTS]), l1 = acid_voice_layer_on(&s->voice[ACID_SLOTS + 1]);
        int layers = l0 || l1, both_layers = l0 && l1; // без слоёв ступеням 2-4 нечего делать
        int all_half = (!l0 || s->auto_half[ACID_SLOTS]) && (!l1 || s->auto_half[ACID_SLOTS + 1]);
        if (s->tight == 1 && layers && (load >= ACID_LOAD_OVER || ++s->hot >= ACID_LOAD_STEP)) {
            // Одного голоса перкуссии не хватило: слои на половинную частоту, а если активные уже на half -
            // сразу приглушаем младший слой.
            // Повтор без полного успокоения - слои возвращались зря: ждать вдвое дольше, без качелей.
            s->tight = all_half ? 3 : 2;
            s->hot = 0;
            s->calm_need = s->was2 && s->calm_need < 16 * ACID_LOAD_CALM ? 2 * s->calm_need : s->calm_need;
            s->was2 = 1;
        } else if (s->tight == 2 &&
                   (++s->hot >= ACID_LOAD_STEP || (load >= ACID_LOAD_OVER && s->hot >= ACID_LOAD_SETTLE))) {
            s->tight = 3; // половинной частоты мало: глушим младший по приоритету слой
            s->hot = 0;
        } else if (s->tight == 3 && both_layers &&
                   (++s->hot >= ACID_LOAD_STEP || (load >= ACID_LOAD_OVER && s->hot >= ACID_LOAD_SETTLE))) {
            s->tight = 4; // глушим оба слоя и реверберацию
            s->hot = 0;
        }
    } else if (s->tight) {
        s->hot = 0;
        s->calm = load < ACID_LOAD_LOW ? s->calm + 1 : 0;
        if (s->calm >= (s->tight >= 2 ? s->calm_need : ACID_LOAD_CALM)) {
            s->calm = 0;
            if (--s->tight == 0) { // назад по ступеням: сначала слои, потом перкуссия и тарелки
                acid_perc_set_limit(&s->perc, ACID_PERC_SOUNDING);
                acid_cym_set_limit(&s->cym, ACID_CYM_SLOTS - ACID_CYM_RESERVE);
                s->calm_need = ACID_LOAD_CALM;
                s->was2 = 0;
            }
        }
    }
}

static void slot_set_glide(acid_voice_t *sl, float sr, float t)
{
    sl->glide_s = t;
    sl->glide_coef = expf(-1.0f / (t * sr));
    sl->gstep_inc = sl->gstep > 0.0f ? 1.0f / (t * sr) : 0.0f;
}

float acid_slot_pitch(const acid_voice_t *v)
{
    return acid_voice_pitch_out(v);
}

float acid_synth_pitch_hz(const acid_synth_t *s)
{
    return exp2f(acid_voice_pitch_out(&s->voice[0]));
}

void acid_synth_notes_off(acid_synth_t *s)
{
    acid_router_notes_off(s);
}

static void drum_on(acid_synth_t *s, int note, int vel)
{
    // Пэды BSP при мягкой игре дают velocity 3-30: без пола такие удары не слышны.
    float v = DRUM_VEL_FLOOR + (1.0f - DRUM_VEL_FLOOR) * (float)vel / 127.0f;
    if (note == 36) {
        s->trig |= ACID_TRIG_KICK;
        acid_kick_trigger_vel(&s->kick, v);
        s->kick_vel = v;
        if (!(s->lid_mute & 0x10)) acid_pump_hit(&s->pump, v); // от ноты: при бочке в нуле тоже качает
    } else if (note == 38 || note == 40) {
        s->trig |= ACID_TRIG_SNARE;
        acid_snare_trigger(&s->snare);
        s->snare_vel = v;
    } else if (note == 39) {
        s->trig |= ACID_TRIG_CLAP;
        acid_clap_trigger(&s->clap);
        s->clap_vel = v;
    } else if (note == 42 || note == 44 || note == 46) {
        s->trig |= ACID_TRIG_HAT;
        acid_hat_trigger(&s->hat, note == 46);
        s->hat_vel = v;
    } else if (acid_perc_inst_of(note, NULL) >= 0) {
        s->trig |= ACID_TRIG_PERC;
        acid_perc_trigger(&s->perc, note, v);
    } else if (note == 49 || note == 51 || note == 53) {
        // Без пола: слои записанной динамики делит ручка чувствительности (страница 2).
        acid_cym_trigger(&s->cym, s->bank, note, (float)vel / 127.0f);
    }
}

static inline float lin(int v, float a, float b)
{
    return a + (b - a) * (float)v * (1.0f / 127.0f); // без деления на каждом вызове
}

// 2^x по дробной части; log2(b/a) у констант складывает компилятор (иначе libm на управляющей частоте).
static inline __attribute__((always_inline)) float expo(int v, float a, float b)
{
    return a * acid_exp2_acc((float)v * (1.0f / 127.0f) * log2f(b / a));
}

static void page_mix(acid_synth_t *s, int slot, int v)
{
    switch (slot) {
    case 1:
        s->master = lin(v, 0.0f, 1.0f);
        if (s->clock_now == 0) s->master_s = s->master;
        break;
    case 2:
        s->drive = expo(v, 0.3f, 3.0f);
        if (s->clock_now == 0) s->drive_s = s->drive;
        break;
    case 3:
    case 4: {
        int k = slot - 3;
        float g = lin(v, 0.0f, 1.5f * SYNTH_GAIN);
        acid_voice_bus_t *b = &s->voice[k].bus;
        b->gain = g;
        if (s->clock_now == 0 || s->voice[k].now == 0) {
            b->gain_s = g;
        }
        break;
    }
    case 5: s->kick_gain = lin(v, 0.0f, 2.0f); break;
    case 6: s->hat_gain = lin(v, 0.0f, 0.6f); break;
    case 7: s->clap_gain = lin(v, 0.0f, 1.2f); break;
    case 8: s->snare_gain = lin(v, 0.0f, 1.5f); break;
    case 9: acid_pump_set_depth(&s->pump, lin(v, 0.0f, 1.0f)); break;
    case 10: acid_pump_set_release(&s->pump, expo(v, 0.03f, 0.9f)); break;
    case 11: acid_djf_set(&s->djf, v, s->djf.res_knob); break;
    case 12: acid_djf_set(&s->djf, s->djf.knob, v); break;
    case 13:
    case 14: {
        int k = slot - 13;
        acid_voice_bus_t *b = &s->voice[k].bus;
        acid_pan((float)v, &b->pan_l, &b->pan_r);
        if (s->clock_now == 0 || s->voice[k].now == 0) {
            b->pan_l_s = b->pan_l;
            b->pan_r_s = b->pan_r;
        }
        acid_pan((float)v, &s->pan_l[ACID_PAN_SYNTH1 + k], &s->pan_r[ACID_PAN_SYNTH1 + k]);
        if (s->clock_now == 0) {
            s->pan_l_s[ACID_PAN_SYNTH1 + k] = s->pan_l[ACID_PAN_SYNTH1 + k];
            s->pan_r_s[ACID_PAN_SYNTH1 + k] = s->pan_r[ACID_PAN_SYNTH1 + k];
        }
        break;
    }
    default: break;
    }
}

// Страница BUS: 12 ручек шин V1..V4 (gain, pan, delay_send) + CHORD (хранится до 4a) + резерв.
static void page_bus(acid_synth_t *s, int slot, int v)
{
    if (slot >= 1 && slot <= 12) {
        int k = (slot - 1) / 3, field = (slot - 1) % 3;
        acid_voice_bus_t *b = &s->voice[k].bus;
        if (field == 0) {
            b->gain = lin(v, 0.0f, 1.5f * SYNTH_GAIN);
            if (s->clock_now == 0 || s->voice[k].now == 0) {
                b->gain_s = b->gain;
            }
        } else if (field == 1) {
            acid_pan((float)v, &b->pan_l, &b->pan_r);
            if (s->clock_now == 0 || s->voice[k].now == 0) {
                b->pan_l_s = b->pan_l;
                b->pan_r_s = b->pan_r;
            }
        } else {
            b->delay_send = lin(v, 0.0f, 1.0f);
            if (s->clock_now == 0 || s->voice[k].now == 0) {
                b->delay_s = b->delay_send;
            }
        }
    } else if (slot == 13) {
        s->chord = (uint8_t)v; // CHORD на странице BUS: состояние читает роутер
    }
}

static void page_drums(acid_synth_t *s, int slot, int v)
{
    switch (slot) {
    case 1: s->kick_tune = expo(v, 35.0f, 80.0f); break;
    case 2: s->kick_sweep = lin(v, 0.0f, 300.0f); break;
    case 3: s->kick_pitch_s = expo(v, 0.005f, 0.1f); break;
    case 4: s->kick_amp_s = expo(v, 0.04f, 0.5f); break;
    case 5: s->hat_tone = expo(v, 3000.0f, 12000.0f); break;
    case 6: s->hat_closed_s = expo(v, 0.005f, 0.08f); break;
    case 7: s->hat_open_s = expo(v, 0.05f, 0.8f); break;
    case 8: s->clap_tone = expo(v, 600.0f, 3000.0f); break;
    case 9: s->clap_tail_s = expo(v, 0.03f, 0.4f); break;
    case 10: s->snare_tune = expo(v, 120.0f, 350.0f); break;
    case 11: s->snare_snappy = lin(v, 0.0f, 1.0f); break;
    case 12: s->snare_decay_s = expo(v, 0.03f, 0.3f); break;
    case 13:
        acid_pan((float)v, &s->pan_l[ACID_PAN_HAT], &s->pan_r[ACID_PAN_HAT]);
        if (s->clock_now == 0) {
            s->pan_l_s[ACID_PAN_HAT] = s->pan_l[ACID_PAN_HAT];
            s->pan_r_s[ACID_PAN_HAT] = s->pan_r[ACID_PAN_HAT];
        }
        return;
    case 14:
        acid_pan((float)v, &s->pan_l[ACID_PAN_CLAP], &s->pan_r[ACID_PAN_CLAP]);
        if (s->clock_now == 0) {
            s->pan_l_s[ACID_PAN_CLAP] = s->pan_l[ACID_PAN_CLAP];
            s->pan_r_s[ACID_PAN_CLAP] = s->pan_r[ACID_PAN_CLAP];
        }
        return;
    case 15:
        acid_pan((float)v, &s->pan_l[ACID_PAN_SNARE], &s->pan_r[ACID_PAN_SNARE]);
        if (s->clock_now == 0) {
            s->pan_l_s[ACID_PAN_SNARE] = s->pan_l[ACID_PAN_SNARE];
            s->pan_r_s[ACID_PAN_SNARE] = s->pan_r[ACID_PAN_SNARE];
        }
        return;
    default: return;
    }
    acid_kick_set(&s->kick, s->kick_tune, s->kick_sweep, s->kick_pitch_s, s->kick_amp_s);
    acid_hat_set(&s->hat, s->hat_tone, s->hat_closed_s, s->hat_open_s);
    acid_clap_set(&s->clap, s->clap_tone, s->clap_tail_s);
    acid_snare_set(&s->snare, s->snare_tune, s->snare_snappy, s->snare_decay_s);
}

// Страница 2: тарелки. Крэш энкодеры 2-5, райд 6-9 (купол следом за райдом), 10 купол, 11 чувствительность.
static void page_drums2(acid_synth_t *s, int slot, int v)
{
    if (slot >= 1 && slot <= 8) {
        int k = (slot - 1) / 4, w = k == 0 ? ACID_CYM_CRASH : ACID_CYM_RIDE;
        float gain = s->cym.gain[w];
        switch ((slot - 1) % 4) {
        case 0: gain = lin(v, 0.0f, CYM_GAIN_MAX); break;
        case 1: s->cym_tail[k] = (uint8_t)v; break;
        case 2: s->cym_tune[k] = (uint8_t)v; break;
        default: s->cym_pan[k] = (uint8_t)v; break;
        }
        acid_cym_set(&s->cym, w, gain, s->cym_tail[k], s->cym_tune[k], s->cym_pan[k]);
    } else if (slot == 9) {
        acid_cym_set(&s->cym, ACID_CYM_BELL, lin(v, 0.0f, CYM_GAIN_MAX), 127, 64, 64);
    } else if (slot == 10) {
        acid_cym_set_sens(&s->cym, lin(v, 0.0f, 1.0f));
    }
}

static inline float bip(int v)
{
    float x = (float)(v - 64) * (1.0f / 63.0f);
    return x < -1.0f ? -1.0f : x;
}

// Транспозиция: на экране 64 - без сдвига, 52..76 - -12..+12 полутонов, остальное игнор.
static void transpose_set(acid_voice_t *sl, int v)
{
    if (v >= 52 && v <= 76) {
        sl->transpose = v - 64;
    }
}

// Резонанс 303: до RES_KNEE прежняя шкала (0.97 на 127), выше - до самовозбуждения.
static float res_knob(int v)
{
    if (v <= RES_KNEE) {
        return lin(v, 0.0f, 0.97f);
    }
    float k = lin(RES_KNEE, 0.0f, 0.97f);
    return k + (ACID_LADDER_RES_MAX - k) * (float)(v - RES_KNEE) / (float)(127 - RES_KNEE);
}

// Перегруз слота: общие энкодеры 303 и Plaits. Ручки перегруза помнятся по типу, как остальные.
static int drive_knob(acid_voice_t *sl, int slot, int v)
{
    acid_drive_t *d = &sl->drv;
    switch (slot) {
    case DRIVE_ENC: acid_drive_set(d, v, d->tone, d->howl); return 1;
    case DRIVE_ENC + 1: acid_drive_set(d, d->drive, v, d->howl); return 1;
    case DRIVE_ENC + 2: acid_drive_set(d, d->drive, d->tone, v); return 1;
    default: return 0;
    }
}

// Ручки 303, slot - индекс энкодера с 0.
static void knob_303(acid_synth_t *s, acid_voice_t *sl, int slot, int v)
{
    switch (slot) {
    case 2: sl->cut_base = expo(v, 60.0f, 3000.0f); break;
    case 3:
        sl->res = res_knob(v);
        acid_vfilt_ladder_prep(&sl->lc, sl->g, sl->res); // резонанс - сразу, как раньше на каждом сэмпле
        break;
    case 4: sl->env_hz = lin(v, 0.0f, 6000.0f); break;
    case 5: sl->decay_s = expo(v, 0.05f, 1.5f); break;
    case 6: sl->accent_amt = lin(v, 1.0f, 2.0f); break;
    case 7: sl->wave = v <= 1 ? v : sl->wave; break; // 0 пила, 1 меандр
    case 8: slot_set_glide(sl, s->sr, expo(v, 0.01f, 0.3f)); break;
    case 9: transpose_set(sl, v); break;
    default: break;
    }
}

static void knob_plaits(acid_synth_t *s, acid_voice_t *sl, int slot, int v)
{
    acid_plaits_params_t *p = &sl->pp;
    switch (slot) {
    case 2: p->harmonics = lin(v, 0.0f, 1.0f); break;
    case 3: p->timbre = lin(v, 0.0f, 1.0f); break;
    case 4: p->morph = lin(v, 0.0f, 1.0f); break;
    case 5: p->decay = lin(v, 0.0f, 1.0f); break;
    case 6: p->lpg_colour = lin(v, 0.0f, 1.0f); break;
    case 7: slot_set_glide(sl, s->sr, expo(v, 0.01f, 0.3f)); break;
    case 8: transpose_set(sl, v); break;
    case 9: p->timbre_env = bip(v); break;
    case 10: p->morph_env = bip(v); break;
    case 11: p->fm_env = bip(v); break;
    case 12: sl->p_accent = lin(v, 0.0f, 0.75f); break;
    default: break;
    }
}

// DRAW: спад огибающей (DECAY) переводим в коэффициенты VCA и внутренней огибающей X/Y/P ENV.
// Коэффициенты считаются под полную частоту s->sr; на 24 кГц шаг идёт через next2.
static void draw_configure(acid_synth_t *s, acid_voice_t *v)
{
    float d = v->pp.decay;
    if (d < 0.0f) {
        d = 0.0f;
    } else if (d > 1.0f) {
        d = 1.0f;
    }
    float tau_env = 0.0025f * acid_exp2_acc(d * 8.0f);
    float tau_rel = 0.005f * acid_exp2_acc(d * 6.0f);
    acid_vfilt_decay_set(&v->wvf.decay, tau_env, s->sr);
    v->wvf.amp.att = expf(-1.0f / (0.002f * s->sr));
    v->wvf.amp.rel = expf(-1.0f / (tau_rel * s->sr));
}

// Ручки DRAW: раскладка как у Plaits (FOLD, WAVE X, WAVE Y, DECAY, LPG, GLIDE, TRANS, X ENV, Y ENV,
// P ENV, ACCENT). Спад и цвет LPG сразу пересчитывают свои коэффициенты.
static void knob_draw(acid_synth_t *s, acid_voice_t *sl, int slot, int val)
{
    knob_plaits(s, sl, slot, val);
    if (slot == 5) {
        draw_configure(s, sl);
    }
    sl->ctrl_left = 0;
}

// Ручки PETRI на синте: фильтр и огибающие. Режим, контраст, орбита и центр считает панель (снимает таблицу).
static void knob_petri(acid_synth_t *s, acid_voice_t *sl, int slot, int v)
{
    const uint8_t *k = sl->knob[ACID_TYPE_PETRI];
    switch (slot) {
    case 2:
        sl->cut_base = expo(v, 60.0f, 8000.0f);
        sl->pet_cut_oct = log2f(sl->cut_base);
        break;
    case 3: sl->res = lin(v, 0.0f, 0.97f); break;
    case 4: sl->pet_env = lin(v, 0.0f, 1.0f); break;
    case 5: sl->decay_s = expo(v, 0.03f, 2.0f); break;
    case 6:
    case 7: {
        int a = slot == 6 ? v : (k[6] != KNOB_NONE ? k[6] : RAW_PETRI[6]);
        int r = slot == 7 ? v : (k[7] != KNOB_NONE ? k[7] : RAW_PETRI[7]);
        if (sl->pet) {
            acid_petri_set_env(sl->pet, expo(a, 0.001f, 2.0f), expo(r, 0.02f, 3.0f));
        }
        break;
    }
    default: break;
    }
    if (slot == 5) {
        acid_vfilt_decay_set(&sl->fenv, sl->decay_s, s->sr);
    }
    sl->ctrl_left = 0;
}

// Полифонический VA (тип 27): 11 ручек движка E3..E13, E9 - транспозиция голоса.
static void knob_poly_va(acid_synth_t *s, acid_voice_t *sl, int slot, int val)
{
    (void)s;
    if (slot == ACID_PVA_TRANS) {
        transpose_set(sl, val);
    } else if (slot >= ACID_PVA_WAVE && slot <= ACID_PVA_REL) {
        acid_poly_va_set_param(&sl->poly.va, slot, (uint8_t)val);
    }
    sl->ctrl_left = 0;
}

// Полифоническое электропиано (тип 28): 11 ручек движка E3..E13, E9 - транспозиция голоса.
static void knob_poly_ep(acid_synth_t *s, acid_voice_t *sl, int slot, int val)
{
    (void)s;
    if (slot == ACID_PEP_TRANS) {
        transpose_set(sl, val);
    } else if (slot >= ACID_PEP_CHAR && slot <= ACID_PEP_DETUNE) {
        acid_poly_ep_set_param(&sl->poly.ep, slot, (uint8_t)val);
    }
    sl->ctrl_left = 0;
}

static void knob_apply(acid_synth_t *s, acid_voice_t *v, int slot, int val)
{
    if (v->type == ACID_TYPE_OFF) {
        return;
    }
    if (drive_knob(v, slot, val)) {
        update_auto_eco(s);
        return;
    }
    if (v->type == 0) {
        knob_303(s, v, slot, val);
    } else if (v->type == ACID_TYPE_PETRI) {
        if (v->pet) {
            knob_petri(s, v, slot, val);
        }
    } else if (v->type == ACID_TYPE_POLY_VA) {
        knob_poly_va(s, v, slot, val);
    } else if (v->type == ACID_TYPE_POLY_EP) {
        knob_poly_ep(s, v, slot, val);
    } else if (v->type == ACID_TYPE_DRAW) {
        knob_draw(s, v, slot, val);
    } else {
        knob_plaits(s, v, slot, val);
    }
}

// Умолчания звучащего типа и поверх них запомненные ручки этого типа.
static void type_defaults_plain(acid_synth_t *s, acid_voice_t *v)
{
    acid_shape_reset(&v->shape);
    slot_set_glide(v, s->sr, GLIDE_S);
    v->transpose = 0;
    acid_drive_init(&v->drv, acid_voice_slot_sr(s, v));
    if (v->type == ACID_TYPE_OFF) {
        return; // голос выключен: ни модели, ни ручек
    }
    if (v->type == 0) {
        v->cut_base = CUTOFF_HZ;
        v->env_hz = FENV_NORMAL_HZ;
        v->decay_s = FENV_NORMAL_S;
        v->accent_amt = ACCENT_GAIN;
        v->res = RES;
        acid_vfilt_ladder_prep(&v->lc, v->g, v->res);
        v->wave = 0;
    } else if (v->type == ACID_TYPE_PETRI) {
        for (int i = TYPE_ENC + 1; i < DRIVE_ENC; i++) {
            knob_apply(s, v, i, RAW_PETRI[i]); // умолчания - те же формулы, что у ручек
        }
        memset(v->pet_mod, 0, sizeof v->pet_mod);
    } else if (v->type == ACID_TYPE_POLY_VA) {
        acid_poly_va_init(&v->poly.va, acid_voice_slot_sr(s, v));
        for (int i = TYPE_ENC + 1; i <= ACID_PVA_REL; i++) {
            knob_apply(s, v, i, RAW_POLY[i]);
        }
        v->p_accent = PLAITS_ACCENT;
        v->ctrl_left = 0;
    } else if (v->type == ACID_TYPE_POLY_EP) {
        acid_poly_ep_init(&v->poly.ep, acid_voice_slot_sr(s, v));
        for (int i = TYPE_ENC + 1; i <= ACID_PEP_DETUNE; i++) {
            knob_apply(s, v, i, RAW_POLY[i]);
        }
        v->p_accent = PLAITS_ACCENT;
        v->ctrl_left = 0;
    } else if (v->type == ACID_TYPE_DRAW) {
        acid_plaits_params_t *p = &v->pp;
        p->model = 0; // нативный DRAW не ходит в модели Plaits
        p->sustained = s->drone;
        p->harmonics = 0.0f; // сгиб: 0 - чистая форма
        p->timbre = 0.0f;    // ось X: 0 - левый край
        p->morph = 0.0f;     // ось Y: 0 - верхний край
        p->decay = 0.3f;
        p->lpg_colour = 0.5f;
        p->timbre_env = p->morph_env = p->fm_env = 0.0f;
        v->p_accent = PLAITS_ACCENT;
        acid_wt_engine_reset(&v->wt);
        acid_vfilt_reset(&v->wvf);
        v->wvf.mode = ACID_VFILT_BYPASS;
        v->wvf.amp.gate = 0;
        draw_configure(s, v);
        v->ctl_log2 = NAN;
        v->ctrl_left = 0;
    } else {
        acid_plaits_params_t *p = &v->pp;
        p->model = v->type - 1;
        p->sustained = s->drone;
        p->harmonics = 0.5f;
        p->timbre = 0.5f;
        p->morph = 0.5f;
        p->decay = 0.3f; // хвост ~0.1 с: под секвенсор
        p->lpg_colour = 0.5f;
        p->timbre_env = p->morph_env = p->fm_env = 0.0f;
        v->p_accent = PLAITS_ACCENT;
    }
}


// Умолчания звучащего типа и поверх них запомненные ручки этого типа.
static void type_defaults(acid_synth_t *s, acid_voice_t *v)
{
    type_defaults_plain(s, v);
    if (v->type == ACID_TYPE_OFF) {
        update_auto_eco(s);
        return;
    }
    for (int i = TYPE_ENC + 1; i < ACID_KNOBS; i++) {
        if (v->knob[v->type][i] != KNOB_NONE) {
            knob_apply(s, v, i, v->knob[v->type][i]);
        }
    }
    update_auto_eco(s);
}

// Звук уже ушёл: переключаем тип, звучащая нота продолжается новым голосом.
static void type_switch(acid_synth_t *s, acid_voice_t *v)
{
    v->switch_pending = 0;
    int next = v->next_type;
    if (next == ACID_TYPE_PETRI && !v->pet) {
        // Защита от третьего PETRI, если состояние пришло из импорта или гонки: тихо откатываем в 303.
        if (petri_other_count(s, v) >= ACID_PETRI_ACTIVE) {
            next = 0;
        } else {
            v->pet = petri_acquire(s);
            if (!v->pet) {
                next = 0;
            } else {
                acid_petri_kill(v->pet);
                acid_petri_set_rate(v->pet, acid_voice_slot_sr(s, v));
            }
        }
        if (next != ACID_TYPE_PETRI) {
            v->sel_type = v->next_type = next;
        }
    }
    v->type = next;
    s->save = 1;
    if (v->pet) {
        acid_petri_kill(v->pet); // звук уже ушёл: прежние голоса чашки не всплывут
    }
    if (v->pet && v->type != ACID_TYPE_PETRI && v->sel_type != ACID_TYPE_PETRI && v->next_type != ACID_TYPE_PETRI) {
        v->pet = NULL; // ушли с PETRI: слот пула свободен
    }
    type_defaults(s, v);
    if (v->nheld > 0) {
        int top = v->held[v->nheld - 1];
        acid_router_voice_note(s, v, acid_voice_slot_note(s, v, top), v->accented, 0);
        for (int i = 0; v->type == ACID_TYPE_PETRI && v->pet && i < v->nheld; i++) {
            int n = v->held[i]; // весь аккорд, верхняя - последней (самый новый голос)
            acid_petri_note_on(v->pet, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 100);
        }
        for (int i = 0; v->type == ACID_TYPE_POLY_VA && i < v->nheld; i++) {
            int n = v->held[i];
            acid_poly_va_note_on(&v->poly.va, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 0.8f,
                                 v->accented);
        }
        for (int i = 0; v->type == ACID_TYPE_POLY_EP && i < v->nheld; i++) {
            int n = v->held[i];
            acid_poly_ep_note_on(&v->poly.ep, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 0.8f,
                                 v->accented);
        }
        v->ctrl_left = 0;
    }
    v->ppos = ACID_PLAITS_BLOCK;
    v->fade = -FADE_N;
    update_auto_eco(s);
}

// Параметры готового голоса лидера: копия ведомому без повторного пересчёта коэффициентов.
static void poly_copy_params(const acid_synth_t *s, const acid_voice_t *src, acid_voice_t *dst)
{
    (void)s;
    memcpy(dst->shape.raw, src->shape.raw, sizeof dst->shape.raw);
    dst->shape.fine = src->shape.fine;
    dst->transpose = src->transpose;
    dst->glide_s = src->glide_s;
    dst->glide_coef = src->glide_coef;
    dst->ginv = src->ginv;
    dst->gstep = src->gstep;
    dst->gstep_inc = src->gstep_inc;
    dst->gramp = src->gramp;
    dst->gart = src->gart;
    dst->ggate = src->ggate;
    dst->cut_base = src->cut_base;
    dst->env_hz = src->env_hz;
    dst->decay_s = src->decay_s;
    dst->accent_amt = src->accent_amt;
    dst->res = src->res;
    dst->wave = src->wave;
    dst->g = src->g;
    dst->lc = src->lc; // готовые коэффициенты ladder: без пересчёта у ведомого
    dst->fenv.coef = src->fenv.coef;
    dst->p_accent = src->p_accent;
    dst->pp.model = src->pp.model;
    dst->pp.sustained = src->pp.sustained;
    dst->pp.harmonics = src->pp.harmonics;
    dst->pp.timbre = src->pp.timbre;
    dst->pp.morph = src->pp.morph;
    dst->pp.decay = src->pp.decay;
    dst->pp.lpg_colour = src->pp.lpg_colour;
    dst->pp.fm_env = src->pp.fm_env;
    dst->pp.timbre_env = src->pp.timbre_env;
    dst->pp.morph_env = src->pp.morph_env;
    if (dst->type == ACID_TYPE_DRAW) {
        dst->wvf.decay.coef = src->wvf.decay.coef;
        dst->wvf.amp.att = src->wvf.amp.att;
        dst->wvf.amp.rel = src->wvf.amp.rel;
        if (src->wvf.mode != dst->wvf.mode) {
            dst->wvf.mode = src->wvf.mode;
        }
    }
    if (dst->pet && src->pet) {
        dst->pet_env = src->pet_env;
        dst->pet_cut_oct = src->pet_cut_oct;
        acid_petri_set_env(dst->pet, src->pet->attack_s, src->pet->release_s);
        memcpy(dst->pet_mod, src->pet_mod, sizeof dst->pet_mod);
    }
    dst->drv.drive = src->drv.drive;
    dst->drv.tone = src->drv.tone;
    dst->drv.howl = src->drv.howl;
    dst->drv.pre = src->drv.pre;
    dst->drv.post = src->drv.post;
    dst->drv.makeup = src->drv.makeup;
    dst->drv.harm = src->drv.harm;
    dst->drv.howl_g = src->drv.howl_g;
    dst->drv.pre_s = src->drv.pre_s;
    dst->drv.post_s = src->drv.post_s;
    dst->drv.makeup_s = src->drv.makeup_s;
    dst->drv.howl_s = src->drv.howl_s;
    if (dst->type == ACID_TYPE_POLY_VA && src->type == ACID_TYPE_POLY_VA) {
        for (int i = ACID_PVA_WAVE; i <= ACID_PVA_REL; i++) {
            if (i != ACID_PVA_TRANS) {
                acid_poly_va_set_param(&dst->poly.va, i, src->poly.va.raw[i]);
            }
        }
    } else if (dst->type == ACID_TYPE_POLY_EP && src->type == ACID_TYPE_POLY_EP) {
        for (int i = ACID_PEP_CHAR; i <= ACID_PEP_DETUNE; i++) {
            if (i != ACID_PEP_TRANS) {
                acid_poly_ep_set_param(&dst->poly.ep, i, src->poly.ep.raw[i]);
            }
        }
    }
    memcpy(dst->knob, src->knob, sizeof dst->knob);
    dst->ctrl_left = 0;
}

// Ведомый POLY-группы: тот же тип и ручки, производные коэффициенты берутся у лидера.
static void poly_sync_one(acid_synth_t *s, int leader)
{
    const acid_voice_t *L = &s->voice[leader];
    if (s->route[leader].mode != ACID_ROUTE_OWN) {
        return;
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (k == leader || s->route[k].mode != ACID_ROUTE_POLY || s->route[k].target != leader) {
            continue;
        }
        acid_voice_t *f = &s->voice[k];
        if (f->sel_type != L->sel_type || f->next_type != L->next_type) {
            if (L->sel_type == ACID_TYPE_PETRI) {
                if (!type_request(s, f, ACID_TYPE_PETRI) && f->sel_type != ACID_TYPE_OFF) {
                    type_request(s, f, ACID_TYPE_OFF); // лимит PETRI <= 2: лишний ведомый выключен
                }
            } else {
                type_request(s, f, L->sel_type);
            }
        }
        if (f->type == L->type) {
            poly_copy_params(s, L, f);
        } else {
            memcpy(f->knob, L->knob, sizeof f->knob);
        }
    }
}

void acid_synth_poly_sync(acid_synth_t *s, int leader)
{
    if (leader >= 0 && leader < ACID_VOICES) {
        poly_sync_one(s, leader);
    }
}

void acid_synth_poly_sync_all(acid_synth_t *s)
{
    for (int l = 0; l < ACID_VOICES; l++) {
        if (s->route[l].mode == ACID_ROUTE_OWN) {
            poly_sync_one(s, l);
        }
    }
}

static int poly_leader_of(const acid_synth_t *s, int k)
{
    if (k < 0 || k >= ACID_VOICES || s->route[k].mode != ACID_ROUTE_POLY) {
        return -1;
    }
    int l = s->route[k].target;
    return l >= 0 && l < ACID_VOICES && l != k && s->route[l].mode == ACID_ROUTE_OWN ? l : -1;
}

// Смена типа ведомого POLY-группы: базовое состояние движка и копия параметров лидера.
static void poly_type_switch(acid_synth_t *s, acid_voice_t *v, int leader)
{
    v->switch_pending = 0;
    int next = v->next_type;
    if (next == ACID_TYPE_PETRI && !v->pet) {
        if (petri_other_count(s, v) >= ACID_PETRI_ACTIVE) {
            next = 0;
        } else {
            v->pet = petri_acquire(s);
            if (!v->pet) {
                next = 0;
            } else {
                acid_petri_kill(v->pet);
                acid_petri_set_rate(v->pet, acid_voice_slot_sr(s, v));
            }
        }
        if (next != ACID_TYPE_PETRI) {
            v->sel_type = v->next_type = next;
        }
    }
    v->type = next;
    s->save = 1;
    if (v->pet) {
        acid_petri_kill(v->pet);
    }
    if (v->pet && v->type != ACID_TYPE_PETRI && v->sel_type != ACID_TYPE_PETRI && v->next_type != ACID_TYPE_PETRI) {
        v->pet = NULL;
    }
    type_defaults_plain(s, v);
    const acid_voice_t *L = &s->voice[leader];
    if (v->type == L->type) {
        poly_copy_params(s, L, v);
        acid_shape_reset(&v->shape);
    } else if (v->type != ACID_TYPE_OFF) {
        memcpy(v->knob, L->knob, sizeof v->knob);
        for (int i = TYPE_ENC + 1; i < ACID_KNOBS; i++) {
            if (v->knob[v->type][i] != KNOB_NONE) {
                knob_apply(s, v, i, v->knob[v->type][i]);
            }
        }
    }
    if (v->nheld > 0) {
        int top = v->held[v->nheld - 1];
        acid_router_voice_note(s, v, acid_voice_slot_note(s, v, top), v->accented, 0);
        for (int i = 0; v->type == ACID_TYPE_PETRI && v->pet && i < v->nheld; i++) {
            int n = v->held[i];
            acid_petri_note_on(v->pet, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 100);
        }
        for (int i = 0; v->type == ACID_TYPE_POLY_VA && i < v->nheld; i++) {
            int n = v->held[i];
            acid_poly_va_note_on(&v->poly.va, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 0.8f,
                                 v->accented);
        }
        for (int i = 0; v->type == ACID_TYPE_POLY_EP && i < v->nheld; i++) {
            int n = v->held[i];
            acid_poly_ep_note_on(&v->poly.ep, n, acid_voice_note_hz(s, v, acid_voice_slot_note(s, v, n)), 0.8f,
                                 v->accented);
        }
        v->ctrl_left = 0;
    }
    v->ppos = ACID_PLAITS_BLOCK;
    v->fade = -FADE_N;
    update_auto_eco(s);
}

void acid_synth_flush_switches(acid_synth_t *s)
{
    int switched = 0;
    // Два прохода: сначала обычные голоса и лидеры, затем ведомые POLY-групп (лидер уже переключён).
    for (int k = 0; k < ACID_VOICES; k++) {
        if (s->voice[k].switch_pending && poly_leader_of(s, k) < 0) {
            s->voice[k].switch_pending = 0;
            type_switch(s, &s->voice[k]);
            switched = 1;
        }
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        int leader = poly_leader_of(s, k);
        if (s->voice[k].switch_pending && leader >= 0) {
            s->voice[k].switch_pending = 0;
            poly_type_switch(s, &s->voice[k], leader);
            switched = 1;
        }
    }
    // Ручки, маршруты и локи сами обновляют ведомых. В стабильном блоке
    // повторное копирование банков и расчёт коэффициентов не нужны.
    if (switched) acid_synth_poly_sync_all(s);
    // Единый Auto-Eco в фазе событий: ядро 0 спит, частота голосов выбирается до рендера кусков.
    acid_sched_auto_eco(s);
    s->rv_both_layers = (uint8_t)(acid_voice_layer_on(&s->voice[ACID_SLOTS]) &&
                                  acid_voice_layer_on(&s->voice[ACID_SLOTS + 1]));
}

// Запрос типа голоса: PETRI занимает слот пула, не больше двух активных PETRI на синт.
static int type_request(acid_synth_t *s, acid_voice_t *v, int t)
{
    if (t == ACID_TYPE_PETRI && !v->pet) {
        if (petri_other_count(s, v) >= ACID_PETRI_ACTIVE) {
            return 0; // уже два других PETRI: запрос отвергнут, тип не меняем
        }
        v->pet = petri_acquire(s);
        if (!v->pet) {
            return 0;
        }
        acid_petri_kill(v->pet);
        acid_petri_set_rate(v->pet, acid_voice_slot_sr(s, v));
    } else if (t != ACID_TYPE_PETRI && v->type != ACID_TYPE_PETRI && v->pet) {
        // Уходим с выбранного PETRI до того, как он зазвучал: слот пула сразу свободен.
        acid_petri_kill(v->pet);
        v->pet = NULL;
    }
    v->sel_type = t;
    v->next_type = t;
    if (v->switch_pending) {
        v->fade = 0; // звук уже ушёл: flush сменит тип сразу на последний выбранный
        return 1;
    }
    if (v->fade > 0 || t == v->type) {
        return 1; // уже уходим (тип возьмём последний) или он и так звучит
    }
    // Уход с текущей громкости: если ещё шёл приход, без скачка.
    v->fade = v->fade < 0 ? FADE_N + v->fade : FADE_N;
    if (v->fade == 0) {
        v->fade = 1;
    }
    return 1;
}

// Страница эффектов: хруст, посылы и ручки дилэя, статтер.
static void page_fx(acid_synth_t *s, int slot, int v)
{
    switch (slot) {
    case 1: acid_crush_set(&s->crush, v, s->crush.rate_knob); break;
    case 2: acid_crush_set(&s->crush, s->crush.bits_knob, v); break;
    case 3:
    case 4: {
        int k = slot - 3;
        acid_voice_bus_t *b = &s->voice[k].bus;
        b->delay_send = lin(v, 0.0f, 1.0f);
        if (s->clock_now == 0 || s->voice[k].now == 0) {
            b->delay_s = b->delay_send;
        }
        break;
    }
    case 5:
        s->send_drums = lin(v, 0.0f, 1.0f);
        if (s->clock_now == 0) s->send_drums_s = s->send_drums;
        break;
    case 6: s->dl_time = v <= 4 ? v : s->dl_time; break;
    case 7: s->dl_fb = v; break;
    case 8: s->dl_tone = v; break;
    case 9: acid_stutter_set(&s->stutter, v); break;
    case 10: acid_delay_set_motion(&s->delay, v, s->delay.width); break;
    case 11: acid_delay_set_motion(&s->delay, s->delay.motion, v); break;
    case 15:
        s->rv_wet = lin(v, 0.0f, 1.0f);
        if (v == 0 || s->clock_now == 0) {
            s->rv_wet_s = s->rv_wet;
        }
        if (v == 0) {
            acid_reverb_init(&s->reverb, s->rv_mem);
            acid_reverb_set(&s->reverb, s->rv_raw[5], s->rv_raw[6]);
            memset(s->rv_prev, 0, sizeof s->rv_prev);
        }
        break;
    default: break;
    }
    if (slot >= 6 && slot <= 8) {
        acid_delay_set(&s->delay, s->dl_time, s->dl_fb, s->dl_tone);
    }
}

// Списки синта: значение вне списка звук не меняет и не запоминается (зеркало панели показывает действующее).
static int synth_knob_ok(int type, int slot, int v)
{
    if (type == ACID_TYPE_OFF) {
        return 0;
    }
    if (type == ACID_TYPE_PETRI) {
        return !(slot == PETRI_MODE_ENC && v > 3) && !(slot == PETRI_SHAPE_ENC && v > 4);
    }
    if (slot == (type == 0 ? 9 : 8)) {
        return v >= 52 && v <= 76; // transpose
    }
    return !(type == 0 && slot == 7 && v > 1); // wave 303
}

// Страница синта: энкодер 2 - тип синтеза, дальше ручки типа (запоминаются по типам).
// OFF доступен на всех V1..V4; PETRI тоже на всех голосах (лимит активных <= 2).
static void page_synth(acid_synth_t *s, acid_voice_t *sl, int slot, int v)
{
    int vidx = (int)(sl - s->voice);
    // Ведомый POLY-группы: страницы SOUND только для чтения, правка уходит лидеру.
    if (vidx >= 0 && vidx < ACID_VOICES && s->route[vidx].mode == ACID_ROUTE_POLY) {
        int ld = s->route[vidx].target;
        if (ld >= 0 && ld < ACID_VOICES && ld != vidx && s->route[ld].mode == ACID_ROUTE_OWN) {
            vidx = ld;
            sl = &s->voice[ld];
        }
    }
    int page = voice_page_of(vidx);
    if (slot == TYPE_ENC) {
        if (v <= ACID_TYPE_OFF) {
            if (v != sl->sel_type) {
                int was_off = sl->sel_type == ACID_TYPE_OFF;
                if (!type_request(s, sl, v)) {
                    return; // лимит активных PETRI (<= 2) или нет слота пула: тип и состояние не трогаем
                }
                if (was_off && v != ACID_TYPE_OFF && s->route[vidx].mode != ACID_ROUTE_OWN) {
                    int tgt = s->route[vidx].target; // включили ведомый поверх уже идущей ноты лидера
                    if (tgt >= 0 && tgt < ACID_VOICES && tgt != vidx) {
                        acid_router_layer_sync(sl, &s->voice[tgt]);
                    }
                }
                acid_synth_seq_locks(s, vidx, NULL, 0, s->lock_mask[vidx]);
                for (int e = TYPE_ENC + 1; e < ACID_KNOBS; e++) {
                    if (s->mod_mask[page] & (1u << e)) {
                        acid_synth_mod_release(s, page, e);
                    }
                }
            } else {
                type_request(s, sl, v);
            }
            update_auto_eco(s);
        }
    } else if (slot > TYPE_ENC && sl->sel_type != ACID_TYPE_OFF && synth_knob_ok(sl->sel_type, slot, v)) {
        // Ручка - типу на экране. Если он ещё не зазвучал (уходит прежний), применится при переключении.
        sl->knob[sl->sel_type][slot] = (uint8_t)v;
        if (sl->sel_type == sl->type) {
            knob_apply(s, sl, slot, v);
        } else if (slot == DRIVE_ENC) {
            update_auto_eco(s);
        }
    }
    acid_synth_poly_sync(s, vidx);
    if (!s->drone && slot == pl_shape_alias(sl->sel_type, SH_TRANS) && sl->sel_type != ACID_TYPE_OFF)
        acid_router_retune(s, vidx);
}

// Списки страниц 0-2 и 8: значение вне списка ручку не меняет.
static int raw_ok(int page, int slot, int v)
{
    if (page == ACID_PAGE_PETRI) {
        return !PETRI_PAGE_MAX[slot] || v <= PETRI_PAGE_MAX[slot];
    }
    if (page == PAGE_FX) {
        if (slot >= 12 && slot <= 14) {
            return 0; // старые V3/V4 VOL и LYR HALF убраны со страницы эффектов
        }
        return !((slot == 6 || slot == 9) && v > 4) && !(slot == 10 && v > 2);
    }
    return 1;
}

// Страница «Чашка»: синт берёт маршруты (11-13) и фриз (14), остальное - параметры чашки на панели (зеркало raw).
static void page_petri(acid_synth_t *s, int slot, int v)
{
    if (!raw_ok(ACID_PAGE_PETRI, slot, v)) {
        return;
    }
    int was = s->raw[ACID_PAGE_PETRI][slot];
    s->raw[ACID_PAGE_PETRI][slot] = (uint8_t)v;
    if (slot >= 11 && slot <= 13) {
        s->petri_depth[slot - 11] = bip(v);
    } else if (slot == PETRI_FREEZE_ENC && (was >= 64) != (v >= 64)) {
        for (int k = 0; k < ACID_PETRI_ACTIVE; k++) {
            acid_petri_freeze(&s->petri_pool[k], v >= 64); // вверх - снимок звучащей таблицы
        }
    }
}

static void page_reverb(acid_synth_t *s, int slot, int v)
{
    s->rv_raw[slot - 1] = (uint8_t)v;
    switch (slot) {
    case 1:
    case 2:
    case 3:
    case 4: {
        int k = slot - 1;
        acid_voice_bus_t *b = &s->voice[k].bus;
        b->reverb_send = lin(v, 0.0f, 1.0f);
        if (s->clock_now == 0 || s->voice[k].now == 0) {
            b->reverb_s = b->reverb_send;
        }
        break;
    }
    case 5:
        s->rv_send_drums = lin(v, 0.0f, 1.0f);
        if (s->clock_now == 0) s->rv_send_drums_s = s->rv_send_drums;
        break;
    case 6:
    case 7: acid_reverb_set(&s->reverb, s->rv_raw[5], s->rv_raw[6]); break;
    case 8: s->rv_narrow = (float)(127 - v) * (1.0f / 254.0f); break;
    default: break;
    }
}

// Подэкран PITCH: шаг слайда синта 1 и 2 (у синта и его слоя один), строй, GATE синта 1 и 2. Вне списка - игнор.
static void page_pitch(acid_synth_t *s, int slot, int v)
{
    if (slot <= 2 && v < ACID_GLIDES) {
        s->pitch_raw[slot - 1] = (uint8_t)v;
        int art = v >= ACID_GLIDE_SEMI_ART;
        int ramp = !art && v >= ACID_GLIDE_SEMI_RAMP;
        int st = art  ? v - ACID_GLIDE_SEMI_ART + ACID_GLIDE_SEMI
               : ramp ? v - ACID_GLIDE_SEMI_RAMP + ACID_GLIDE_SEMI
                      : v;
        float inv = st == ACID_GLIDE_SEMI ? 12.0f : st == ACID_GLIDE_QUARTER ? 24.0f : 0.0f;
        acid_voice_t *vs[2] = {&s->voice[slot - 1], &s->voice[ACID_SLOTS + slot - 1]};
        for (int i = 0; i < 2; i++) {
            vs[i]->ginv = inv;
            vs[i]->gstep = inv > 0.0f ? 1.0f / inv : 0.0f;
            vs[i]->gstep_inc = vs[i]->gstep > 0.0f ? 1.0f / (vs[i]->glide_s * s->sr) : 0.0f;
            vs[i]->gramp = ramp;
            vs[i]->gart = art;
        }
    } else if (slot == 3 && v < ACID_TUNINGS) {
        s->pitch_raw[2] = (uint8_t)v;
        if (s->drone) {
            acid_router_drone_retune(s);
        }
    } else if (slot == 4 || slot == 5) {
        s->pitch_raw[slot - 1] = (uint8_t)v;
        float g = v >= 127 ? 1.0f : (float)v * (1.0f / 127.0f);
        s->voice[slot - 4].ggate = g;
        s->voice[ACID_SLOTS + slot - 4].ggate = g;
    }
}

// Энкодер slot (с 1) на странице page, как будто BSP стоит на ней.
static void apply_page(acid_synth_t *s, int page, int slot, int v)
{
    if (page == ACID_PAGE_PITCH && slot > 0 && slot <= ACID_PITCH_KNOBS) {
        page_pitch(s, slot, v);
        return;
    }
    if (page == ACID_PAGE_REVERB && slot > 0 && slot <= ACID_REVERB_KNOBS) {
        page_reverb(s, slot, v);
        return;
    }
    if (page == ACID_PAGE_PETRI) {
        page_petri(s, slot, v); // своя проверка списков: фриз смотрит на прежнее значение
        return;
    }
    if (page <= PAGE_DRUMS2 || page == PAGE_FX || page == ACID_PAGE_BUS) {
        if (raw_ok(page, slot, v)) {
            s->raw[page][slot] = (uint8_t)v;
        }
    }
    if (page == 0) {
        page_mix(s, slot, v);
    } else if (page == 1) {
        page_drums(s, slot, v);
    } else if (page == PAGE_DRUMS2) {
        page_drums2(s, slot, v);
    } else if (page >= PAGE_TOMS && page <= PAGE_COW) {
        acid_perc_set(&s->perc, page - PAGE_TOMS, slot - 1, v); // энкодер 2 - первая ручка
    } else if (page == PAGE_FX) {
        if (raw_ok(page, slot, v)) {
            page_fx(s, slot, v);
        }
    } else if (page == ACID_PAGE_BUS) {
        if (raw_ok(page, slot, v)) {
            page_bus(s, slot, v);
        }
    } else if (page == PAGE_TONAL) {
        acid_tonal_set(&s->tonal, slot, v);
        if (s->drone) {
            acid_router_drone_retune(s);
        }
        s->save = 1; // квадрат - часть композиции, переживает перезагрузку
    } else if (page == PAGE_SYNTH1 || page == PAGE_SYNTH1 + 1) {
        page_synth(s, &s->voice[page - PAGE_SYNTH1], slot, v);
        if (s->drone) {
            acid_router_drone_retune(s);
        }
    } else if (page >= ACID_PAGE_LAYER1 && page < ACID_PAGE_LAYER1 + ACID_SLOTS) {
        page_synth(s, &s->voice[ACID_SLOTS + page - ACID_PAGE_LAYER1], slot, v);
        if (s->drone) {
            acid_router_drone_retune(s);
        }
    } else if (page == ACID_PAGE_GRIDS) {
        if (acid_drummer_set(&s->drummer, slot, v)) {
            s->raw[page][slot] = (uint8_t)v;
        }
        if (!s->drummer.knob[DRM_ON]) {
            s->grids_step = -1;
        }
    }
}

// Шаг автобарабанов: ноты барабанщика в ударку, как пэды BSP.
static void grids_play(acid_synth_t *s, int step, uint32_t bar)
{
    acid_hit_t hit[ACID_DRUMMER_MAX];
    int n = acid_drummer_step(&s->drummer, step, bar, hit);
    for (int i = 0; i < n; i++) {
        drum_on(s, hit[i].note, hit[i].vel);
    }
    s->grids_hits += (uint32_t)n;
    s->grids_step = s->drummer.knob[DRM_ON] ? (int)(bar & 1) * ACID_BEAT_STEPS + step : -1;
    int src = s->drummer.knob[DRM_SRC];
    if (s->grids_step >= 0 && s->drummer.user && src >= PL_GRIDS_SRC_USER && src < PL_GRIDS_SRCS) {
        const pl_grids_pat_t *pat = &s->drummer.user[src - PL_GRIDS_SRC_USER];
        if (pat->len) {
            int steps = pat->grid ? 12 : 16;
            int at = (int)((bar * (uint32_t)steps + step) % pat->len);
            s->grids_step = pat->grid ? at / 12 * 16 + at % 12 : at;
        }
    }
}

// Индекс слота синта или слоя (0..3) по странице, -1 - не синт и не слой.
static int synth_page_idx(int page)
{
    if (page == PAGE_SYNTH1 || page == PAGE_SYNTH1 + 1) {
        return page - PAGE_SYNTH1;
    }
    if (page >= ACID_PAGE_LAYER1 && page < ACID_PAGE_LAYER1 + ACID_SLOTS) {
        return ACID_SLOTS + page - ACID_PAGE_LAYER1;
    }
    return -1;
}

// Парная ручка зеркала шин: MIX (громкость/панорама V1/V2) и FX (посыл дилэя V1/V2) правят те же поля
// voice[0..1].bus, что BUS 1..6. Возвращает энкодер на парной странице (пишет её в *page), -1 - пары нет.
int acid_synth_bus_pair(int page, int enc, int *mirror_page)
{
    int mp = -1, me = -1;
    if (page == 0) {
        if (enc == 3 || enc == 4) {
            mp = ACID_PAGE_BUS;
            me = enc == 3 ? 1 : 4;
        } else if (enc == 13 || enc == 14) {
            mp = ACID_PAGE_BUS;
            me = enc == 13 ? 2 : 5;
        }
    } else if (page == PAGE_FX && (enc == 3 || enc == 4)) {
        mp = ACID_PAGE_BUS;
        me = enc == 3 ? 3 : 6;
    } else if (page == ACID_PAGE_BUS && enc >= 1 && enc <= 6) {
        int k = (enc - 1) / 3, field = (enc - 1) % 3;
        mp = field == 2 ? PAGE_FX : 0;
        me = field == 0 ? 3 + k : field == 1 ? 13 + k : 3 + k;
    }
    if (mp >= 0 && mirror_page) {
        *mirror_page = mp;
    }
    return me;
}

// Правка пользователя сводит парные ячейки raw, чтобы панель, экспорт и импорт видели одно значение.
// Оверлей модулятора сюда не ходит: его временное значение не портит сохранённую пару.
static void sync_bus_raw(acid_synth_t *s, int page, int slot, int v)
{
    int mp;
    int me = acid_synth_bus_pair(page, slot, &mp);
    if (me >= 0) {
        s->raw[mp][me] = (uint8_t)v;
    }
}

// Ручка от пользователя (BSP, панель, сцена, демо): поменялось действующее значение - память пора записать.
static void user_knob(acid_synth_t *s, int page, int slot, int v)
{
    int synth = synth_page_idx(page);
    if (synth >= 0 && synth < ACID_SEQ_SYNTHS && (s->lock_mask[synth] & (1u << slot))) {
        if (s->lock_base[synth][slot] != v) s->save = 1;
        s->lock_base[synth][slot] = (uint8_t)v;
        acid_synth_poly_sync_all(s);
        return;
    }
    if (page < ACID_PAGES && s->mod_base[page][slot] != KNOB_NONE) {
        int idx = synth_page_idx(page);
        if (idx >= 0) {
            s->mod_unset[idx] &= (uint16_t)~(1u << slot);
        }
        if (s->mod_base[page][slot] != v) {
            s->mod_base[page][slot] = (uint8_t)v;
            s->save = 1;
        }
        sync_bus_raw(s, page, slot, v);
        acid_synth_poly_sync_all(s);
        return;
    }
    int was = acid_synth_knob(s, page, slot);
    apply_page(s, page, slot, v);
    sync_bus_raw(s, page, slot, v);
    if (acid_synth_knob(s, page, slot) != was) {
        s->save = 1;
        update_auto_eco(s);
    }
    acid_synth_poly_sync_all(s);
}

static void control_change(acid_synth_t *s, int num, int v)
{
    int slot = -1;
    for (int i = 0; i < 16; i++) {
        if (acid_bsp_enc_cc[i] == num) {
            slot = i;
        }
    }
    if (slot == 0) {
        int p = acid_page_from_bsp(v);
        if (p >= 0 && p < ACID_PAGES) {
            s->page = p; // значение на экране BSP - номер страницы, остальное (и свои страницы) не наше
        }
    } else if (slot > 0) {
        user_knob(s, s->page, slot, v);
    }
}

void acid_synth_petri(acid_synth_t *s, const acid_petri_frame_t *f)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        if (s->voice[k].pet) {
            acid_petri_post(s->voice[k].pet, f);
        }
    }
}

void acid_synth_set_knob(acid_synth_t *s, int page, int enc, int v)
{
    if (pl_is_shape(page)) {
        if (!pl_shape_ok(enc, v)) return;
        int k = page - PL_SHAPE1;
        int leader = poly_leader_of(s, k);
        if (leader >= 0) k = leader;
        acid_voice_t *sl = &s->voice[k];
        int alias = pl_shape_alias(sl->sel_type, enc);
        if (alias) {
            acid_synth_set_knob(s, voice_page_of(k), alias, v);
        } else if (sl->shape.raw[enc] != v) {
            sl->shape.raw[enc] = (uint8_t)v;
            sl->shape.fine = (sl->shape.raw[SH_FINE] - 64) * (1.0f / 1200);
            sl->ctrl_left = 0;
            s->save = 1;
            acid_synth_poly_sync(s, k);
            if (enc <= SH_FINE) acid_router_retune(s, k);
        }
        return;
    }
    int page_ok = (page >= 0 && page < ACID_PAGES) || page == ACID_PAGE_REVERB || page == ACID_PAGE_PITCH;
    int enc_ok = page == ACID_PAGE_REVERB  ? enc > 0 && enc <= ACID_REVERB_KNOBS
                 : page == ACID_PAGE_PITCH ? enc > 0 && enc <= ACID_PITCH_KNOBS
                                           : enc > 0 && enc < ACID_KNOBS;
    if (page_ok && enc_ok && v >= 0 && v <= 127) {
        user_knob(s, page, enc, v);
    }
}

static int raw_knob(const acid_synth_t *s, int page, int enc)
{
    if (page == ACID_PAGE_REVERB) {
        return enc > 0 && enc <= ACID_REVERB_KNOBS ? s->rv_raw[enc - 1] : 0;
    }
    if (page == ACID_PAGE_PITCH) {
        return enc > 0 && enc <= ACID_PITCH_KNOBS ? s->pitch_raw[enc - 1] : 0;
    }
    if (page < 0 || page >= ACID_PAGES || enc < 0 || enc >= ACID_KNOBS) {
        return 0;
    }
    if (page >= PAGE_TOMS && page <= PAGE_COW) {
        return enc > 0 ? s->perc.inst[page - PAGE_TOMS].knob[enc - 1] : 0;
    }
    if (page == PAGE_TONAL) {
        return s->tonal.knob[enc] != KNOB_NONE ? s->tonal.knob[enc] : RAW_DEFAULT[PAGE_TONAL][enc];
    }
    int layer = page >= ACID_PAGE_LAYER1 && page < ACID_PAGE_LAYER1 + ACID_SLOTS;
    if (page == PAGE_SYNTH1 || page == PAGE_SYNTH1 + 1 || layer) {
        const acid_voice_t *sl = layer ? &s->voice[ACID_SLOTS + page - ACID_PAGE_LAYER1] : &s->voice[page - PAGE_SYNTH1];
        if (enc == TYPE_ENC) {
            return sl->sel_type;
        }
        if (sl->sel_type == ACID_TYPE_OFF) {
            return 0;
        }
        uint8_t k = sl->knob[sl->sel_type][enc];
        const uint8_t *def = sl->sel_type == 0                                                     ? RAW_303
                             : sl->sel_type == ACID_TYPE_PETRI                               ? RAW_PETRI
                             : sl->sel_type == ACID_TYPE_DRAW                                ? RAW_DRAW
                             : (sl->sel_type == ACID_TYPE_POLY_VA || sl->sel_type == ACID_TYPE_POLY_EP) ? RAW_POLY
                                                                                              : RAW_PLAITS;
        return k != KNOB_NONE ? k : def[enc];
    }
    return s->raw[page][enc];
}

int acid_synth_knob(const acid_synth_t *s, int page, int enc)
{
    if (pl_is_shape(page) && enc > 0 && enc < ACID_KNOBS) {
        int k = page - PL_SHAPE1;
        int leader = poly_leader_of(s, k);
        if (leader >= 0) k = leader;
        const acid_voice_t *sl = &s->voice[k];
        int alias = pl_shape_alias(sl->sel_type, enc);
        return alias ? acid_synth_user_knob(s, voice_page_of(k), alias) : sl->shape.raw[enc];
    }
    if (page == ACID_PAGE_REVERB || page == ACID_PAGE_PITCH) {
        return raw_knob(s, page, enc);
    }
    if (page < 0 || page >= ACID_PAGES || enc < 0 || enc >= ACID_KNOBS) {
        return 0;
    }
    if (s->mod_base[page][enc] != KNOB_NONE) {
        return s->mod_base[page][enc];
    }
    return raw_knob(s, page, enc);
}

int acid_synth_user_knob(const acid_synth_t *s, int page, int enc)
{
    int synth = synth_page_idx(page);
    if (synth >= 0 && synth < ACID_SEQ_SYNTHS && enc >= 2 && enc < ACID_KNOBS &&
        s->lock_base[synth][enc] != KNOB_NONE) {
        return s->lock_base[synth][enc];
    }
    return acid_synth_knob(s, page, enc);
}

unsigned acid_synth_take_trig(acid_synth_t *s)
{
    unsigned r = s->trig;
    s->trig = 0;
    return r;
}

uint32_t acid_synth_clock_pos(const acid_synth_t *s)
{
    const acid_beat_t *b = &s->beat;
    return (b->bar * ACID_BEAT_STEPS + (uint32_t)b->step) * ACID_BEAT_TICKS + (uint32_t)(b->tick > 0 ? b->tick - 1 : 0);
}

int acid_synth_knob_smooth(const acid_synth_t *s, int page, int enc)
{
    if (!acid_mod_page_ok(page, enc)) {
        return 0;
    }
    switch (page) {
    case 0: return enc <= 14;
    case 1: return 1;
    case PAGE_DRUMS2: return enc <= 10;
    case PAGE_TOMS: return enc >= 2;
    case PAGE_TOMS + 1:
    case PAGE_COW: return enc >= 2 && enc <= 13;
    case PAGE_FX: return enc != 6 && enc != 9 && enc != 10 && (enc < 12 || enc > 14);
    case ACID_PAGE_GRIDS: return (enc >= 2 && enc <= 7) || enc == DRM_ROLL;
    case ACID_PAGE_BUS: return enc >= 1 && enc <= 13;
    default: {
        int idx = synth_page_idx(page);
        if (idx < 0) {
            return 0;
        }
        const acid_voice_t *sl = &s->voice[idx];
        int t = sl->sel_type;
        if (t == ACID_TYPE_OFF || enc == TYPE_ENC) {
            return 0;
        }
        if (t == 0) {
            return (enc >= 2 && enc <= 6) || enc == 8 || enc >= DRIVE_ENC;
        }
        if (t == ACID_TYPE_PETRI) {
            return enc != PETRI_MODE_ENC && enc != PETRI_SHAPE_ENC;
        }
        return enc != 8;
    }
    }
}

int acid_synth_mod_apply(acid_synth_t *s, int page, int enc, int eff)
{
    if (!acid_synth_knob_smooth(s, page, enc)) {
        return 0;
    }
    eff = eff < 0 ? 0 : eff > 127 ? 127 : eff;
    if (s->mod_base[page][enc] == KNOB_NONE) {
        s->mod_base[page][enc] = (uint8_t)raw_knob(s, page, enc);
        s->mod_mask[page] |= (uint16_t)(1u << enc);
        int idx = synth_page_idx(page);
        if (idx >= 0) {
            const acid_voice_t *sl = &s->voice[idx];
            if (sl->sel_type < ACID_TYPES && sl->knob[sl->sel_type][enc] == KNOB_NONE) {
                s->mod_unset[idx] |= (uint16_t)(1u << enc);
            }
        }
    }
    if (raw_knob(s, page, enc) == eff) {
        return 0;
    }
    apply_page(s, page, enc, eff);
    acid_synth_poly_sync_all(s);
    return 1;
}

void acid_synth_mod_release(acid_synth_t *s, int page, int enc)
{
    if (page < 0 || page >= ACID_PAGES || enc <= 0 || enc >= ACID_KNOBS || s->mod_base[page][enc] == KNOB_NONE) {
        return;
    }
    int base = s->mod_base[page][enc];
    s->mod_base[page][enc] = KNOB_NONE;
    s->mod_mask[page] &= (uint16_t)~(1u << enc);
    apply_page(s, page, enc, base);
    acid_synth_poly_sync_all(s);
    int idx = synth_page_idx(page);
    if (idx >= 0 && (s->mod_unset[idx] & (1u << enc))) {
        s->mod_unset[idx] &= (uint16_t)~(1u << enc);
        acid_voice_t *sl = &s->voice[idx];
        if (sl->sel_type < ACID_TYPES) {
            sl->knob[sl->sel_type][enc] = KNOB_NONE;
        }
    }
}

void acid_synth_mod_clear(acid_synth_t *s)
{
    for (int p = 0; p < ACID_PAGES; p++) {
        uint16_t m = s->mod_mask[p];
        for (int e = 1; m && e < ACID_KNOBS; e++) {
            if (m & (1u << e)) {
                acid_synth_mod_release(s, p, e);
            }
        }
    }
}

// Общие ручки перегруза пересчитываются один раз после всего пакета, включая восстановление.
static void seq_lock_apply(acid_synth_t *s, acid_voice_t *sl, int page, int enc, int val, int *dirty)
{
    if (enc >= DRIVE_ENC && enc <= DRIVE_ENC + 2 && sl->sel_type < ACID_TYPES) {
        sl->knob[sl->sel_type][enc] = (uint8_t)val;
        if (sl->sel_type == sl->type) {
            if (enc == DRIVE_ENC) sl->drv.drive = val;
            else if (enc == DRIVE_ENC + 1) sl->drv.tone = val;
            else sl->drv.howl = val;
            *dirty = 1;
        }
    } else {
        apply_page(s, page, enc, val);
    }
}

void acid_synth_seq_locks(acid_synth_t *s, int synth, const acid_seq_lock_t *locks, int n, uint16_t restore_mask)
{
    if (synth < 0 || synth >= ACID_SEQ_SYNTHS) {
        return;
    }
    int page = (synth < 2) ? (PAGE_SYNTH1 + synth) : (ACID_PAGE_LAYER1 + (synth - 2));
    acid_voice_t *sl = &s->voice[synth];

    int drive_dirty = 0;
    int knob_changed = 0;
    for (int enc = 2; enc < ACID_KNOBS; enc++) {
        if (restore_mask & (1u << enc)) {
            if (s->lock_base[synth][enc] != KNOB_NONE) {
                uint8_t base = s->lock_base[synth][enc];
                s->lock_base[synth][enc] = KNOB_NONE;
                s->lock_mask[synth] &= ~(1u << enc);
                if (s->mod_base[page][enc] != KNOB_NONE) {
                    s->mod_base[page][enc] = base;
                    seq_lock_apply(s, sl, page, enc, base, &drive_dirty);
                    knob_changed = 1;
                } else {
                    seq_lock_apply(s, sl, page, enc, base, &drive_dirty);
                    knob_changed = 1;
                }
            }
        }
    }

    for (int i = 0; i < n; i++) {
        int enc = locks[i].enc;
        int val = locks[i].val;
        if (enc < 2 || enc >= ACID_KNOBS || enc == TYPE_ENC) {
            continue;
        }
        if (!acid_synth_knob_smooth(s, page, enc)) {
            continue;
        }
        if (s->lock_base[synth][enc] == KNOB_NONE) {
            s->lock_base[synth][enc] = (uint8_t)(s->mod_base[page][enc] != KNOB_NONE ? s->mod_base[page][enc] : raw_knob(s, page, enc));
        }
        s->lock_mask[synth] |= (1u << enc);
        if (s->mod_base[page][enc] != KNOB_NONE) {
            s->mod_base[page][enc] = (uint8_t)val;
        }
        seq_lock_apply(s, sl, page, enc, val, &drive_dirty);
        knob_changed = 1;
    }

    if (drive_dirty) {
        acid_drive_set(&sl->drv, sl->drv.drive, sl->drv.tone, sl->drv.howl);
        update_auto_eco(s);
    }
    if (knob_changed) {
        sl->ctrl_left = 0;
    }
    acid_synth_poly_sync(s, synth);
}

void acid_synth_set_drone(acid_synth_t *s, int on)
{
    acid_router_set_drone(s, on);
}

// Отпускание без окна дребезга: у секвенсера коротких случайных нот нет, а удары ретриггера короче окна.
static void exact_off(acid_synth_t *s, acid_voice_t *v, int note)
{
    if (v->pend_note == note) {
        v->pend_note = -1;
    }
    acid_voice_note_release(s, v, note);
}

static void seq_rtg_gate(acid_synth_t *s, acid_voice_t *v, int rtg_ticks)
{
    if (rtg_ticks > 0 && v->ggate < 1.0f) {
        float scale = v->half ? 0.5f : 1.0f;
        v->rtg_gate_left = (int)((float)rtg_ticks * (acid_clock_spb(&s->clock) * (1.0f / 24.0f)) * scale * v->ggate + 0.5f);
    } else {
        v->rtg_gate_left = -1;
    }
}

static void seq_slide_to(acid_synth_t *s, acid_voice_t *v, int slide_note, int slide_ticks)
{
    if (slide_ticks <= 0) {
        return;
    }
    float target = acid_voice_note_log2(s, v, acid_voice_slot_note(s, v, slide_note));
    float diff = target - v->pitch_log2;
    if (fabsf(diff) < 1e-6f) {
        return;
    }
    float dur = (float)slide_ticks * (1.0f / 24.0f) * acid_clock_spb(&s->clock);
    if (dur < 1.0f) {
        dur = 1.0f;
    }
    v->target_log2 = target;
    v->gphase = 0.0f;
    v->gliding = 1;
    if (v->gstep > 0.0f) {
        float steps = ceilf(fabsf(diff) / v->gstep);
        v->seq_step_inc = steps / dur;
        v->seq_inc = 0.0f;
    } else {
        v->seq_inc = diff / dur;
        v->seq_step_inc = 0.0f;
    }
}

static int seq_duo_active(const acid_synth_t *s, int idx)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        if (k != idx && s->route[k].mode == ACID_ROUTE_DUO && s->route[k].target == idx) {
            return 1;
        }
    }
    return 0;
}

static acid_voice_t *seq_duo_last(acid_synth_t *s, int idx)
{
    int v = s->duo_last_voice[idx];
    return v >= 0 && v < ACID_VOICES ? &s->voice[v] : NULL;
}

// Пройти голос и его ведомых LAYER/POLY (когда DUO не задействован).
static void seq_each_follower(acid_synth_t *s, int idx, int include_owner, void (*fn)(acid_synth_t *, acid_voice_t *, void *),
                              void *ctx)
{
    if (include_owner) {
        fn(s, &s->voice[idx], ctx);
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (k == idx || s->route[k].target != idx) {
            continue;
        }
        int m = s->route[k].mode;
        if (m == ACID_ROUTE_LAYER || m == ACID_ROUTE_POLY) {
            fn(s, &s->voice[k], ctx);
        }
    }
}

typedef struct {
    int rtg_ticks, slide_note, slide_ticks, off_note;
    int is_off;
} seq_note_ctx_t;

static void seq_apply_note(acid_synth_t *s, acid_voice_t *v, void *p)
{
    seq_note_ctx_t *c = p;
    if (c->is_off) {
        exact_off(s, v, c->off_note);
        v->rtg_gate_left = -1;
        return;
    }
    if (c->rtg_ticks >= 0 || c->slide_ticks > 0) {
        seq_rtg_gate(s, v, c->rtg_ticks);
        if (c->slide_ticks > 0) {
            seq_slide_to(s, v, c->slide_note, c->slide_ticks);
        }
    }
}

static void seq_slide_apply(acid_synth_t *s, acid_voice_t *v, void *p)
{
    seq_note_ctx_t *c = p;
    seq_slide_to(s, v, c->slide_note, c->slide_ticks);
}

static void seq_apply_mask(acid_synth_t *s, int mask, void (*fn)(acid_synth_t *, acid_voice_t *, void *), void *ctx)
{
    for (int k = 0; k < ACID_VOICES; k++) {
        if (mask & (1 << k)) {
            fn(s, &s->voice[k], ctx);
        }
    }
}

static void seq_notes(acid_synth_t *s, const acid_seq_ev_t *ev, int n)
{
    for (int i = 0; i < n; i++) {
        int synth = ev[i].synth;
        if (synth < 0 || synth >= ACID_SEQ_SYNTHS) {
            continue;
        }
        int note = ev[i].note;
        if (!ev[i].on && acid_router_bsp_held(s, synth, note)) {
            continue; // ту же ноту держит BSP: отпустит он
        }
        if (s->route[synth].mode != ACID_ROUTE_OWN) {
            continue; // не OWN: своя дорожка молчит, ноты приходят от лидера
        }
        int duo = seq_duo_active(s, synth);
        int poly = acid_router_poly_active(s, synth) || s->chord != 0;
        seq_note_ctx_t ctx = {.rtg_ticks = ev[i].rtg_ticks, .slide_note = ev[i].slide_note,
                              .slide_ticks = ev[i].slide_ticks, .off_note = note, .is_off = 0};
        if (ev[i].on == 2) {
            if (duo) {
                acid_voice_t *v = seq_duo_last(s, synth);
                if (v) {
                    seq_slide_to(s, v, ev[i].slide_note, ev[i].slide_ticks);
                }
            } else if (poly) {
                int mask = s->last_note_mask;
                for (int k = 0; k < ACID_VOICES; k++) {
                    if (mask & (1 << k)) {
                        seq_slide_to(s, &s->voice[k], ev[i].slide_note, ev[i].slide_ticks);
                    }
                }
            } else {
                seq_each_follower(s, synth, 1, seq_slide_apply, &ctx);
            }
            continue;
        }
        if (ev[i].on || s->drone) {
            if (poly && !duo) {
                int mask = acid_router_note_mask(s, synth, ev[i].on, note, ev[i].vel);
                if (ev[i].on) {
                    seq_apply_mask(s, mask, seq_apply_note, &ctx);
                }
            } else {
                acid_router_note(s, synth, ev[i].on, note, ev[i].vel);
                if (ev[i].on) {
                    if (duo) {
                        acid_voice_t *v = seq_duo_last(s, synth);
                        if (v) {
                            seq_rtg_gate(s, v, ev[i].rtg_ticks);
                            if (ev[i].slide_ticks > 0) {
                                seq_slide_to(s, v, ev[i].slide_note, ev[i].slide_ticks);
                            }
                        }
                    } else {
                        seq_each_follower(s, synth, 1, seq_apply_note, &ctx);
                    }
                }
            }
        } else if (poly && !duo) {
            int mask = acid_router_note_mask_ex(s, synth, 0, note, 0, 1);
            for (int k = 0; k < ACID_VOICES; k++) {
                if (mask & (1 << k)) {
                    s->voice[k].rtg_gate_left = -1;
                }
            }
        } else {
            ctx.is_off = 1;
            // Отпускаем владельца и всех ведомых, которым эта нота уходила (LAYER/DUO/POLY).
            seq_each_follower(s, synth, 1, seq_apply_note, &ctx);
            for (int k = 0; k < ACID_VOICES; k++) {
                if (k != synth && s->route[k].mode == ACID_ROUTE_DUO && s->route[k].target == synth) {
                    seq_apply_note(s, &s->voice[k], &ctx);
                }
            }
        }
    }
}

void acid_synth_use_grids(acid_synth_t *s, const pl_grids_pat_t *user)
{
    acid_drummer_use_user(&s->drummer, user);
}

void acid_synth_use_seq(acid_synth_t *s, acid_seq_t *q)
{
    if (s->seq) {
        for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
            uint16_t r = acid_seq_stop_locks(s->seq, k);
            if (r) {
                acid_synth_seq_locks(s, k, NULL, 0, r);
            }
            if (s->seq->t[k].sounding >= 0) {
                acid_seq_ev_t off = {.synth = (uint8_t)k, .on = 0, .note = (uint8_t)s->seq->t[k].sounding};
                seq_notes(s, &off, 1);
                s->seq->t[k].sounding = -1;
            }
            s->seq->t[k].rtg = 0;
        }
    }
    s->seq = q;
    if (q) {
        for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
            acid_seq_stop_locks(q, k);
            q->t[k].sounding = -1;
            q->t[k].rtg = 0;
        }
        acid_seq_rewind(q);
    }
}

void acid_synth_seq_run(acid_synth_t *s, int synth, int on)
{
    if (!s->seq) {
        return;
    }
    if (!on) {
        uint16_t r = acid_seq_stop_locks(s->seq, synth);
        if (r) {
            acid_synth_seq_locks(s, synth, NULL, 0, r);
        }
    }
    acid_seq_ev_t ev[2];
    seq_notes(s, ev, acid_seq_run(s->seq, synth, on, !s->beat.stopped, ev));
}

void acid_synth_use_dseq(acid_synth_t *s, acid_dseq_t *dq)
{
    s->dseq = dq;
    if (dq) {
        acid_dseq_rewind(dq);
    }
}

void acid_synth_dseq_run(acid_synth_t *s, int on)
{
    if (s->dseq) {
        acid_dseq_run(s->dseq, on, !s->beat.stopped);
    }
}

void acid_synth_midi(acid_synth_t *s, const acid_midi_event_t *ev)
{
    switch (ev->type) {
    case ACID_MIDI_NOTE_ON: {
        int synth = acid_router_midi_channel(ev->ch);
        if (synth >= 0) {
            acid_router_midi_on(s, synth, ev->d1, ev->d2);
        } else if (ev->ch == DRUM_CH) {
            drum_on(s, ev->d1, ev->d2);
        }
        break;
    }
    case ACID_MIDI_NOTE_OFF: {
        int synth = acid_router_midi_channel(ev->ch);
        if (synth >= 0) {
            acid_router_midi_off(s, synth, ev->d1);
        }
        break;
    }

    case ACID_MIDI_CC:
        control_change(s, ev->d1, ev->d2);
        break;
    case ACID_MIDI_KNOB:
        acid_synth_set_knob(s, ev->ch, ev->d1, ev->d2);
        break;
    case ACID_MIDI_CLOCK: {
        float spb = acid_clock_spb(&s->clock);
        acid_clock_tick(&s->clock, s->clock_now);
        if (acid_clock_spb(&s->clock) != spb) {
            acid_delay_set_spb(&s->delay, acid_clock_spb(&s->clock));
            acid_stutter_set_spb(&s->stutter, acid_clock_spb(&s->clock));
        }
        if (acid_tonal_tick(&s->tonal)) {
            acid_router_tonal_boundary(s);
        }
        int beat_step = -1;
        if (acid_beat_tick(&s->beat)) {
            beat_step = s->beat.step;
            s->grids_swing = s->drummer.knob[DRM_SWING];
            s->trig |= ACID_TRIG_STEP;
            if ((beat_step & 3) == 0) {
                s->trig |= ACID_TRIG_BEAT;
            }
            if (beat_step == 0) {
                s->trig |= ACID_TRIG_BAR | ((s->beat.bar & 3) == 0 ? ACID_TRIG_BAR4 : 0);
            }
        }
        uint32_t grid_bar = s->beat.bar;
        int grid_step = acid_beat_grid_due_speed(&s->beat, acid_drummer_grid(&s->drummer),
                                                 s->grids_swing, s->drummer.knob[DRM_SPEED], &grid_bar);
        if (grid_step >= 0) {
            grids_play(s, grid_step, grid_bar);
        } else if (!s->beat.stopped) {
            acid_hit_t hit[ACID_DRUMMER_ROLLS]; // между шагами - повторы дроби
            int n = acid_drummer_tick(&s->drummer, hit);
            for (int i = 0; i < n; i++) {
                drum_on(s, hit[i].note, hit[i].vel);
            }
            s->grids_hits += (uint32_t)n;
        }
        if (s->seq) {
            acid_seq_ev_t sev[8];
            int nsev = acid_seq_clock(s->seq, beat_step, &s->tonal, sev);
            for (int k = 0; k < ACID_SEQ_SYNTHS; k++) {
                acid_seq_lock_t locks[ACID_SEQ_LOCKS_PER_STEP];
                uint16_t restore = 0;
                int nl = acid_seq_take_locks(s->seq, k, locks, &restore);
                if (nl > 0 || restore) {
                    acid_synth_seq_locks(s, k, locks, nl, restore);
                }
            }
            seq_notes(s, sev, nsev);
        }
        if (s->dseq) {
            acid_hit_t dhit[16];
            int ndhit = acid_dseq_clock(s->dseq, beat_step, dhit);
            for (int i = 0; i < ndhit; i++) {
                drum_on(s, dhit[i].note, dhit[i].vel);
            }
        }
        break;
    }
    case ACID_MIDI_START:
        acid_tonal_start(&s->tonal);
        if (s->drone) {
            acid_router_drone_retune(s);
        }
        acid_beat_start(&s->beat);
        acid_drummer_reset(&s->drummer);
        if (s->seq) {
            acid_seq_rewind(s->seq);
        }
        if (s->dseq) {
            acid_dseq_rewind(s->dseq);
        }
        break;
    case ACID_MIDI_CONTINUE:
        acid_beat_continue(&s->beat);
        break;
    case ACID_MIDI_STOP:
        if (!s->drone) {
            acid_synth_notes_off(s); // защита от залипших нот
        }
        acid_beat_stop(&s->beat);
        acid_drummer_reset(&s->drummer);
        s->grids_step = -1;
        for (int k = 0; s->seq && k < ACID_SEQ_SYNTHS; k++) {
            uint16_t r = acid_seq_stop_locks(s->seq, k);
            if (r) {
                acid_synth_seq_locks(s, k, NULL, 0, r);
            }
            acid_synth_seq_run(s, k, 0);
        }
        if (s->dseq) {
            acid_dseq_run(s->dseq, 0, 0);
        }
        break;

    default:
        break;
    }
}

void acid_synth_render_voice(acid_synth_t *s, int k, float *out, size_t n)
{
    if (k < 0 || k >= ACID_VOICES) {
        memset(out, 0, n * sizeof *out);
        return;
    }
    acid_voice_t *v = &s->voice[k];
    if (n && n <= MIX_CHUNK && !v->half && !s->auto_half[k] &&
        (k < ACID_SLOTS || (s->tight < 2 && s->layer_duck[k - ACID_SLOTS] == 1.0f))) {
        if (k >= ACID_SLOTS && !acid_voice_layer_on(v)) {
            memset(out, 0, n * sizeof *out);
            return;
        }
        acid_voice_run(s, v, out, (int)n);
        v->hlast = out[n - 1];
        return;
    }
    memset(out, 0, n * sizeof *out);
    acid_voice_voice_mix(s, k, out, n);
}

void acid_synth_render_slot(acid_synth_t *s, int k, float *out, size_t n)
{
    acid_synth_render_voice(s, k, out, n);
}

void acid_synth_render_layer(acid_synth_t *s, int k, float *out, size_t n)
{
    acid_synth_render_voice(s, ACID_SLOTS + k, out, n);
}

void acid_synth_render_side(acid_synth_t *s, acid_synth_side_t *side, size_t n)
{
    // Тарелки и перкуссия кусками: голос за голосом быстрее.
    ACID_PROF_T(t);
    acid_cym_render(&s->cym, side->cyl, side->cyr, (int)n);
    ACID_PROF_ADD(ACID_PROF_CYM, t);
    if (s->lid_mute & 0x100) {
        memset(side->cyl, 0, n * sizeof(float));
        memset(side->cyr, 0, n * sizeof(float));
    }
    s->perc.muted = s->lid_mute >> 9;
    acid_perc_render(&s->perc, side->pcl, side->pcr, (int)n);
    ACID_PROF_ADD(ACID_PROF_PERC, t);
}

void acid_synth_render_src(acid_synth_t *s, acid_synth_src_t *src, size_t n)
{
    ACID_PROF_T(t);
    acid_synth_render_voice(s, 0, src->y, n);
    ACID_PROF_ADD(ACID_PROF_SYNTH1, t);
}

void acid_synth_render_drums(acid_synth_t *s, acid_synth_src_t *src, size_t n)
{
    ACID_PROF_T(t);
    acid_kick_run(&s->kick, s->kick_gain * s->kick_vel, src->kick, (int)n); // голос за голосом, не сэмпл за сэмплом
    acid_hat_run(&s->hat, s->hat_gain * s->hat_vel, src->hat, (int)n);
    acid_clap_run(&s->clap, s->clap_gain * s->clap_vel, src->clap, (int)n);
    acid_snare_run(&s->snare, s->snare_gain * s->snare_vel, src->snare, (int)n);
    if (s->lid_mute & 0xf0) {
        if (s->lid_mute & 0x10) memset(src->kick, 0, n * sizeof(float));
        if (s->lid_mute & 0x20) memset(src->snare, 0, n * sizeof(float));
        if (s->lid_mute & 0x40) memset(src->clap, 0, n * sizeof(float));
        if (s->lid_mute & 0x80) memset(src->hat, 0, n * sizeof(float));
    }
    ACID_PROF_ADD(ACID_PROF_DRUMS, t);
}

void acid_synth_render_reverb(acid_synth_t *s, const float *send, float *wl, float *wr, size_t n)
{
    if (s->rv_wet == 0.0f || s->rv_duck == 0.0f) {
        memset(wl, 0, n * sizeof *wl);
        memset(wr, 0, n * sizeof *wr);
        return;
    }
    if (!acid_reverb_run(&s->reverb, send, wl, wr, (int)n)) {
        memset(wl, 0, n * sizeof *wl);
        memset(wr, 0, n * sizeof *wr);
    }
}

// Конец линейной рампы куска: экспоненциальное сглаживание за n сэмплов, сведённое к прямой
// от старого значения к новому (один расчёт на кусок, а не ветки сглаживания на каждый сэмпл).
static inline float mix_ramp_end(float cur, float target, float drop)
{
    if (cur == target) {
        return target;
    }
    float d = target - cur;
    if (fabsf(d) < 1e-5f) {
        return target;
    }
    float end = cur + d * drop;
    return fabsf(target - end) < 1e-5f ? target : end;
}

static float bus_gain(const acid_synth_t *s, int k)
{
    return s->lid_mute & (1u << k) ? 0.0f : s->voice[k].bus.gain;
}

static int mix_moving(const acid_synth_t *s)
{
    if (s->send_drums_s != s->send_drums || s->rv_send_drums_s != s->rv_send_drums) {
        return 1;
    }
    for (int k = 0; k < ACID_PANS; k++) {
        if (s->pan_l_s[k] != s->pan_l[k] || s->pan_r_s[k] != s->pan_r[k]) {
            return 1;
        }
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        const acid_voice_bus_t *b = &s->voice[k].bus;
        if (b->gain_s != bus_gain(s, k) || b->pan_l_s != b->pan_l || b->pan_r_s != b->pan_r || b->delay_s != b->delay_send ||
            b->reverb_s != b->reverb_send) {
            return 1;
        }
    }
    return 0;
}

static void ACID_MIX_IRAM mix_voices_impl(acid_synth_t *s, float *l, float *r, size_t n, const float *const vb[ACID_VOICES],
                            const acid_synth_src_t *src, const acid_synth_side_t *side, float *rv_send,
                            const float *rv_wl, const float *rv_wr)
{
    if (n == 0) {
        return;
    }
    ACID_PROF_T(t);
    s->clock_now += (uint32_t)n; // время клока идёт в неподвижном пути ядра 1, не в рендере V1
    uint32_t tp = ACID_PROF_NOW(); // отметка для разбивки fx
    (void)tp;
    // Стерео: у каждого из 4 голосов своя шина (громкость, панорама, посылы дилэя и реверба), бочка в центре.
    // Эффекты - проходами по куску: каждый зависит только от своего входа и состояния.
    int moving = mix_moving(s);
    float fac = 1.0f;
    if (moving) {
        float q = 1.0f - s->mix_coef;
        for (size_t i = 0; i < n; i++) {
            fac *= q;
        }
    }
    float drop = moving ? 1.0f - fac : 0.0f;
    float inv_n = acid_rcp((float)n);
    float g[ACID_VOICES], dg[ACID_VOICES], plv[ACID_VOICES], dplv[ACID_VOICES];
    float prv[ACID_VOICES], dprv[ACID_VOICES], dlv[ACID_VOICES], ddlv[ACID_VOICES];
    float rvv[ACID_VOICES], drvv[ACID_VOICES];
    float g_end[ACID_VOICES], pl_end[ACID_VOICES], pr_end[ACID_VOICES], dl_end[ACID_VOICES], rv_end[ACID_VOICES];
    for (int k = 0; k < ACID_VOICES; k++) {
        const acid_voice_bus_t *b = &s->voice[k].bus;
        g[k] = b->gain_s;
        g_end[k] = mix_ramp_end(b->gain_s, bus_gain(s, k), drop);
        dg[k] = (g_end[k] - g[k]) * inv_n;
        plv[k] = b->pan_l_s;
        pl_end[k] = mix_ramp_end(b->pan_l_s, b->pan_l, drop);
        dplv[k] = (pl_end[k] - plv[k]) * inv_n;
        prv[k] = b->pan_r_s;
        pr_end[k] = mix_ramp_end(b->pan_r_s, b->pan_r, drop);
        dprv[k] = (pr_end[k] - prv[k]) * inv_n;
        dlv[k] = b->delay_s;
        dl_end[k] = mix_ramp_end(b->delay_s, b->delay_send, drop);
        ddlv[k] = (dl_end[k] - dlv[k]) * inv_n;
        rvv[k] = b->reverb_s;
        rv_end[k] = mix_ramp_end(b->reverb_s, b->reverb_send, drop);
        drvv[k] = (rv_end[k] - rvv[k]) * inv_n;
    }
    float pl[ACID_PANS], dpl[ACID_PANS], pr[ACID_PANS], dpr[ACID_PANS];
    for (int k = 0; k < ACID_PANS; k++) {
        pl[k] = s->pan_l_s[k];
        float e = mix_ramp_end(s->pan_l_s[k], s->pan_l[k], drop);
        dpl[k] = (e - pl[k]) * inv_n;
        s->pan_l_s[k] = e;
        pr[k] = s->pan_r_s[k];
        e = mix_ramp_end(s->pan_r_s[k], s->pan_r[k], drop);
        dpr[k] = (e - pr[k]) * inv_n;
        s->pan_r_s[k] = e;
    }
    float sd = s->send_drums_s, dsd = 0.0f, sd_end = s->send_drums_s;
    float rsd = s->rv_send_drums_s, drsd = 0.0f, rsd_end = s->rv_send_drums_s;
    if (moving) {
        sd_end = mix_ramp_end(sd, s->send_drums, drop);
        dsd = (sd_end - sd) * inv_n;
        rsd_end = mix_ramp_end(rsd, s->rv_send_drums, drop);
        drsd = (rsd_end - rsd) * inv_n;
    }
    float send[MIX_CHUNK], pump[MIX_CHUNK];
    acid_pump_run(&s->pump, pump, (int)n);
    const float *v2p = vb[2], *v3p = vb[3];
    // Слитый цикл 4 шин: L, R, посыл дилэя и посыл реверба за один проход по куску.
    if (!moving) {
        const float g0 = g[0], g1 = g[1], g2 = g[2], g3 = g[3];
        const float pl0 = plv[0], pl1 = plv[1], pl2 = plv[2], pl3 = plv[3];
        const float pr0 = prv[0], pr1 = prv[1], pr2 = prv[2], pr3 = prv[3];
        const float dl0 = dlv[0], dl1 = dlv[1], dl2 = dlv[2], dl3 = dlv[3];
        const float rv0 = rvv[0], rv1 = rvv[1], rv2 = rvv[2], rv3 = rvv[3];
        const float phl = pl[ACID_PAN_HAT], pcl = pl[ACID_PAN_CLAP], psl = pl[ACID_PAN_SNARE];
        const float phr = pr[ACID_PAN_HAT], pcr = pr[ACID_PAN_CLAP], psr = pr[ACID_PAN_SNARE];
        const float *v0p = vb[0], *v1p = vb[1];
        for (size_t i = 0; i < n; i++) {
            float x0 = v0p[i] * g0;
            float x1 = v1p[i] * g1;
            float x2 = v2p ? v2p[i] * g2 : 0.0f;
            float x3 = v3p ? v3p[i] * g3 : 0.0f;
            float dl = dl0 * x0 + dl1 * x1 + dl2 * x2 + dl3 * x3;
            float rv = rv0 * x0 + rv1 * x1 + rv2 * x2 + rv3 * x3;
            float mix_l = pl0 * x0 + pl1 * x1 + pl2 * x2 + pl3 * x3;
            float mix_r = pr0 * x0 + pr1 * x1 + pr2 * x2 + pr3 * x3;
            float kick = src->kick[i], hat = src->hat[i], clap = src->clap[i], snare = src->snare[i];
            float cl = side->cyl[i], cr = side->cyr[i]; // уже стерео с балансом
            float ql = side->pcl[i], qr = side->pcr[i]; // перкуссия, уже с панорамой
            float dr = hat + clap + snare + 0.5f * (cl + cr + ql + qr);
            // Посылы до пампинга и панорамы: повторы не качаются вместе с сухим звуком. Бочка в ревёрб не идёт.
            send[i] = dl + sd * dr;
            rv_send[i] = rv + rsd * dr;
            float p = pump[i];
            l[i] = kick + p * (mix_l + phl * hat + pcl * clap + psl * snare + cl + ql);
            r[i] = kick + p * (mix_r + phr * hat + pcr * clap + psr * snare + cr + qr);
        }
    } else {
        for (size_t i = 0; i < n; i++) {
            for (int k = 0; k < ACID_VOICES; k++) {
                g[k] += dg[k];
                plv[k] += dplv[k];
                prv[k] += dprv[k];
                dlv[k] += ddlv[k];
                rvv[k] += drvv[k];
            }
            for (int k = 0; k < ACID_PANS; k++) {
                pl[k] += dpl[k];
                pr[k] += dpr[k];
            }
            sd += dsd;
            rsd += drsd;
            float x0 = vb[0][i] * g[0];
            float x1 = vb[1][i] * g[1];
            float x2 = v2p ? v2p[i] * g[2] : 0.0f;
            float x3 = v3p ? v3p[i] * g[3] : 0.0f;
            float dl = dlv[0] * x0 + dlv[1] * x1 + dlv[2] * x2 + dlv[3] * x3;
            float rv = rvv[0] * x0 + rvv[1] * x1 + rvv[2] * x2 + rvv[3] * x3;
            float mix_l = plv[0] * x0 + plv[1] * x1 + plv[2] * x2 + plv[3] * x3;
            float mix_r = prv[0] * x0 + prv[1] * x1 + prv[2] * x2 + prv[3] * x3;
            float kick = src->kick[i], hat = src->hat[i], clap = src->clap[i], snare = src->snare[i];
            float cl = side->cyl[i], cr = side->cyr[i]; // уже стерео с балансом
            float ql = side->pcl[i], qr = side->pcr[i]; // перкуссия, уже с панорамой
            float dr = hat + clap + snare + 0.5f * (cl + cr + ql + qr);
            // Посылы до пампинга и панорамы: повторы не качаются вместе с сухим звуком. Бочка в ревёрб не идёт.
            send[i] = dl + sd * dr;
            rv_send[i] = rv + rsd * dr;
            l[i] = kick + pump[i] * (mix_l + pl[ACID_PAN_HAT] * hat + pl[ACID_PAN_CLAP] * clap +
                                     pl[ACID_PAN_SNARE] * snare + cl + ql);
            r[i] = kick + pump[i] * (mix_r + pr[ACID_PAN_HAT] * hat + pr[ACID_PAN_CLAP] * clap +
                                     pr[ACID_PAN_SNARE] * snare + cr + qr);
        }
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_voice_bus_t *b = &s->voice[k].bus;
        b->gain_s = g_end[k];
        b->pan_l_s = pl_end[k];
        b->pan_r_s = pr_end[k];
        b->delay_s = dl_end[k];
        b->reverb_s = rv_end[k];
    }
    s->send_drums_s = sd_end;
    s->rv_send_drums_s = rsd_end;
    ACID_PROF_SPAN(ACID_PROF_FXMIX, tp);
    tp = ACID_PROF_NOW();
    acid_delay_mix2(&s->delay, send, l, r, (int)n);
    ACID_PROF_SPAN(ACID_PROF_FXDELAY, tp);
    tp = ACID_PROF_NOW();
    int both_layers = s->rv_both_layers;
    int rv_ducked = s->tight >= (both_layers ? 4 : 3);
    if (rv_wl && (s->rv_wet > 0.0f || s->rv_wet_s > 0.0f) && (s->rv_duck > 0.0f || !rv_ducked)) {
        float ws = s->rv_wet_s, c = s->mix_coef;
        for (size_t i = 0; i < n; i++) {
            if (ws != s->rv_wet) {
                ws = smooth_step(ws, s->rv_wet, c);
            }
            float duck = s->rv_duck;
            if (rv_ducked) {
                s->rv_duck = duck > ACID_DUCK_DOWN ? duck - ACID_DUCK_DOWN : 0.0f;
            } else if (duck < 1.0f) {
                s->rv_duck = duck < 1.0f - ACID_DUCK_UP ? duck + ACID_DUCK_UP : 1.0f;
            }
            // Ширина: каналы wet сходятся к середине. На полной ширине narrow 0 и wet проходит как есть.
            float g = ws * duck, cross = s->rv_narrow * (rv_wl[i] - rv_wr[i]);
            l[i] += g * (rv_wl[i] - cross);
            r[i] += g * (rv_wr[i] + cross);
        }
        s->rv_wet_s = ws;
    }
    ACID_PROF_SPAN(ACID_PROF_FXRV, tp);
    tp = ACID_PROF_NOW();
    acid_stutter_run2(&s->stutter, l, r, (int)n);
    acid_crush_run2(&s->crush, l, r, (int)n);
    acid_djf_run2(&s->djf, l, r, (int)n);
    ACID_PROF_SPAN(ACID_PROF_FXOTHER, tp);
    tp = ACID_PROF_NOW();
    int md_moving = s->master_s != s->master || s->drive_s != s->drive;
    float ms = s->master_s, ds = s->drive_s, c = s->mix_coef;
    for (size_t i = 0; i < n; i++) {
        if (md_moving) {
            if (ms != s->master) ms = smooth_step(ms, s->master, c);
            if (ds != s->drive) ds = smooth_step(ds, s->drive, c);
        }
        l[i] = ms * OUT_PEAK * acid_tanh(ds * l[i]);
        r[i] = ms * OUT_PEAK * acid_tanh(ds * r[i]);
    }
    s->master_s = ms;
    s->drive_s = ds;
    ACID_PROF_SPAN(ACID_PROF_FXSAT, tp);
    ACID_PROF_SPAN(ACID_PROF_FX, t);
}

void acid_synth_render_mix_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *slot1, const float *layer0,
                              const float *layer1, const acid_synth_src_t *src, const acid_synth_side_t *side, float *rv_send,
                              const float *rv_wl, const float *rv_wr)
{
    const float *vb[ACID_VOICES] = {src->y, slot1, layer0, layer1};
    mix_voices_impl(s, l, r, n, vb, src, side, rv_send, rv_wl, rv_wr);
}

void acid_synth_render_mix_voices_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *const vbuf[ACID_VOICES],
                                     const acid_synth_src_t *src, const acid_synth_side_t *side, float *rv_send,
                                     const float *rv_wl, const float *rv_wr)
{
    mix_voices_impl(s, l, r, n, vbuf, src, side, rv_send, rv_wl, rv_wr);
}

void acid_synth_render_with_lr(acid_synth_t *s, float *l, float *r, size_t n, const float *slot1)
{
    acid_synth_side_t side;
    acid_synth_src_t src;
    float layer0[ACID_SPLIT_MAX], layer1[ACID_SPLIT_MAX], rv_wl[ACID_SPLIT_MAX], rv_wr[ACID_SPLIT_MAX];
    for (size_t off = 0; off < n; off += ACID_SPLIT_MAX) {
        size_t m = n - off < ACID_SPLIT_MAX ? n - off : ACID_SPLIT_MAX;
        acid_synth_render_layer(s, 0, layer0, m);
        acid_synth_render_layer(s, 1, layer1, m);
        acid_synth_render_src(s, &src, m);
        acid_synth_render_drums(s, &src, m);
        acid_synth_render_side(s, &side, m);
        acid_synth_render_reverb(s, s->rv_prev, rv_wl, rv_wr, m);
        acid_synth_render_mix_lr(s, l + off, r + off, m, slot1 + off, layer0, layer1, &src, &side, s->rv_prev, rv_wl, rv_wr);
    }
}

void acid_synth_render_lr(acid_synth_t *s, float *l, float *r, size_t n)
{
    float slot1[MIX_CHUNK];
    for (size_t off = 0; off < n; off += MIX_CHUNK) {
        size_t m = n - off < MIX_CHUNK ? n - off : MIX_CHUNK;
        acid_synth_flush_switches(s);
        acid_synth_render_slot(s, 1, slot1, m);
        acid_synth_render_with_lr(s, l + off, r + off, m, slot1);
    }
}

// Моно: среднее каналов.
void acid_synth_render_with(acid_synth_t *s, float *out, size_t n, const float *slot1)
{
    float l[MIX_CHUNK], r[MIX_CHUNK];
    for (size_t off = 0; off < n; off += MIX_CHUNK) {
        size_t m = n - off < MIX_CHUNK ? n - off : MIX_CHUNK;
        acid_synth_render_with_lr(s, l, r, m, slot1 + off);
        for (size_t i = 0; i < m; i++) {
            out[off + i] = 0.5f * (l[i] + r[i]);
        }
    }
}

void acid_synth_render(acid_synth_t *s, float *out, size_t n)
{
    float slot1[MIX_CHUNK];
    for (size_t off = 0; off < n; off += MIX_CHUNK) {
        size_t m = n - off < MIX_CHUNK ? n - off : MIX_CHUNK;
        acid_synth_flush_switches(s);
        acid_synth_render_slot(s, 1, slot1, m);
        acid_synth_render_with(s, out + off, m, slot1);
    }
}


int acid_synth_take_save(acid_synth_t *s)
{
    int r = s->save;
    s->save = 0;
    return r;
}

size_t acid_synth_export(const acid_synth_t *s, void *buf, size_t cap)
{
    if (cap < ACID_SYNTH_BLOB) {
        return 0;
    }
    uint8_t *b = buf;
    memcpy(b, BLOB_MAGIC, sizeof BLOB_MAGIC);
    b += sizeof BLOB_MAGIC;
    for (int k = 0; k < ACID_VOICES; k++) {
        const acid_voice_t *v = &s->voice[k];
        int page = voice_page_of(k);
        *b++ = (uint8_t)v->sel_type;
        memcpy(b, v->knob, sizeof v->knob);
        if (v->sel_type < ACID_TYPES && s->mod_mask[page]) {
            uint8_t *row = b + (size_t)v->sel_type * ACID_KNOBS;
            for (int e = 1; e < ACID_KNOBS; e++) {
                if (s->mod_base[page][e] != KNOB_NONE) {
                    row[e] = (s->mod_unset[k] & (1u << e)) ? KNOB_NONE : s->mod_base[page][e];
                }
            }
        }
        if (v->sel_type < ACID_TYPES && s->lock_mask[k]) {
            uint8_t *row = b + (size_t)v->sel_type * ACID_KNOBS;
            for (int e = 2; e < ACID_KNOBS; e++) {
                if (s->lock_base[k][e] != KNOB_NONE) {
                    row[e] = s->lock_base[k][e];
                }
            }
        }
        b += sizeof v->knob;
    }
    memcpy(b, s->tonal.knob, sizeof s->tonal.knob);
    b += sizeof s->tonal.knob;
    for (int i = 0; i < ACID_SAVED_PAGES; i++) {
        for (int e = 0; e < ACID_KNOBS; e++) {
            *b++ = e > 0 ? (uint8_t)acid_synth_knob(s, SAVED_PAGES[i], e) : 0;
        }
    }
    memcpy(b, s->rv_raw, sizeof s->rv_raw);
    b += sizeof s->rv_raw;
    memcpy(b, s->pitch_raw, sizeof s->pitch_raw);
    b += sizeof s->pitch_raw;
    for (int k = 0; k < ACID_VOICES; k++) {
        *b++ = s->route[k].mode;
        *b++ = s->route[k].target;
    }
    for (int k = 0; k < ACID_VOICES; k++, b += ACID_KNOBS)
        memcpy(b, s->voice[k].shape.raw, ACID_KNOBS);
    return ACID_SYNTH_BLOB;
}

int acid_synth_import(acid_synth_t *s, const void *buf, size_t len)
{
    const uint8_t *b = buf;
    int legacy = len == ACID_SYNTH_BLOB_V13 && b[3] == 13;
    if (legacy ? memcmp(b, BLOB_MAGIC, 3) : (len != ACID_SYNTH_BLOB || memcmp(b, BLOB_MAGIC, 4))) {
        return 0; // старые версии AS5 (v1..v12) отвергаются
    }
    if (!legacy) {
        for (int k = 0; k < ACID_VOICES; k++)
            for (int e = 1; e < ACID_KNOBS; e++)
                if (!pl_shape_ok(e, b[ACID_SYNTH_BLOB_V13 + k * ACID_KNOBS + e])) return 0;
    }
    const size_t voice_bytes = 1 + ACID_TYPE_OFF * ACID_KNOBS;
    const uint8_t *rp = b + 4 + ACID_VOICES * voice_bytes + ACID_TONAL_KNOBS + ACID_SAVED_PAGES * ACID_KNOBS +
                        ACID_REVERB_KNOBS + ACID_PITCH_KNOBS;
    // Проверка до любых изменений: типы 0..29, не больше двух PETRI, маршруты без цепочек и циклов.
    int petri = 0;
    const uint8_t *vp = b + 4;
    for (int k = 0; k < ACID_VOICES; k++) {
        int t = vp[0];
        if (t < 0 || t > ACID_TYPE_OFF) {
            return 0;
        }
        petri += t == ACID_TYPE_PETRI;
        vp += voice_bytes;
    }
    if (petri > ACID_PETRI_ACTIVE) {
        return 0;
    }
    uint8_t mode[ACID_VOICES], target[ACID_VOICES];
    for (int k = 0; k < ACID_VOICES; k++) {
        mode[k] = rp[2 * k];
        target[k] = rp[2 * k + 1];
        if (mode[k] >= ACID_ROUTES || target[k] >= ACID_VOICES) {
            return 0;
        }
    }
    for (int k = 0; k < ACID_VOICES; k++) {
        if (mode[k] != ACID_ROUTE_OWN && (target[k] == k || mode[target[k]] != ACID_ROUTE_OWN)) {
            return 0;
        }
    }
    memset(s->lock_base, KNOB_NONE, sizeof s->lock_base);
    memset(s->lock_mask, 0, sizeof s->lock_mask);
    memset(s->mod_base, KNOB_NONE, sizeof s->mod_base);
    memset(s->mod_mask, 0, sizeof s->mod_mask);
    memset(s->mod_unset, 0, sizeof s->mod_unset);
    for (int k = 0; k < ACID_VOICES; k++) {
        if (s->voice[k].pet) {
            acid_petri_kill(s->voice[k].pet);
            s->voice[k].pet = NULL;
        }
    }
    b += sizeof BLOB_MAGIC;
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_voice_t *v = &s->voice[k];
        acid_shape_init(&v->shape);
        if (!legacy) memcpy(v->shape.raw, (const uint8_t *)buf + ACID_SYNTH_BLOB_V13 + k * ACID_KNOBS, ACID_KNOBS);
        v->sel_type = b[0];
        v->pet = NULL;
        if (v->sel_type == ACID_TYPE_PETRI) {
            acid_petri_t *p = petri_acquire(s);
            acid_petri_kill(p);
            acid_petri_set_rate(p, acid_voice_slot_sr(s, v));
            v->pet = p;
        }
        memset(v->knob, KNOB_NONE, sizeof v->knob);
        memcpy(v->knob, b + 1, sizeof v->knob);
        b += voice_bytes;
        v->type = v->next_type = v->sel_type;
        v->fade = 0;
        v->switch_pending = 0;
        type_defaults(s, v);
    }
    for (int i = 0; i < ACID_TONAL_KNOBS; i++) {
        if (b[i] != KNOB_NONE) {
            acid_tonal_set(&s->tonal, i, b[i]);
        }
    }
    b += ACID_TONAL_KNOBS;
    for (int i = 0; i < ACID_SAVED_PAGES; i++, b += ACID_KNOBS) {
        for (int e = 1; e < ACID_KNOBS; e++) {
            if (!performance_knob(SAVED_PAGES[i], e) && b[e] <= 127) {
                apply_page(s, SAVED_PAGES[i], e, b[e]);
            }
        }
    }
    for (int e = 0; e < ACID_REVERB_KNOBS; e++) {
        if (b[e] <= 127) {
            apply_page(s, ACID_PAGE_REVERB, e + 1, b[e]);
        }
    }
    b += ACID_REVERB_KNOBS;
    for (int e = 0; e < ACID_PITCH_KNOBS; e++) {
        apply_page(s, ACID_PAGE_PITCH, e + 1, b[e]);
    }
    b += ACID_PITCH_KNOBS;
    for (int k = 0; k < ACID_VOICES; k++) {
        s->route[k].mode = mode[k];
        s->route[k].target = mode[k] == ACID_ROUTE_OWN ? (uint8_t)k : target[k];
    }
    if (s->drone) {
        acid_router_drone_retune(s);
    }
    acid_synth_poly_sync_all(s);
    update_auto_eco(s);
    snap_mix_smooth(s);
    return 1;
}

