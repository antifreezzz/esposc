// Синт и встроенный секвенсер: ноты с тика клока, смешивание с BSP, Stop и ▶.
#include "acid_mod.h"
#include "acid_seq.h"
#include "acid_synth.h"
#include "test.h"

#define SR 48000.0f
#define TICK_SAMPLES 1000 // 120 BPM

static acid_synth_t s;
static acid_seq_t q;
static float buf[200]; // синт рендерит кусками не больше пары сотен сэмплов

static void render(int n)
{
    for (int i = 0; i < n; i += 200) {
        acid_synth_render(&s, buf, 200);
    }
}

static void ev(int type, int ch, int d1, int d2)
{
    acid_midi_event_t e = {(uint8_t)type, (uint8_t)ch, (uint8_t)d1, (uint8_t)d2};
    acid_synth_midi(&s, &e);
}

// Тики с реальным временем между ними: короткие ноты синт считает дребезгом.
static void ticks(int n)
{
    for (int i = 0; i < n; i++) {
        ev(ACID_MIDI_CLOCK, 0, 0, 0);
        render(TICK_SAMPLES);
    }
}

static void setup(void)
{
    acid_synth_init(&s, SR);
    acid_seq_init(&q);
    acid_seq_set_step(&q, 0, 0, 0, 0); // такт A синта 1: шаг 0 - тоника (C2)
}

TEST(test_seq_plays_note)
{
    setup();
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    CHECK(q.t[0].run == 1);
    ticks(1); // общий такт идёт: ждём его шага 0 - это первый тик после Start
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
    CHECK(s.voice[2].nheld == 1);
    ticks(3);
    CHECK(s.voice[0].nheld == 1); // гейт - тик 5 из 6
    ticks(2);
    CHECK(s.voice[0].nheld == 0);
}

TEST(test_no_seq_no_notes)
{
    setup();
    q.t[0].run = 1;
    ev(ACID_MIDI_START, 0, 0, 0);
    ticks(96);
    CHECK(s.voice[0].nheld == 0);
    CHECK(q.t[0].sounding == -1);
}

TEST(test_bsp_other_note_keeps_seq)
{
    setup();
    acid_synth_use_seq(&s, &q);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE); // тянется весь шаг
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    ev(ACID_MIDI_NOTE_ON, 4, 50, 100); // BSP, канал синта 1
    render(TICK_SAMPLES * 2);
    ev(ACID_MIDI_NOTE_OFF, 4, 50, 0);
    render(TICK_SAMPLES * 4);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
}

TEST(test_stop_then_panel_play)
{
    setup();
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    ev(ACID_MIDI_STOP, 0, 0, 0);
    CHECK(q.t[0].run == 0);
    CHECK(s.voice[0].nheld == 0);
    acid_synth_seq_run(&s, 0, 1); // общий такт стоит: играем сразу
    ticks(1);
    CHECK(s.voice[0].nheld == 1);
}

TEST(test_panel_stop_releases)
{
    setup();
    acid_synth_use_seq(&s, &q);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_synth_seq_run(&s, 0, 1);
    ticks(2);
    render(TICK_SAMPLES * 2);
    acid_synth_seq_run(&s, 0, 0);
    render(TICK_SAMPLES * 4);
    CHECK(s.voice[0].nheld == 0);
}

TEST(test_start_rewinds)
{
    setup();
    acid_synth_use_seq(&s, &q);
    acid_synth_seq_run(&s, 0, 1);
    ticks(30);
    ev(ACID_MIDI_START, 0, 0, 0);
    CHECK(q.t[0].step == 0 && q.t[0].tick == 0);
}

TEST(test_same_note_seq_gate_keeps_bsp)
{
    setup();
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_NOTE_ON, 4, 36, 100); // BSP держит C2
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(6); // секвенсер сыграл C2 и отпустил на гейте
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
    ev(ACID_MIDI_NOTE_OFF, 4, 36, 0);
    render(TICK_SAMPLES * 4);
    CHECK(s.voice[0].nheld == 0);
}

TEST(test_same_note_bsp_release_keeps_seq)
{
    setup();
    acid_synth_use_seq(&s, &q);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    ev(ACID_MIDI_NOTE_ON, 4, 36, 100);
    render(TICK_SAMPLES * 2);
    ev(ACID_MIDI_NOTE_OFF, 4, 36, 0);
    render(TICK_SAMPLES * 4);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
}

// Ретриггер x3: удары по тику (21 мс при 120 BPM) короче окна дребезга пэдов, но секвенсер не пэд -
// каждое отпускание настоящее и каждый удар запускает ноту заново.
TEST(test_retrig_not_debounced)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_RTG | ACID_SEQ_SLIDE);
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    int hits = 0;
    for (int t = 0; t < 6; t++) {
        s.trig = 0;
        ticks(1);
        hits += (s.trig & ACID_TRIG_NOTE1) != 0;
        CHECK(s.voice[0].nheld == (t % 2 == 0));
        CHECK(s.voice[2].nheld == (t % 2 == 0));
    }
    CHECK(hits == 3);
}

// GATE < 127 режет удары ретриггера в сэмплах по темпу (короче одного тика клока), но не трогает обычные шаги.
TEST(test_retrig_gate)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_RTG); // 2 удара по 3 тика (3000 сэмплов)
    acid_seq_set_step(&q, 0, 0, 1, 2);                // обычный шаг: не режется
    acid_synth_use_seq(&s, &q);
    acid_synth_set_knob(&s, ACID_PAGE_PITCH, 4, 32); // ~25% удара (~756 сэмплов)
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ev(ACID_MIDI_CLOCK, 0, 0, 0); // тик 0: первый удар ретриггера
    int open = 0;
    for (int i = 0; i < TICK_SAMPLES; i++) {
        acid_synth_render(&s, buf, 1);
        open += s.voice[0].amp.gate;
    }
    CHECK(open > 650 && open < 850); // закрылся раньше первого тика клока
    CHECK(s.voice[0].amp.gate == 0);
    // Доезжаем до шага 1 (обычный шаг): гейт открыт весь тик.
    ticks(5);
    ev(ACID_MIDI_CLOCK, 0, 0, 0);
    int open_norm = 0;
    for (int i = 0; i < TICK_SAMPLES; i++) {
        acid_synth_render(&s, buf, 1);
        open_norm += s.voice[0].amp.gate;
    }
    CHECK(open_norm == TICK_SAMPLES);
}

TEST(test_slide_step_to_step)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE); // C2 + SLIDE
    acid_seq_set_step(&q, 0, 0, 5, 0 | ACID_SEQ_UP);    // C3 через 5 шагов
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ev(ACID_MIDI_CLOCK, 0, 0, 0); // шаг 0, тик 0
    float p0 = s.voice[0].pitch_log2;
    render(TICK_SAMPLES);
    // Середина пути (14 тиков = 15000 сэмплов = 2.5 шага): высота уже едет, середина октавы.
    ticks(14);
    float p_mid = s.voice[0].pitch_log2;
    CHECK(fabsf(p_mid - (p0 + 0.5f)) < 0.05f);
    // Доезжаем до конца 5-го шага (ещё 15 тиков = 30000 сэмплов): высота дошла до C3.
    ticks(15);
    float p_end = s.voice[0].pitch_log2;
    CHECK(fabsf(p_end - (p0 + 1.0f)) < 0.001f);
}

TEST(test_slide_ticks_speed)
{
    setup();
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 0 | ACID_SEQ_UP);
    acid_seq_set_div(&q, 0, 0, ACID_SEQ_DIV_32); // x2 speed, 3 ticks per step
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ev(ACID_MIDI_CLOCK, 0, 0, 0);
    float p0 = s.voice[0].pitch_log2;
    render(TICK_SAMPLES);
    ticks(2);
    float p_end = s.voice[0].pitch_log2;
    CHECK(fabsf(p_end - (p0 + 1.0f)) < 0.001f);

    acid_seq_rewind(&q);
    acid_seq_ev_t sev[8];
    int n = acid_seq_clock(&q, 0, &s.tonal, sev);
    int found = 0;
    for (int i = 0; i < n; i++) {
        if (sev[i].slide_ticks > 0) {
            CHECK(sev[i].slide_ticks == 3);
            found = 1;
        }
    }
    CHECK(found);
}

TEST(test_seq_param_locks)
{
    setup();
    acid_seq_set_edit(&q, 0, 0);
    acid_seq_set_lock(&q, 0, 0, 0, 2, 100);
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    float cut_locked = s.voice[0].cut_base;
    CHECK(cut_locked > 500.0f);
    CHECK(s.save == 0);

    ticks(6);
    float cut_base = s.voice[0].cut_base;
    CHECK(cut_base < cut_locked);

    ev(ACID_MIDI_STOP, 0, 0, 0);
}

TEST(test_seq_param_locks_with_mod)
{
    setup();
    acid_seq_set_edit(&q, 0, 0);
    acid_seq_set_lock(&q, 0, 0, 0, 2, 80);
    acid_synth_use_seq(&s, &q);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    acid_synth_mod_apply(&s, 6, 2, 60);
    ticks(1);
    CHECK(s.mod_base[6][2] == 80);
    ev(ACID_MIDI_STOP, 0, 0, 0);
}

TEST(test_duo_seq_slide_keeps_held_pitch)
{
    setup();
    acid_synth_set_route(&s, 0, ACID_ROUTE_DUO_S1);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, 0); // включаем слой 1 (тип 0)

    // Удерживаем ноту C2 (36) через BSP (канал 4 = синт 1) на слоте 0
    ev(ACID_MIDI_NOTE_ON, 4, 36, 100);
    render(TICK_SAMPLES);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
    float held_pitch = s.voice[0].pitch_log2;

    // Секвенсер синта 1:
    // шаг 0: D2 со SLIDE к шагу 5 (шаги 1..4 пустые, on == 1 + slide)
    // шаг 5: C3
    acid_seq_set_step(&q, 0, 0, 0, 1 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 5, 0 | ACID_SEQ_UP);
    acid_synth_use_seq(&s, &q);

    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ev(ACID_MIDI_CLOCK, 0, 0, 0); // шаг 0, тик 0: on == 1 + slide

    // Нота ушла во второй голос Duo (layer[0]), slot[0] остаётся на C2 и не скользит
    CHECK(s.voice[0].nheld == 1 && s.voice[2].nheld == 1);
    CHECK(s.duo_last_voice[0] == 1);
    CHECK(s.voice[2].gliding == 1);
    CHECK(s.voice[0].gliding == 0);
    CHECK(fabsf(s.voice[0].pitch_log2 - held_pitch) < 1e-5f);

    // Середина пути слайда: целевой голос скользит, удерживаемый держит высоту
    render(TICK_SAMPLES);
    ticks(14);
    CHECK(s.voice[2].gliding == 1);
    CHECK(s.voice[0].gliding == 0);
    CHECK(fabsf(s.voice[0].pitch_log2 - held_pitch) < 1e-5f);

    ev(ACID_MIDI_STOP, 0, 0, 0);
    ev(ACID_MIDI_NOTE_OFF, 4, 36, 0);
}

TEST(test_duo_seq_slide_on2_keeps_held_pitch)
{
    setup();
    acid_synth_set_route(&s, 0, ACID_ROUTE_DUO_S1);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, 0);

    // Удерживаем ноту C2 (36) через BSP на слоте 0
    ev(ACID_MIDI_NOTE_ON, 4, 36, 100);
    render(TICK_SAMPLES);
    CHECK(s.voice[0].nheld == 1 && s.voice[0].held[0] == 36);
    float held_pitch = s.voice[0].pitch_log2;

    // Секвенсер синта 1:
    // шаг 0: D2 со SLIDE к шагу 1 (та же нота D2)
    // шаг 1: D2 со SLIDE к шагу 5 (C3) - на шаге 1 note == old, генерируется on == 2 + slide
    // шаг 5: C3
    acid_seq_set_step(&q, 0, 0, 0, 1 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 1, 1 | ACID_SEQ_SLIDE);
    acid_seq_set_step(&q, 0, 0, 5, 0 | ACID_SEQ_UP);
    acid_synth_use_seq(&s, &q);

    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(7); // шаг 0 (6 тиков) и шаг 1, тик 0 (on == 2)

    CHECK(s.duo_last_voice[0] == 1);
    CHECK(s.voice[2].gliding == 1);
    CHECK(s.voice[0].gliding == 0);
    CHECK(fabsf(s.voice[0].pitch_log2 - held_pitch) < 1e-5f);

    ticks(10); // едем в слайде
    CHECK(s.voice[2].gliding == 1);
    CHECK(s.voice[0].gliding == 0);
    CHECK(fabsf(s.voice[0].pitch_log2 - held_pitch) < 1e-5f);

    ev(ACID_MIDI_STOP, 0, 0, 0);
    ev(ACID_MIDI_NOTE_OFF, 4, 36, 0);
}

TEST(test_lock_save_base_and_manual_edit)
{
    setup();
    acid_synth_set_knob(&s, 6, 2, 40);
    acid_seq_lock_t lock = {0, 2, 110};
    acid_synth_seq_locks(&s, 0, &lock, 1, 0);
    s.save = 0;
    acid_synth_set_knob(&s, 6, 2, 50);
    CHECK(s.save == 1);
    CHECK(s.lock_base[0][2] == 50);
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&s, blob, sizeof blob) == sizeof blob);
    acid_synth_seq_locks(&s, 0, NULL, 0, 1u << 2);
    CHECK(acid_synth_knob(&s, 6, 2) == 50);
    CHECK(acid_synth_import(&s, blob, sizeof blob));
    CHECK(acid_synth_knob(&s, 6, 2) == 50);
}

TEST(test_own_route_joins_running_transport)
{
    setup();
    acid_synth_use_seq(&s, &q);
    for (int k = 2; k < 4; k++) acid_seq_set_step(&q, k, 0, 0, k);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    acid_synth_seq_run(&s, 1, 1);
    ticks(8);
    for (int k = 0; k < 2; k++) {
        acid_synth_set_route(&s, k, ACID_ROUTE_OWN_TRACK);
        CHECK(q.t[k + 2].run == 1);
    }
    ticks(89); // следующий общий такт, первый тик собственных дорожек
    CHECK(s.voice[2].nheld == 1);
    CHECK(s.voice[3].nheld == 1);
    int step = q.t[2].step, tick = q.t[2].tick;
    acid_synth_set_route(&s, 0, ACID_ROUTE_OWN_TRACK);
    CHECK(q.t[2].step == step && q.t[2].tick == tick);
    ev(ACID_MIDI_STOP, 0, 0, 0);
    acid_synth_set_route(&s, 0, ACID_ROUTE_LAYER_S1);
    acid_synth_set_route(&s, 0, ACID_ROUTE_OWN_TRACK);
    CHECK(q.t[2].run == 0 && q.t[3].run == 0);
}

TEST(test_use_seq_clears_stale_sounding_and_locks)
{
    setup();
    acid_synth_use_seq(&s, &q);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_lock(&q, 0, 0, 0, 2, 110);
    acid_synth_set_knob(&s, 6, 2, 40);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    CHECK(q.t[0].sounding == 36 && q.t[0].locked_mask != 0);

    // Смена режима с переинициализацией синта не должна оставлять залипшую ноту и маску локов.
    acid_synth_init(&s, SR);
    acid_synth_use_seq(&s, &q);
    CHECK(q.t[0].sounding == -1 && q.t[0].locked_mask == 0);
    ev(ACID_MIDI_NOTE_ON, 4, 36, 100);
    render(TICK_SAMPLES * 2);
    ev(ACID_MIDI_NOTE_OFF, 4, 36, 0);
    render(TICK_SAMPLES * 4);
    CHECK(s.voice[0].nheld == 0);

    // Отключение секвенсера должно снимать активные локи и отпускать звучащую ноту секвенсера.
    setup();
    acid_synth_use_seq(&s, &q);
    acid_seq_set_step(&q, 0, 0, 0, 0 | ACID_SEQ_SLIDE);
    acid_seq_set_lock(&q, 0, 0, 0, 2, 110);
    acid_synth_set_knob(&s, 6, 2, 40);
    ev(ACID_MIDI_START, 0, 0, 0);
    acid_synth_seq_run(&s, 0, 1);
    ticks(1);
    acid_synth_use_seq(&s, NULL);
    CHECK(s.lock_mask[0] == 0 && acid_synth_knob(&s, 6, 2) == 40 && q.t[0].sounding == -1 && s.voice[0].nheld == 0);
}

TEST(test_user_knob_reads_lock_base)
{
    setup();
    acid_synth_set_knob(&s, 6, 2, 40);
    acid_seq_lock_t lock = {0, 2, 110};
    acid_synth_seq_locks(&s, 0, &lock, 1, 0);
    CHECK(acid_synth_user_knob(&s, 6, 2) == 40 && acid_synth_knob(&s, 6, 2) == 110);
    acid_synth_set_knob(&s, 6, 2, 55);
    CHECK(acid_synth_user_knob(&s, 6, 2) == 55);
}

int main(void)
{
    RUN(test_use_seq_clears_stale_sounding_and_locks);
    RUN(test_user_knob_reads_lock_base);
    RUN(test_own_route_joins_running_transport);
    RUN(test_lock_save_base_and_manual_edit);
    RUN(test_seq_plays_note);
    RUN(test_no_seq_no_notes);
    RUN(test_bsp_other_note_keeps_seq);
    RUN(test_stop_then_panel_play);
    RUN(test_panel_stop_releases);
    RUN(test_start_rewinds);
    RUN(test_same_note_seq_gate_keeps_bsp);
    RUN(test_same_note_bsp_release_keeps_seq);
    RUN(test_retrig_not_debounced);
    RUN(test_retrig_gate);
    RUN(test_slide_step_to_step);
    RUN(test_slide_ticks_speed);
    RUN(test_duo_seq_slide_keeps_held_pitch);
    RUN(test_duo_seq_slide_on2_keeps_held_pitch);
    RUN(test_seq_param_locks);
    RUN(test_seq_param_locks_with_mod);
    TEST_MAIN_END();
}

