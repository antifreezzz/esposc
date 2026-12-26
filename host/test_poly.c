// Фаза 4a: межголосовая полифония POLY, voice stealing, зеркалирование параметров лидера,
// CHORD по ладу TONAL и лимит PETRI <= 2 в POLY-группе.
#include "acid.h"
#include "acid_link.h"
#include "acid_mod.h"
#include "acid_router.h"
#include "acid_scene.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define CH 32
#define BASS 4

static acid_synth_t s;
static float l[CH], r[CH];

static void init(void)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
}

static void render(int chunks)
{
    for (int i = 0; i < chunks; i++) {
        acid_synth_render_lr(&s, l, r, CH);
    }
}

static void note_on(int ch, int note, int vel)
{
    acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch = (uint8_t)ch, .d1 = (uint8_t)note, .d2 = (uint8_t)vel};
    acid_synth_midi(&s, &e);
}

static void note_off(int ch, int note)
{
    acid_midi_event_t e = {.type = ACID_MIDI_NOTE_OFF, .ch = (uint8_t)ch, .d1 = (uint8_t)note, .d2 = 0};
    acid_synth_midi(&s, &e);
}

static int voice_has(int k, int note)
{
    for (int i = 0; i < s.voice[k].nheld; i++) {
        if (s.voice[k].held[i] == note) {
            return 1;
        }
    }
    return 0;
}

static int held_on(int k)
{
    return s.voice[k].nheld > 0;
}

// POLY-группа из двух голосов: ноты с дорожки лидера чередуются по свободным голосам, не унисоном.
TEST(test_poly_group_allocates_voices)
{
    init();
    acid_synth_set_route(&s, 1, ACID_ROUTE_POLY, 0);
    CHECK(acid_router_poly_active(&s, 0));
    render(12); // тип ведомого догнал лидера
    CHECK(s.voice[0].type == 0 && s.voice[1].type == 0);
    acid_synth_set_knob(&s, 6, 1, 0); // явно 303 на лидере
    render(12);

    note_on(BASS, 45, 100);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 45 && s.voice[1].nheld == 0);
    render(80); // > окна дребезга
    note_on(BASS, 52, 100);
    CHECK(s.voice[0].nheld == 1 && s.voice[1].nheld == 1 && s.voice[1].held[0] == 52);
    render(80);

    // Третья нота при занятых двух крадёт самый старый удерживаемый голос (voice0, нота 45).
    note_on(BASS, 57, 100);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 57);
    CHECK(s.voice[1].nheld == 1 && s.voice[1].held[0] == 52);
    CHECK(!voice_has(0, 45) && !voice_has(1, 45));
    render(80);

    note_off(BASS, 52);
    CHECK(s.voice[1].nheld == 0 && s.voice[0].nheld == 1);
    render(20);
    // Освобождённый голос берётся снова, второй голос не трогаем.
    note_on(BASS, 60, 100);
    CHECK(held_on(0) && held_on(1));
    CHECK(voice_has(1, 52) || voice_has(1, 60));
    CHECK(voice_has(0, 57) || voice_has(0, 60));

    // Все ноты отпускаются с исходного канала лидера.
    note_off(BASS, 57);
    note_off(BASS, 52);
    note_off(BASS, 60);
    render(100);
    CHECK(!held_on(0) && !held_on(1));

    // Освобождённые голоса: крадём самый тихий (минимальная огибающая / спящий).
    s.voice[0].amp.value = 0.5f;
    s.voice[1].amp.value = 0.05f;
    s.voice[0].release_at = s.voice[1].release_at = 7;
    note_on(BASS, 62, 100);
    CHECK(s.voice[1].nheld == 1 && s.voice[1].held[0] == 62 && s.voice[0].nheld == 0);
    render(100);
    note_off(BASS, 62);
    render(100);
    s.voice[0].amp.value = 0.0f; // спящий голос важнее отпущенного с хвостом
    s.voice[1].amp.value = 0.2f;
    note_on(BASS, 63, 100);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 63 && s.voice[1].nheld == 0);
}

// Зеркалирование параметров лидера: тип, ручки, коэффициенты фильтра, перегруз, MOD, локи и сцены.
TEST(test_poly_param_mirroring)
{
    init();
    acid_synth_set_route(&s, 1, ACID_ROUTE_POLY, 0);
    render(12);
    CHECK(s.voice[0].type == 0 && s.voice[1].type == 0);

    // Ручки 303 на лидере: срез, резонанс, огибающая, спад, громкость акцента, волна, глайд, транспозиция.
    acid_synth_set_knob(&s, 6, 2, 100);
    acid_synth_set_knob(&s, 6, 3, 80);
    acid_synth_set_knob(&s, 6, 4, 110);
    acid_synth_set_knob(&s, 6, 5, 90);
    acid_synth_set_knob(&s, 6, 6, 77);
    acid_synth_set_knob(&s, 6, 7, 1);
    acid_synth_set_knob(&s, 6, 8, 95);
    acid_synth_set_knob(&s, 6, 9, 70);
    acid_synth_set_knob(&s, 6, 14, 90);
    acid_synth_set_knob(&s, 6, 15, 40);
    acid_synth_set_knob(&s, 6, 16, 30);
    CHECK(s.voice[1].type == 0);
    CHECK(s.voice[1].cut_base == s.voice[0].cut_base && s.voice[1].res == s.voice[0].res);
    CHECK(s.voice[1].env_hz == s.voice[0].env_hz && s.voice[1].decay_s == s.voice[0].decay_s);
    CHECK(s.voice[1].accent_amt == s.voice[0].accent_amt && s.voice[1].wave == 1);
    CHECK(s.voice[1].transpose == s.voice[0].transpose && s.voice[1].glide_coef == s.voice[0].glide_coef);
    CHECK(s.voice[1].lc.G == s.voice[0].lc.G && s.voice[1].lc.k == s.voice[0].lc.k);
    CHECK(s.voice[1].drv.pre == s.voice[0].drv.pre && s.voice[1].drv.post == s.voice[0].drv.post);
    CHECK(memcmp(s.voice[0].knob, s.voice[1].knob, sizeof s.voice[0].knob) == 0);

    // Смена типа на лидере: ведомый переходит в тот же тип и получает те же параметры.
    acid_synth_set_knob(&s, 6, 1, 21); // MODAL
    render(12);
    CHECK(s.voice[0].type == 21 && s.voice[1].type == 21);
    acid_synth_set_knob(&s, 6, 2, 30);
    acid_synth_set_knob(&s, 6, 3, 90);
    CHECK(s.voice[1].pp.harmonics == s.voice[0].pp.harmonics);
    CHECK(s.voice[1].pp.timbre == s.voice[0].pp.timbre);
    CHECK(s.voice[1].pp.morph == s.voice[0].pp.morph);
    CHECK(s.voice[1].knob[21][2] == s.voice[0].knob[21][2] && s.voice[1].knob[21][3] == 90);

    // MOD-оверлей на ручке лидера переносится на ведомого и снимается.
    float harm_leader = s.voice[0].pp.harmonics;
    CHECK(acid_synth_mod_apply(&s, 6, 2, 120));
    CHECK(s.voice[0].pp.harmonics != harm_leader);
    CHECK(s.voice[1].pp.harmonics == s.voice[0].pp.harmonics);
    acid_synth_mod_release(&s, 6, 2);
    CHECK(s.voice[0].pp.harmonics == harm_leader && s.voice[1].pp.harmonics == harm_leader);

    // Лок шага секвенсера на дорожке лидера зеркалится и снимается.
    acid_seq_lock_t lock = {.enc = 4, .val = 99};
    acid_synth_seq_locks(&s, 0, &lock, 1, 0);
    CHECK(s.voice[1].knob[21][4] == 99);
    CHECK(s.voice[1].pp.morph == s.voice[0].pp.morph);
    float locked = s.voice[0].pp.morph;
    acid_synth_seq_locks(&s, 0, NULL, 0, (uint16_t)(1u << 4));
    CHECK(s.voice[1].pp.morph == s.voice[0].pp.morph && s.voice[0].pp.morph != locked);

    // Запись/вызов сцены: ведомый повторяет лидера после перехода.
    static acid_scene_t sc;
    acid_scene_init(&sc);
    acid_scene_store(&sc, 0, &s, NULL);
    acid_synth_set_knob(&s, 6, 2, 100);
    CHECK(s.voice[1].pp.harmonics == s.voice[0].pp.harmonics);
    acid_scene_recall(&sc, 0, 0);
    static acid_link_t link;
    acid_link_init(&link);
    for (int i = 0; i < 600 && acid_scene_step(&sc, &link, &s) != 1; i++) {
        // без клока переход завершается сразу
    }
    CHECK(s.voice[1].pp.harmonics == s.voice[0].pp.harmonics);
    CHECK(s.voice[1].knob[21][2] == s.voice[0].knob[21][2]);
}

// CHORD в роутере: состояния выкл/квинта/трезвучие/септаккорд и квантование по ладу TONAL.
TEST(test_router_chord_notes)
{
    static acid_synth_t c;
    acid_synth_init(&c, SR);
    int out[4];
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 0);
    CHECK(acid_router_chord_notes(&c, 60, out) == 1 && out[0] == 60);
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 1); // квинта
    CHECK(acid_router_chord_notes(&c, 60, out) == 2 && out[0] == 60 && out[1] == 67);
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 50); // трезвучие
    CHECK(acid_router_chord_notes(&c, 60, out) == 3 && out[0] == 60 && out[1] == 64 && out[2] == 67);
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 100); // септаккорд
    CHECK(acid_router_chord_notes(&c, 60, out) == 4 && out[0] == 60 && out[3] == 70);

    // Мажорный лад от C: аккорд от D даёт Dm (D F A), от G - G7 (G B D F).
    acid_synth_set_knob(&c, 9, 6, 1); // лад: мажор
    acid_synth_set_knob(&c, 9, 7, 0); // тоника C
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 64); // трезвучие
    CHECK(acid_router_chord_notes(&c, 62, out) == 3);
    CHECK(out[0] == 62 && out[1] == 65 && out[2] == 69);
    static const int major[12] = {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1};
    for (int i = 0; i < 3; i++) {
        CHECK(major[((out[i] % 12) + 12) % 12]);
    }
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 110); // септаккорд
    CHECK(acid_router_chord_notes(&c, 55, out) == 4);
    CHECK(out[0] == 55 && out[1] == 59 && out[2] == 62 && out[3] == 65);

    // Минорный лад от C: трезвучие C-Eb-G.
    acid_synth_set_knob(&c, 9, 6, 3);
    acid_synth_set_knob(&c, ACID_PAGE_BUS, 13, 64);
    CHECK(acid_router_chord_notes(&c, 60, out) == 3);
    CHECK(out[0] == 60 && out[1] == 63 && out[2] == 67);
}

// CHORD в POLY-группе: одна нота лидера раскладывается по голосам аккорда, отпускание снимает все.
TEST(test_poly_chord_dispatch)
{
    init();
    acid_synth_set_route(&s, 1, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&s, 2, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&s, 3, ACID_ROUTE_POLY, 0);
    render(12);
    acid_synth_set_knob(&s, 6, 1, 0);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 13, 64); // трезвучие
    render(12);
    note_on(BASS, 60, 100);
    int seen[128] = {0};
    int used = 0;
    for (int k = 0; k < 4; k++) {
        if (s.voice[k].nheld > 0) {
            used++;
            seen[s.voice[k].held[0]]++;
            CHECK(s.voice[k].held_src[0] == 60);
        }
    }
    CHECK(used == 3);
    CHECK(seen[60] == 1 && seen[64] == 1 && seen[67] == 1);
    render(80);
    note_off(BASS, 60);
    int left = 0;
    for (int k = 0; k < 4; k++) {
        left += s.voice[k].nheld;
    }
    CHECK(left == 0);
}

// PETRI <= 2 в POLY-группе: зеркалирование типа не занимает больше двух слотов пула чашки.
TEST(test_poly_petri_limit)
{
    init();
    acid_synth_set_route(&s, 1, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&s, 2, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&s, 3, ACID_ROUTE_POLY, 0);
    render(12);
    acid_synth_set_knob(&s, 6, 1, ACID_TYPE_PETRI);
    render(80);
    int petri_voices = 0, pet_ptrs = 0;
    for (int k = 0; k < 4; k++) {
        petri_voices += s.voice[k].sel_type == ACID_TYPE_PETRI;
        pet_ptrs += s.voice[k].pet != NULL;
    }
    CHECK(petri_voices >= 1 && petri_voices <= ACID_PETRI_ACTIVE);
    CHECK(pet_ptrs <= ACID_PETRI_ACTIVE);
    CHECK(s.voice[0].sel_type == ACID_TYPE_PETRI);
    // Группа реально полифоническая только в пределах лимита: лишние ведомые выключены и молчат.
    note_on(BASS, 48, 100);
    int used = 0;
    for (int k = 0; k < 4; k++) {
        used += s.voice[k].nheld > 0;
    }
    CHECK(used == 1);
    for (int i = 0; i < 32; i++) {
        CHECK(isfinite(l[i]) && isfinite(r[i]));
    }
    // Возврат лидера с PETRI на 303 восстанавливает всю группу и освобождает слоты пула.
    note_off(BASS, 48);
    render(100);
    acid_synth_set_knob(&s, 6, 1, 0);
    render(80);
    petri_voices = pet_ptrs = 0;
    for (int k = 0; k < 4; k++) {
        petri_voices += s.voice[k].sel_type == ACID_TYPE_PETRI || s.voice[k].type == ACID_TYPE_PETRI;
        pet_ptrs += s.voice[k].pet != NULL;
        CHECK(s.voice[k].type == 0 && s.voice[k].sel_type == 0);
    }
    CHECK(petri_voices == 0 && pet_ptrs == 0);
}

// CHORD из одной ноты встроенного секвенсера: шаг дорожки лидера даёт аккорд в POLY-группе.
TEST(test_poly_seq_chord)
{
    static acid_synth_t qs;
    static acid_seq_t q;
    static float bl[CH], br[CH];
    acid_synth_init(&qs, SR);
    acid_synth_set_route(&qs, 1, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&qs, 2, ACID_ROUTE_POLY, 0);
    acid_synth_set_route(&qs, 3, ACID_ROUTE_POLY, 0);
    for (int i = 0; i < 16; i++) {
        acid_synth_render_lr(&qs, bl, br, CH);
    }
    acid_synth_set_knob(&qs, 6, 1, 0);
    acid_synth_set_knob(&qs, ACID_PAGE_BUS, 13, 64); // трезвучие
    acid_seq_init(&q);
    acid_seq_set_step(&q, 0, 0, 0, 0); // нота шага 0: тоника
    acid_synth_use_seq(&qs, &q);
    acid_midi_event_t start = {.type = ACID_MIDI_START};
    acid_synth_midi(&qs, &start);
    acid_synth_seq_run(&qs, 0, 1);
    acid_midi_event_t clk = {.type = ACID_MIDI_CLOCK};
    acid_synth_midi(&qs, &clk);
    for (int i = 0; i < 32; i++) {
        acid_synth_render_lr(&qs, bl, br, CH);
    }
    int held = 0;
    for (int k = 0; k < 4; k++) {
        held += qs.voice[k].nheld > 0;
    }
    CHECK(held == 3);
    // Отпускание шага секвенсера снимает весь аккорд.
    for (int i = 0; i < 6; i++) {
        acid_synth_midi(&qs, &clk);
        for (int j = 0; j < 32; j++) {
            acid_synth_render_lr(&qs, bl, br, CH);
        }
    }
    held = 0;
    for (int k = 0; k < 4; k++) {
        held += qs.voice[k].nheld > 0;
    }
    CHECK(held == 0);
}

TEST(test_poly_steal_level_poly_engine)
{
    static const int types[2] = {ACID_TYPE_POLY_VA, ACID_TYPE_POLY_EP};
    for (int ti = 0; ti < 2; ti++) {
        init();
        acid_synth_set_route(&s, 1, ACID_ROUTE_POLY, 0);
        acid_synth_set_knob(&s, 6, 1, types[ti]);
        render(20);
        CHECK(s.voice[0].type == types[ti] && s.voice[1].type == types[ti]);
        for (int k = 0; k < 2; k++) {
            acid_voice_t *v = &s.voice[k];
            if (types[ti] == ACID_TYPE_POLY_VA) {
                acid_poly_va_reset(&v->poly.va);
                v->poly.va.v[0].active = 1;
                v->poly.va.v[0].note = 48;
                v->poly.va.v[0].amp = k == 0 ? 0.8f : 0.05f;
            } else {
                acid_poly_ep_reset(&v->poly.ep);
                v->poly.ep.v[0].active = 1;
                v->poly.ep.v[0].note = 48;
                v->poly.ep.v[0].amp = k == 0 ? 0.8f : 0.05f;
            }
            v->amp.value = 0.25f;
            v->wvf.amp.value = 0.0f;
            v->pp.level = 0.0f;
            v->nheld = 0;
            v->pend_note = -1;
            v->release_at = 7;
        }
        // Огибающие движков различаются: тише voice1, его и крадём.
        note_on(BASS, 62, 100);
        CHECK(s.voice[1].nheld == 1 && s.voice[1].held[0] == 62);
        CHECK(s.voice[0].nheld == 0);
    }
}

TEST(test_poly_router_drone_retune)
{
    static const int types[2] = {ACID_TYPE_POLY_VA, ACID_TYPE_POLY_EP};
    for (int ti = 0; ti < 2; ti++) {
        init();
        acid_synth_set_knob(&s, 6, 1, types[ti]);
        render(12);
        CHECK(s.voice[0].type == types[ti]);
        acid_synth_set_drone(&s, 1);
        render(40);
        float hz = 0.0f, inc = 0.0f;
        int found = 0;
        if (types[ti] == ACID_TYPE_POLY_VA) {
            for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
                acid_poly_va_voice_t *v = &s.voice[0].poly.va.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    hz = v->hz;
                    inc = v->inc1;
                    found = 1;
                }
            }
        } else {
            for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
                acid_poly_ep_voice_t *v = &s.voice[0].poly.ep.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    hz = v->hz;
                    inc = v->inc1;
                    found = 1;
                }
            }
        }
        CHECK(found && hz > 0.0f && inc > 0.0f);
        int trans = types[ti] == ACID_TYPE_POLY_VA ? ACID_PVA_TRANS : ACID_PEP_TRANS;
        acid_synth_set_knob(&s, 6, trans, 76); // E9 TRANS +12
        found = 0;
        if (types[ti] == ACID_TYPE_POLY_VA) {
            for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
                acid_poly_va_voice_t *v = &s.voice[0].poly.va.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    CHECK_NEAR(v->hz, hz * 2.0f, hz * 0.01f);
                    CHECK(v->ctrl == 0);
                    found = 1;
                }
            }
        } else {
            for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
                acid_poly_ep_voice_t *v = &s.voice[0].poly.ep.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    CHECK_NEAR(v->hz, hz * 2.0f, hz * 0.01f);
                    CHECK(v->ctrl == 0);
                    found = 1;
                }
            }
        }
        CHECK(found);
        render(1);
        found = 0;
        if (types[ti] == ACID_TYPE_POLY_VA) {
            for (int k = 0; k < ACID_POLY_VA_VOICES; k++) {
                acid_poly_va_voice_t *v = &s.voice[0].poly.va.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    CHECK_NEAR(v->inc1, inc * 2.0f, inc * 0.02f);
                    found = 1;
                }
            }
        } else {
            for (int k = 0; k < ACID_POLY_EP_VOICES; k++) {
                acid_poly_ep_voice_t *v = &s.voice[0].poly.ep.v[k];
                if (v->active && v->gate && v->note == ACID_DRONE_NOTE) {
                    CHECK_NEAR(v->inc1, inc * 2.0f, inc * 0.02f);
                    found = 1;
                }
            }
        }
        CHECK(found);
        acid_synth_set_drone(&s, 0);
    }
}

// Все шесть голосов заняты. Пять с нулевой громкостью позволяют измерить
// скачок только у первой ноты, которую вытесняет седьмая.
TEST(test_poly_steal_continuity)
{
    const float rates[] = {48000.0f, 24000.0f};
    for (int r = 0; r < 2; r++) {
        acid_poly_va_t va;
        acid_poly_ep_t ep;
        acid_poly_va_init(&va, rates[r]);
        acid_poly_ep_init(&ep, rates[r]);
        for (int i = 0; i < 6; i++) {
            float velocity = i == 0 ? 1.0f : 0.0f;
            acid_poly_va_note_on(&va, 36 + i, 65.4f, velocity, 0);
            acid_poly_ep_note_on(&ep, 36 + i, 65.4f, velocity, 0);
        }
        float va_peak = 0, ep_peak = 0, va_jump = 0, ep_jump = 0;
        for (int i = 0; i < 240; i++) {
            float a[CH], b[CH];
            acid_poly_va_render(&va, a, CH);
            acid_poly_ep_render(&ep, b, CH);
            if (i < 160) continue;
            float va_last = a[CH - 1], ep_last = b[CH - 1];
            va_peak = fmaxf(va_peak, fabsf(va_last));
            ep_peak = fmaxf(ep_peak, fabsf(ep_last));
            acid_poly_va_t va2 = va;
            acid_poly_ep_t ep2 = ep;
            acid_poly_va_note_on(&va2, 48, 130.8f, 0.8f, 0);
            acid_poly_ep_note_on(&ep2, 48, 130.8f, 0.8f, 0);
            acid_poly_va_render(&va2, a, CH);
            acid_poly_ep_render(&ep2, b, CH);
            va_jump = fmaxf(va_jump, fabsf(a[0] - va_last));
            ep_jump = fmaxf(ep_jump, fabsf(b[0] - ep_last));
            acid_poly_va_render(&va2, a, CH);
            acid_poly_ep_render(&ep2, b, CH);
            CHECK(va2.tail.left == 0 && ep2.tail.left == 0);
        }
        CHECK(va_peak > 0.1f && ep_peak > 0.1f);
        CHECK_NEAR(va_jump, 0, 0.025f);
        CHECK_NEAR(ep_jump, 0, 0.025f);
    }
}

int main(void)
{
    RUN(test_poly_steal_continuity);
    RUN(test_poly_group_allocates_voices);
    RUN(test_poly_param_mirroring);
    RUN(test_router_chord_notes);
    RUN(test_poly_chord_dispatch);
    RUN(test_poly_petri_limit);
    RUN(test_poly_seq_chord);
    RUN(test_poly_steal_level_poly_engine);
    RUN(test_poly_router_drone_retune);
    TEST_MAIN_END();
}
