#include "acid.h"
#include "acid_draw.h"
#include "acid_draw_page.h"
#include "acid_engine.h"
#include "acid_vfilt.h"
#include "acid_voice.h"
#include "test.h"

#include <math.h>
#include <string.h>

#define SR 48000.0f
#define BASS 4  // MIDI канал 5
#define SEQ2 5  // MIDI канал 6
#define FM2 11  // тип: модель Plaits 10, FM 2-op
#define BLK ACID_PLAITS_BLOCK

static acid_synth_t s;
static float buf[48000];
static float last; // последний отрендеренный сэмпл

static const uint8_t ENC[17] = {0, 10, 74, 71, 76, 77, 93, 73, 75, 114, 18, 19, 16, 17, 91, 79, 72};

static void live(void)
{
    acid_synth_init(&s, SR);
    acid_synth_notes_off(&s);
}

static void send(uint8_t type, uint8_t ch, uint8_t d1, uint8_t d2)
{
    acid_midi_event_t e = {.type = type, .ch = ch, .d1 = d1, .d2 = d2};
    acid_synth_midi(&s, &e);
}

static void on(uint8_t ch, uint8_t note, uint8_t vel) { send(ACID_MIDI_NOTE_ON, ch, note, vel); }
static void off(uint8_t ch, uint8_t note) { send(ACID_MIDI_NOTE_OFF, ch, note, 0); }
static void cc(int enc, int val) { send(ACID_MIDI_CC, 1, ENC[enc], (uint8_t)val); }
static void page(int p) { cc(1, p); } // значение энкодера 1 - номер страницы

static float rms(int n)
{
    acid_synth_render(&s, buf, (size_t)n);
    last = buf[n - 1];
    double sq = 0.0;
    for (int i = 0; i < n; i++) {
        sq += (double)buf[i] * buf[i];
    }
    return (float)sqrt(sq / n);
}

// Тип синтеза энкодером 2 на текущей странице синта, с ожиданием затухания и прихода.
static void type(int t)
{
    cc(2, t);
    rms(960);
}

static float slot_hz(int k)
{
    return exp2f(s.voice[k].pitch_log2);
}

TEST(test_slot_type_is_screen_value)
{
    type(3);
    CHECK(s.voice[0].type == 3);
    type(24);
    CHECK(s.voice[0].type == 24);
    type(ACID_TYPE_POLY_VA);
    CHECK(s.voice[0].type == ACID_TYPE_POLY_VA); // заглушка POLY VA допустима
    type(ACID_TYPE_POLY_EP);
    CHECK(s.voice[0].type == ACID_TYPE_POLY_EP);
    type(ACID_TYPE_OFF);
    CHECK(s.voice[0].type == ACID_TYPE_OFF); // OFF доступен и на V1
    type(ACID_TYPE_OFF + 1); // вне списка 0..29: игнор
    CHECK(s.voice[0].type == ACID_TYPE_OFF);
    type(127);
    CHECK(s.voice[0].type == ACID_TYPE_OFF);
    type(0);
    CHECK(s.voice[0].type == 0);
}

TEST(test_slot_defaults)
{
    live();
    CHECK(s.voice[0].type == 0);
    CHECK(s.voice[1].type == FM2);
}

TEST(test_slot_type_select)
{
    live();
    page(6);
    type(24);
    CHECK(s.voice[0].type == 24);
    type(FM2);
    CHECK(s.voice[0].type == FM2);
    type(0);
    CHECK(s.voice[0].type == 0);
    CHECK(s.voice[1].type == FM2); // другой синт не задет
}

TEST(test_slot_plaits_plays)
{
    live();
    page(6);
    type(FM2);
    CHECK(s.voice[0].type == FM2);
    cc(4, 0); // timbre 0: FM без модуляции, чистый синус
    on(BASS, 45, 100);
    rms(4800);
    CHECK(rms(48000) > 0.01f);
    int zc = 0;
    for (int i = 1; i < 48000; i++) {
        zc += (buf[i - 1] < 0.0f) != (buf[i] < 0.0f);
    }
    CHECK_NEAR(zc / 2.0f, 110.0f, 2.0f);
    off(BASS, 45);
    rms(48000);
    CHECK(rms(4800) < 1e-3f);
}

TEST(test_slot_plaits_level)
{
    // Plaits и 303 на умолчаниях звучат сопоставимо по громкости.
    live();
    on(BASS, 45, 100);
    rms(2400);
    float r303 = rms(24000);
    live();
    page(6);
    type(FM2);
    CHECK(s.voice[0].type == FM2);
    on(BASS, 45, 100);
    rms(2400);
    float rfm = rms(24000);
    CHECK(rfm > r303 * 0.5f && rfm < r303 * 2.0f);
}

// Рендер по блокам Plaits, бит 1 в mask[i] - триггер в блоке i.
static void trace_trigger(int blocks, int *lows, int *highs)
{
    *lows = *highs = 0;
    for (int b = 0; b < blocks; b++) {
        rms(BLK);
        if (s.voice[0].pp.trigger) {
            (*highs)++;
        } else {
            (*lows)++;
        }
    }
}

TEST(test_plaits_slot_retrigger)
{
    // Note off и note on в одном куске MIDI: триггер опускается и снова поднимается.
    live();
    page(6);
    type(FM2);
    on(BASS, 45, 100);
    rms(4800);
    off(BASS, 45);
    on(BASS, 47, 100);
    int lows, highs;
    trace_trigger(40, &lows, &highs);
    CHECK(lows >= 1);
    CHECK(highs >= 30);
    CHECK(s.voice[0].pp.trigger == 1);
}

TEST(test_plaits_slot_slide)
{
    live();
    page(6);
    type(FM2);
    on(BASS, 45, 100);
    rms(4800);
    on(BASS, 57, 100); // перекрытие: слайд без нового триггера
    int lows, highs;
    trace_trigger(40, &lows, &highs);
    CHECK(lows == 0);
    float hz = slot_hz(0);
    CHECK(hz > 111.0f && hz < 218.0f); // ещё ползёт
    rms(24000);
    CHECK_NEAR(slot_hz(0), 220.0f, 1.0f);
}

static float max_jump(int n)
{
    float prev = last;
    acid_synth_render(&s, buf, (size_t)n);
    last = buf[n - 1];
    float j = 0.0f;
    for (int i = 0; i < n; i++) {
        j = fabsf(buf[i] - prev) > j ? fabsf(buf[i] - prev) : j;
        prev = buf[i];
    }
    return j;
}

// Переход с текущего типа на t: скачки во время ухода и прихода не больше, чем в самих звуках.
static void check_switch(int t)
{
    rms(4800);
    float before = max_jump(960);
    cc(2, t);
    float during = max_jump(2 * 192 + 48);
    CHECK(s.voice[0].type == t);
    float after = max_jump(960);
    float ref = before > after ? before : after;
    CHECK(during < ref * 1.2f + 0.005f);
}

TEST(test_slot_type_switch_no_click)
{
    live();
    page(6);
    on(BASS, 45, 127);
    check_switch(FM2);
    check_switch(0); // и обратно, с Plaits на 303
}

TEST(test_slot_knob_memory)
{
    live();
    page(6);
    cc(3, 0); // 303: cutoff
    CHECK_NEAR(s.voice[0].cut_base, 60.0f, 0.1f);
    type(FM2);
    cc(3, 100); // Plaits: harmonics
    CHECK_NEAR(s.voice[0].pp.harmonics, 100 / 127.0f, 1e-4f);
    type(0);
    CHECK_NEAR(s.voice[0].cut_base, 60.0f, 0.1f);
    type(FM2);
    CHECK_NEAR(s.voice[0].pp.harmonics, 100 / 127.0f, 1e-4f);
    type(FM2 + 1); // эту модель не трогали: умолчания, а не ручки FM
    CHECK_NEAR(s.voice[0].pp.harmonics, 0.5f, 1e-6f);
    page(7);
    CHECK_NEAR(s.voice[1].pp.harmonics, 0.5f, 1e-6f); // синт 2 со своей памятью
}

// Смена типа не выполняется посреди рендера: уход ставит switch_pending, а type_switch идёт только в фазе событий.
TEST(test_slot_switch_pending_out_of_render)
{
    live();
    page(6);
    on(BASS, 45, 127);
    rms(960);
    cc(2, FM2);
    CHECK(s.voice[0].type == 0);
    CHECK(s.voice[0].fade > 0);
    CHECK(s.voice[0].switch_pending == 0);
    static acid_synth_src_t src;
    for (int i = 0; i < 3; i++) {
        acid_synth_render_src(&s, &src, ACID_SPLIT_MAX); // уход 192 сэмпла
    }
    CHECK(s.voice[0].type == 0); // старый тип ещё не сменён рендером
    CHECK(s.voice[0].fade == 0);
    CHECK(s.voice[0].switch_pending == 1);
    uint32_t now0 = s.voice[0].now;
    acid_synth_render_src(&s, &src, ACID_SPLIT_MAX);
    int zeros = 1;
    for (int i = 0; i < ACID_SPLIT_MAX; i++) {
        zeros &= src.y[i] == 0.0f;
    }
    CHECK(zeros); // пока висит смена, голос молчит
    CHECK(s.voice[0].type == 0);
    CHECK(s.voice[0].switch_pending == 1);
    CHECK(s.voice[0].now == now0 + ACID_SPLIT_MAX); // время голоса идёт
    acid_synth_flush_switches(&s);                 // фаза событий
    CHECK(s.voice[0].switch_pending == 0);
    CHECK(s.voice[0].type == FM2);
    CHECK(s.voice[0].fade == -192);
    for (int i = 0; i < 3; i++) {
        acid_synth_render_src(&s, &src, ACID_SPLIT_MAX); // приход нового типа
    }
    CHECK(s.voice[0].type == FM2);
    CHECK(s.voice[0].fade == 0);
    CHECK(s.voice[0].switch_pending == 0);
    acid_synth_render_slot(&s, 0, buf, 4800);
    double sq = 0.0;
    for (int i = 0; i < 4800; i++) {
        sq += (double)buf[i] * buf[i];
    }
    CHECK(sq > 0.01); // новый тип после прихода звучит
}

// Смена типа на ещё не сброшенный switch_pending: flush берёт последний выбранный тип, без лишнего ухода.
TEST(test_slot_switch_pending_retypes)
{
    live();
    page(6);
    on(BASS, 45, 127);
    rms(960);
    cc(2, FM2);
    static acid_synth_src_t src;
    for (int i = 0; i < 3; i++) {
        acid_synth_render_src(&s, &src, ACID_SPLIT_MAX);
    }
    CHECK(s.voice[0].switch_pending == 1);
    cc(2, 3); // передумали, пока смена висит
    CHECK(s.voice[0].type == 0);
    CHECK(s.voice[0].fade == 0);
    CHECK(s.voice[0].switch_pending == 1);
    acid_synth_flush_switches(&s);
    CHECK(s.voice[0].type == 3);
    CHECK(s.voice[0].switch_pending == 0);
    CHECK(s.voice[0].fade == -192);
}

// Ручка сразу после смены типа (тип ещё уходит) - выбранному типу, как на экране, а не уходящему.
TEST(test_slot_knob_during_switch)
{
    live();
    page(6);
    cc(3, 0); // 303: cutoff
    cc(2, FM2);
    cc(3, 100); // уже Plaits: harmonics
    CHECK(s.voice[0].type == 0);
    CHECK_NEAR(s.voice[0].cut_base, 60.0f, 0.1f); // 303 не тронут
    rms(960);
    CHECK(s.voice[0].type == FM2);
    CHECK_NEAR(s.voice[0].pp.harmonics, 100 / 127.0f, 1e-4f);
}

TEST(test_slot_plaits_page)
{
    live();
    page(6);
    type(FM2);
    acid_voice_t *v = &s.voice[0];
    cc(3, 127);
    CHECK_NEAR(v->pp.harmonics, 1.0f, 1e-6f);
    cc(4, 0);
    CHECK_NEAR(v->pp.timbre, 0.0f, 1e-6f);
    cc(5, 127);
    CHECK_NEAR(v->pp.morph, 1.0f, 1e-6f);
    cc(6, 0);
    CHECK_NEAR(v->pp.decay, 0.0f, 1e-6f);
    cc(7, 127);
    CHECK_NEAR(v->pp.lpg_colour, 1.0f, 1e-6f);
    cc(10, 0);
    CHECK_NEAR(v->pp.timbre_env, -1.0f, 1e-6f);
    cc(10, 64);
    CHECK_NEAR(v->pp.timbre_env, 0.0f, 1e-6f);
    cc(11, 127);
    CHECK_NEAR(v->pp.morph_env, 1.0f, 1e-6f);
    cc(12, 127);
    CHECK_NEAR(v->pp.fm_env, 1.0f, 1e-6f);

    cc(13, 127); // сильный accent: обычная нота заметно тише
    on(BASS, 45, 100);
    rms(BLK * 2);
    float normal = v->pp.level;
    off(BASS, 45);
    rms(4800);
    on(BASS, 45, 127);
    rms(BLK * 2);
    CHECK_NEAR(v->pp.level, 1.0f, 1e-6f);
    CHECK(normal < 0.5f);
    off(BASS, 45);
    rms(4800);

    cc(9, 76); // транспонирование +12
    cc(8, 0);   // самый быстрый глайд
    on(BASS, 45, 100);
    rms(480);
    CHECK_NEAR(slot_hz(0), 220.0f, 1.0f);
}

TEST(test_slot_idle_plaits_silent)
{
    // Молчащий синт Plaits даёт точные нули (и не тратит процессор).
    live();
    acid_synth_render_slot(&s, 1, buf, 4800);
    int zeros = 1;
    for (int i = 0; i < 4800; i++) {
        zeros &= buf[i] == 0.0f;
    }
    CHECK(zeros);
}

// После отпущенной ноты голос Plaits засыпает (не считается), какой бы ни была модель.
TEST(test_slot_plaits_sleeps_after_note)
{
    for (int t = 1; t <= ACID_PLAITS_MODELS; t++) {
        live();
        page(7);
        type(t);
        on(SEQ2, 48, 100);
        acid_synth_render_slot(&s, 1, buf, 4800);
        off(SEQ2, 48);
        for (int i = 0; i < 10; i++) {
            acid_synth_render_slot(&s, 1, buf, 48000); // 10 с хвоста
        }
        if (s.voice[1].idle < 400) { // IDLE_BLOCKS
            printf("  type %d: idle %d\n", t, s.voice[1].idle);
            CHECK(0);
        }
    }
}

// 303 после отпущенной ноты засыпает: выход ровно 0, осциллятор и фильтр не считаются; новая нота звучит.
TEST(test_slot_303_sleeps_after_note)
{
    live();
    on(BASS, 45, 100);
    rms(4800);
    off(BASS, 45);
    rms(48000);
    float ph = s.voice[0].osc.phase;
    float r = rms(4800);
    CHECK(r == 0.0f);
    CHECK(s.voice[0].osc.phase == ph);
    on(BASS, 45, 100);
    CHECK(rms(4800) > 0.01f);
}

TEST(test_slot_save_flag)
{
    live();
    CHECK(acid_synth_take_save(&s) == 0);
    page(6);
    cc(3, 10);
    rms(960);
    CHECK(acid_synth_take_save(&s) == 1); // любая ручка - пора записать, иначе правка теряется
    CHECK(acid_synth_take_save(&s) == 0);
    type(FM2);
    CHECK(acid_synth_take_save(&s) == 1);
    CHECK(acid_synth_take_save(&s) == 0);
    page(0);
    cc(2, 70); // микс
    CHECK(acid_synth_take_save(&s) == 1);
    acid_synth_set_knob(&s, 8, 3, 50); // панель, сцена
    CHECK(acid_synth_take_save(&s) == 1);
    page(6);
    cc(2, ACID_TYPE_OFF + 1); // тип вне списка: ничего не поменялось
    CHECK(acid_synth_take_save(&s) == 0);
}

TEST(test_slot_export_import)
{
    static acid_synth_t b;
    live();
    page(6);
    cc(3, 0);
    type(5);
    cc(4, 127);
    page(7);
    type(0);
    cc(4, 0);
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&s, blob, sizeof blob) == ACID_SYNTH_BLOB);

    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    CHECK(b.voice[0].type == 5);
    CHECK_NEAR(b.voice[0].pp.timbre, 1.0f, 1e-6f);
    CHECK(b.voice[1].type == 0);
    CHECK_NEAR(b.voice[1].res, 0.0f, 1e-6f);
    blob[0] ^= 0xFF; // чужой или битый blob не применяется
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 0);
}

// Ручки страницы 5 (слой тональности) уходят в blob и возвращаются; CC страницы 5 просит записи.
TEST(test_tonal_blob_roundtrip)
{
    static acid_synth_t b;
    live();
    acid_synth_take_save(&s);
    page(9);
    CHECK(acid_synth_take_save(&s) == 0);
    cc(2, 2);   // длина 2 такта
    CHECK(acid_synth_take_save(&s) == 1);
    cc(7, 3);   // дорийский
    cc(12, 70); // шаг 4 = +6
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&s, blob, sizeof blob) == ACID_SYNTH_BLOB);
    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    CHECK(b.tonal.len == 2);
    CHECK(b.tonal.scale == 3);
    CHECK(b.tonal.raw[3] == 6);
    CHECK(b.tonal.nsteps == 4); // не трогали - умолчание
}

// Blob прежней версии (магия AS5 1) не применяется.
TEST(test_blob_old_magic_rejected)
{
    static acid_synth_t b;
    live();
    static uint8_t blob[ACID_SYNTH_BLOB];
    acid_synth_export(&s, blob, sizeof blob);
    const uint8_t old[4] = {'A', 'S', '5', 1};
    memcpy(blob, old, sizeof old);
    acid_synth_init(&b, SR);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 0);
    // Старые размеры и магии v1..v12 отвергаются чисто.
    for (int ver = 1; ver <= 12; ver++) {
        static uint8_t oldbuf[ACID_SYNTH_BLOB];
        memset(oldbuf, 0, sizeof oldbuf);
        memcpy(oldbuf, "AS5", 3);
        oldbuf[3] = (uint8_t)ver;
        acid_synth_init(&b, SR);
        CHECK(acid_synth_import(&b, oldbuf, sizeof oldbuf) == 0);
        CHECK(acid_synth_import(&b, oldbuf, ACID_SYNTH_BLOB - 16 * ACID_KNOBS) == 0);
    }
}

TEST(test_slot_import_applies_type)
{
    // Сохранённый выбор применяется сразу при загрузке, и у синта 1 тоже.
    static uint8_t blob[ACID_SYNTH_BLOB];
    static acid_synth_t b;
    live();
    page(6);
    type(FM2);
    acid_synth_export(&s, blob, sizeof blob);
    acid_synth_init(&b, SR);
    CHECK(acid_synth_import(&b, blob, sizeof blob));
    CHECK(b.voice[0].type == FM2);
}

// Страницы без своих knob[] синтов (микс, ударка, тарелки, перкуссия, эффекты, Grids, чашка) - тоже в blob.
static const int PAGES_V5[] = {0, 1, 2, 3, 4, 5, 8, ACID_PAGE_GRIDS, ACID_PAGE_PETRI, ACID_PAGE_BUS};
#define NPAGES_V5 ((int)(sizeof PAGES_V5 / sizeof PAGES_V5[0]))

// Исполнительские ручки (статтер, фриз чашки, сбивка Grids сейчас) после перезагрузки не включаются сами.
static int performance_knob(int page, int enc)
{
    return (page == 8 && enc == 9) || (page == ACID_PAGE_PETRI && enc == 14) ||
           (page == ACID_PAGE_GRIDS && enc == DRM_FILL_NOW);
}

TEST(test_blob_v5_all_pages_roundtrip)
{
    static acid_synth_t b;
    live();
    acid_synth_set_knob(&s, 0, 1, 10);    // мастер
    acid_synth_set_knob(&s, 0, 13, 20);   // панорама синта 1
    acid_synth_set_knob(&s, 1, 1, 100);   // тон бочки
    acid_synth_set_knob(&s, 2, 10, 5);    // чувствительность тарелок
    acid_synth_set_knob(&s, 3, 2, 90);    // томы: тон
    acid_synth_set_knob(&s, 5, 1, 2);     // ковбелл: модель
    acid_synth_set_knob(&s, 8, 3, 77);    // посыл синта 1
    acid_synth_set_knob(&s, 8, 6, 3);     // время дилэя
    acid_synth_set_knob(&s, ACID_PAGE_GRIDS, DRM_X, 99);
    acid_synth_set_knob(&s, ACID_PAGE_GRIDS, DRM_ROLL, 55);
    acid_synth_set_knob(&s, ACID_PAGE_PETRI, 2, 30);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 1, 100); // V1 GAIN
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 2, 40);  // V1 PAN
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 3, 77);  // V1 DLY
    static uint8_t blob[ACID_SYNTH_BLOB];
    CHECK(acid_synth_export(&s, blob, sizeof blob) == ACID_SYNTH_BLOB);
    CHECK(blob[3] == 13);

    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    int same = 1;
    for (int i = 0; i < NPAGES_V5; i++) {
        for (int e = 1; e < ACID_KNOBS; e++) {
            if (acid_synth_knob(&b, PAGES_V5[i], e) != acid_synth_knob(&s, PAGES_V5[i], e)) {
                printf("  page %d enc %d: %d != %d\n", PAGES_V5[i], e, acid_synth_knob(&b, PAGES_V5[i], e),
                       acid_synth_knob(&s, PAGES_V5[i], e));
                same = 0;
            }
        }
    }
    CHECK(same);
    CHECK(acid_synth_knob(&b, 0, 1) == 10);
    CHECK_NEAR(b.master, s.master, 1e-6f);
    CHECK_NEAR(b.kick_tune, s.kick_tune, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.delay_send, s.voice[0].bus.delay_send, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.reverb_send, s.voice[0].bus.reverb_send, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.gain, s.voice[0].bus.gain, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.pan_l, s.voice[0].bus.pan_l, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.pan_r, s.voice[0].bus.pan_r, 1e-6f);
    CHECK(b.perc.inst[2].model == 2);
    CHECK(b.dl_time == 3);
    CHECK(b.drummer.knob[DRM_ROLL] == 55);
    CHECK(acid_synth_take_save(&b) == 0); // загрузка - не правка пользователя
}

TEST(test_blob_v5_skips_performance_knobs)
{
    static acid_synth_t b;
    live();
    acid_synth_set_knob(&s, 8, 9, 3);                 // статтер
    acid_synth_set_knob(&s, ACID_PAGE_PETRI, 14, 100); // фриз
    static uint8_t blob[ACID_SYNTH_BLOB];
    acid_synth_export(&s, blob, sizeof blob);
    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    for (int i = 0; i < NPAGES_V5; i++) {
        for (int e = 1; e < ACID_KNOBS; e++) {
            if (performance_knob(PAGES_V5[i], e)) {
                static acid_synth_t d;
                acid_synth_init(&d, SR);
                CHECK(acid_synth_knob(&b, PAGES_V5[i], e) == acid_synth_knob(&d, PAGES_V5[i], e));
            }
        }
    }
}

// Blob версии 4 (только синты, слои, тональность) применяется: прочие страницы - умолчания.
TEST(test_blob_v4_still_imports)
{
    static acid_synth_t b;
    live();
    page(6);
    type(FM2);
    acid_synth_set_knob(&s, 0, 1, 10);
    static uint8_t blob[ACID_SYNTH_BLOB];
    acid_synth_export(&s, blob, sizeof blob);
    for (int ver = 1; ver <= 12; ver++) {
        blob[3] = (uint8_t)ver;
        acid_synth_init(&b, SR);
        acid_synth_notes_off(&b);
        CHECK(acid_synth_import(&b, blob, sizeof blob) == 0); // v4..v12 отвергаются
    }
    blob[3] = 13;
    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    CHECK(b.voice[0].type == FM2);
    acid_synth_set_knob(&b, 0, 1, 90);
    CHECK(acid_synth_import(&b, blob, sizeof blob - 1) == 0);
    CHECK(acid_synth_knob(&b, 0, 1) == 90);
}

TEST(test_engine_registry)
{
    const acid_engine_ops_t *e = acid_engine_get(0);
    CHECK(e != NULL);
    CHECK(e->name != NULL && e->name[0] != '\0');
    CHECK(e->is_poly == 0);
    CHECK(e->uses_vfilt == 1);
    CHECK(e->cost_us_48k == ACID_303_COST_US);

    for (int m = 0; m < ACID_PLAITS_MODELS; m++) {
        e = acid_engine_get(1 + m);
        CHECK(e != NULL);
        CHECK(e->name != NULL && e->name[0] != '\0');
        CHECK(e->is_poly == 0);
        CHECK(e->uses_vfilt == 0);
        CHECK(e->cost_us_48k == PLAITS_COST_US[m]);
    }

    e = acid_engine_get(ACID_TYPE_PETRI);
    CHECK(e != NULL);
    CHECK(e->name != NULL && e->name[0] != '\0');
    CHECK(e->is_poly == 1);
    CHECK(e->uses_vfilt == 1);
    CHECK(e->cost_us_48k == PETRI_COST_US);

    e = acid_engine_get(ACID_TYPE_DRAW);
    CHECK(e != NULL);
    CHECK(e->name != NULL && e->name[0] != '\0');
    CHECK(e->is_poly == 0);
    CHECK(e->uses_vfilt == 1);
    CHECK(e->cost_us_48k == DRAW_COST_US);

    e = acid_engine_get(ACID_TYPE_POLY_VA);
    CHECK(e != NULL && e->name != NULL && e->is_poly == 1);
    CHECK(e->cost_us_48k == POLY_VA_COST_US);
    CHECK(e->init != NULL && e->set_rate != NULL && e->note_on != NULL && e->note_off != NULL);
    CHECK(e->set_param != NULL && e->render != NULL);
    {
        float out[32];
        acid_voice_ctl_t ctl = {0};
        for (int i = 0; i < 32; i++) out[i] = 1.0f;
        CHECK(e->render(NULL, &ctl, out, 32) == 0);
        for (int i = 0; i < 32; i++) CHECK(out[i] == 0.0f); // без состояния - тишина
    }
    e = acid_engine_get(ACID_TYPE_POLY_EP);
    CHECK(e != NULL && e->name != NULL && e->is_poly == 1);
    CHECK(e->cost_us_48k == POLY_EP_COST_US);
    CHECK(e->init != NULL && e->set_rate != NULL && e->note_on != NULL && e->note_off != NULL);
    CHECK(e->set_param != NULL && e->render != NULL);
    {
        float out[32];
        acid_voice_ctl_t ctl = {0};
        for (int i = 0; i < 32; i++) out[i] = 1.0f;
        CHECK(e->render(NULL, &ctl, out, 32) == 0);
        for (int i = 0; i < 32; i++) CHECK(out[i] == 0.0f); // без состояния - тишина
    }
    CHECK(acid_engine_get(ACID_TYPE_OFF) == NULL);
    CHECK(acid_engine_get(ACID_TYPES) == NULL);
    CHECK(acid_engine_get(ACID_TYPES + 1) == NULL);
    CHECK(acid_engine_get(-1) == NULL);
    CHECK(acid_engine_get(127) == NULL);
}

TEST(test_voice_chunk_matches_single_step)
{
    static acid_synth_t a, b;
    acid_synth_init(&a, SR);
    acid_synth_notes_off(&a);
    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    acid_midi_event_t ev = {.type = ACID_MIDI_NOTE_ON, .ch = BASS, .d1 = 45, .d2 = 110};
    acid_synth_midi(&a, &ev);
    acid_synth_midi(&b, &ev);

    static float warm_a[320], chunk[384], single[384];
    acid_voice_run(&a, &a.voice[0], warm_a, 320);
    for (int i = 0; i < 320; i++) {
        acid_voice_slot_tick(&b, &b.voice[0]);
        (void)acid_voice_next(&b, &b.voice[0], b.voice[0].nheld > 0);
    }

    acid_voice_run(&a, &a.voice[0], chunk, 384);
    for (int i = 0; i < 384; i++) {
        acid_voice_slot_tick(&b, &b.voice[0]);
        single[i] = acid_voice_next(&b, &b.voice[0], b.voice[0].nheld > 0);
    }

    double energy = 0.0;
    int finite = 1;
    int diff = 0;
    for (int i = 0; i < 384; i++) {
        finite &= isfinite(chunk[i]) != 0;
        energy += (double)chunk[i] * chunk[i];
        diff += chunk[i] != single[i];
    }
    CHECK(finite);
    CHECK(energy > 0.01);
    CHECK(diff == 0);
    CHECK(a.voice[0].now == b.voice[0].now);
}

// Симметричный voice[0..3]: шина каждого голоса по умолчанию и ручкам страницы BUS, REVERB_KNOBS = 8.
TEST(test_voice_bus_init_and_sync)
{
    live();
    for (int k = 0; k < ACID_VOICES; k++) {
        CHECK_NEAR(s.voice[k].bus.gain, 0.9f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.gain_s, 0.9f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.pan_l, 1.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.pan_r, 1.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.delay_send, 0.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.reverb_send, 64.0f / 127.0f, 1e-6f);
    }
    static const int def8[ACID_REVERB_KNOBS] = {64, 64, 64, 64, 64, 64, 50, 127};
    for (int e = 0; e < ACID_REVERB_KNOBS; e++) {
        CHECK(acid_synth_knob(&s, ACID_PAGE_REVERB, e + 1) == def8[e]);
    }

    // Ручки BUS: 4 голоса x (GAIN, PAN, DLY) пишут в voice[k].bus.
    for (int k = 0; k < ACID_VOICES; k++) {
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 1 + 3 * k, (uint8_t)(100 + 5 * k));
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 2 + 3 * k, 0);
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 3 + 3 * k, 127);
        float want_gain = (float)(100 + 5 * k) / 127.0f * 1.5f * 0.9f;
        CHECK_NEAR(s.voice[k].bus.gain, want_gain, 1e-5f);
        CHECK_NEAR(s.voice[k].bus.gain_s, want_gain, 1e-5f);
        CHECK_NEAR(s.voice[k].bus.pan_l, 1.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.pan_r, 0.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.pan_l_s, 1.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.pan_r_s, 0.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.delay_send, 1.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.delay_s, 1.0f, 1e-6f);
    }
    // Голоса независимы: нулевая громкость V1 не трогает V2..V4.
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 1, 0);
    CHECK_NEAR(s.voice[0].bus.gain, 0.0f, 1e-6f);
    CHECK_NEAR(s.voice[1].bus.gain, 105.0f / 127.0f * 1.5f * 0.9f, 1e-5f);
    CHECK_NEAR(s.voice[2].bus.gain, 110.0f / 127.0f * 1.5f * 0.9f, 1e-5f);
    CHECK_NEAR(s.voice[3].bus.gain, 115.0f / 127.0f * 1.5f * 0.9f, 1e-5f);
    // Старые ручки FX V3/V4 VOL и LYR HALF больше не меняют шины.
    float g2 = s.voice[2].bus.gain;
    s.auto_half[0] = 0;
    acid_synth_set_knob(&s, 8, 12, 0);
    acid_synth_set_knob(&s, 8, 13, 0);
    acid_synth_set_knob(&s, 8, 14, 127);
    CHECK_NEAR(s.voice[2].bus.gain, g2, 1e-6f);

    // REVERB_KNOBS = 8: отдельные посылы V1..V4, следом ударка, DECAY, DAMP, WIDTH.
    static const uint8_t rv[4] = {0, 32, 64, 127};
    for (int k = 0; k < 4; k++) {
        acid_synth_set_knob(&s, ACID_PAGE_REVERB, k + 1, rv[k]);
        CHECK_NEAR(s.voice[k].bus.reverb_send, rv[k] / 127.0f, 1e-6f);
        CHECK_NEAR(s.voice[k].bus.reverb_s, rv[k] / 127.0f, 1e-6f);
        CHECK(acid_synth_knob(&s, ACID_PAGE_REVERB, k + 1) == rv[k]);
    }
    acid_synth_set_knob(&s, ACID_PAGE_REVERB, 5, 100);
    acid_synth_set_knob(&s, ACID_PAGE_REVERB, 6, 70);
    acid_synth_set_knob(&s, ACID_PAGE_REVERB, 7, 80);
    acid_synth_set_knob(&s, ACID_PAGE_REVERB, 8, 40);
    CHECK_NEAR(s.rv_send_drums, 100.0f / 127.0f, 1e-6f);
    CHECK(acid_synth_knob(&s, ACID_PAGE_REVERB, 6) == 70 && acid_synth_knob(&s, ACID_PAGE_REVERB, 7) == 80 &&
          acid_synth_knob(&s, ACID_PAGE_REVERB, 8) == 40);
    acid_synth_set_knob(&s, ACID_PAGE_REVERB, 9, 99); // за пределами 8 ручек игнор
    CHECK(acid_synth_knob(&s, ACID_PAGE_REVERB, 9) == 0);
}

// Ручки MIX/FX и BUS правят одни поля шин voice[0..1].bus: парные ячейки raw идут вместе.
TEST(test_mix_fx_bus_raw_sync)
{
    live();
    // MIX -> BUS: громкость V1/V2 (enc 3/4), панорама V1/V2 (enc 13/14).
    acid_synth_set_knob(&s, 0, 3, 100);
    acid_synth_set_knob(&s, 0, 4, 90);
    acid_synth_set_knob(&s, 0, 13, 40);
    acid_synth_set_knob(&s, 0, 14, 50);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 1) == 100);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 4) == 90);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 2) == 40);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 5) == 50);
    CHECK_NEAR(s.voice[0].bus.gain, 100.0f / 127.0f * 1.5f * 0.9f, 1e-5f);
    // FX -> BUS: посыл дилэя V1/V2 (enc 3/4).
    acid_synth_set_knob(&s, 8, 3, 70);
    acid_synth_set_knob(&s, 8, 4, 80);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 3) == 70);
    CHECK(acid_synth_knob(&s, ACID_PAGE_BUS, 6) == 80);
    CHECK_NEAR(s.voice[0].bus.delay_send, 70.0f / 127.0f, 1e-6f);
    // BUS -> MIX/FX обратно.
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 1, 30);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 4, 35);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 2, 20);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 5, 25);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 3, 10);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 6, 15);
    CHECK(acid_synth_knob(&s, 0, 3) == 30 && acid_synth_knob(&s, 0, 4) == 35);
    CHECK(acid_synth_knob(&s, 0, 13) == 20 && acid_synth_knob(&s, 0, 14) == 25);
    CHECK(acid_synth_knob(&s, 8, 3) == 10 && acid_synth_knob(&s, 8, 4) == 15);
    CHECK_NEAR(s.voice[0].bus.gain, 30.0f / 127.0f * 1.5f * 0.9f, 1e-5f);
    CHECK_NEAR(s.voice[1].bus.delay_send, 15.0f / 127.0f, 1e-6f);

    // Оверлей модулятора не портит сохранённую пару: база остаётся в обоих raw.
    CHECK(acid_synth_mod_apply(&s, 0, 3, 120));
    CHECK(s.mod_base[0][3] == 30);
    CHECK(s.raw[0][3] == 120);
    CHECK(s.raw[ACID_PAGE_BUS][1] == 30);
    acid_synth_mod_release(&s, 0, 3);
    CHECK(s.raw[0][3] == 30 && s.raw[ACID_PAGE_BUS][1] == 30);
    CHECK(acid_synth_mod_apply(&s, ACID_PAGE_BUS, 3, 110));
    CHECK(s.mod_base[ACID_PAGE_BUS][3] == 10);
    CHECK(s.raw[ACID_PAGE_BUS][3] == 110);
    CHECK(s.raw[8][3] == 10);
    acid_synth_mod_release(&s, ACID_PAGE_BUS, 3);
    CHECK(s.raw[ACID_PAGE_BUS][3] == 10 && s.raw[8][3] == 10);

    // Экспорт/импорт сохраняет правки с MIX, FX и BUS и парные ячейки один в один.
    static acid_synth_t b;
    static uint8_t blob[ACID_SYNTH_BLOB];
    live();
    acid_synth_set_knob(&s, 0, 3, 111);
    acid_synth_set_knob(&s, 8, 4, 66);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 1, 44); // BUS поверх MIX
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 2, 33);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 6, 55); // BUS поверх FX
    acid_synth_set_knob(&s, 0, 14, 22);            // MIX поверх BUS
    acid_synth_set_knob(&s, 8, 3, 77);
    acid_synth_set_knob(&s, ACID_PAGE_BUS, 4, 88);
    CHECK(acid_synth_knob(&s, 0, 3) == 44 && acid_synth_knob(&s, ACID_PAGE_BUS, 1) == 44);
    CHECK(acid_synth_knob(&s, 0, 4) == 88 && acid_synth_knob(&s, ACID_PAGE_BUS, 4) == 88);
    CHECK(acid_synth_knob(&s, 0, 13) == 33 && acid_synth_knob(&s, ACID_PAGE_BUS, 2) == 33);
    CHECK(acid_synth_knob(&s, 0, 14) == 22 && acid_synth_knob(&s, ACID_PAGE_BUS, 5) == 22);
    CHECK(acid_synth_knob(&s, 8, 3) == 77 && acid_synth_knob(&s, ACID_PAGE_BUS, 3) == 77);
    CHECK(acid_synth_knob(&s, 8, 4) == 55 && acid_synth_knob(&s, ACID_PAGE_BUS, 6) == 55);
    CHECK(acid_synth_export(&s, blob, sizeof blob) == ACID_SYNTH_BLOB);
    acid_synth_init(&b, SR);
    acid_synth_notes_off(&b);
    CHECK(acid_synth_import(&b, blob, sizeof blob) == 1);
    static const int pair[6][4] = {
        {0, 3, ACID_PAGE_BUS, 1}, {0, 4, ACID_PAGE_BUS, 4},   {0, 13, ACID_PAGE_BUS, 2},
        {0, 14, ACID_PAGE_BUS, 5}, {8, 3, ACID_PAGE_BUS, 3},  {8, 4, ACID_PAGE_BUS, 6},
    };
    for (int i = 0; i < 6; i++) {
        int v = acid_synth_knob(&s, pair[i][0], pair[i][1]);
        CHECK(acid_synth_knob(&s, pair[i][2], pair[i][3]) == v);
        CHECK(acid_synth_knob(&b, pair[i][0], pair[i][1]) == v);
        CHECK(acid_synth_knob(&b, pair[i][2], pair[i][3]) == v);
    }
    CHECK_NEAR(b.voice[0].bus.gain, s.voice[0].bus.gain, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.pan_l, s.voice[0].bus.pan_l, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.pan_r, s.voice[0].bus.pan_r, 1e-6f);
    CHECK_NEAR(b.voice[0].bus.delay_send, s.voice[0].bus.delay_send, 1e-6f);
    CHECK_NEAR(b.voice[1].bus.gain, s.voice[1].bus.gain, 1e-6f);
    CHECK_NEAR(b.voice[1].bus.pan_l, s.voice[1].bus.pan_l, 1e-6f);
    CHECK_NEAR(b.voice[1].bus.delay_send, s.voice[1].bus.delay_send, 1e-6f);
}

// BUS-ручки реально слышны в миксе: громкость глушит голос, панорама уводит в канал (V1..V4).
TEST(test_bus_audio_mix)
{
    static float l[4800], r[4800];
    for (int v = 0; v < 4; v++) {
        int sp = v < 2 ? 6 + v : ACID_PAGE_LAYER1 + v - 2;
        int ch = v == 0 ? BASS : v == 1 ? SEQ2 : 4 + v; // каналы 5..8
        live();
        for (int k = 0; k < 4; k++) {
            int p = k < 2 ? 6 + k : ACID_PAGE_LAYER1 + k - 2;
            acid_synth_set_knob(&s, p, 1, 0);
            acid_synth_set_route(&s, k, ACID_ROUTE_OWN, k);
        }
        acid_synth_set_knob(&s, sp, 2, 100);
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 1 + 3 * v, 0); // Vk GAIN = 0 (снимок при clock_now 0)
        rms(960); // уход старых типов и приход 303
        CHECK(s.voice[v].type == 0);
        CHECK_NEAR(s.voice[v].bus.gain_s, 0.0f, 1e-6f);
        on((uint8_t)ch, 45, 120);
        acid_synth_render_lr(&s, l, r, 4800);
        double e = 0.0;
        for (int i = 0; i < 4800; i++) e += (double)l[i] * l[i] + (double)r[i] * r[i];
        CHECK(e < 1e-9);

        live();
        for (int k = 0; k < 4; k++) {
            int p = k < 2 ? 6 + k : ACID_PAGE_LAYER1 + k - 2;
            acid_synth_set_knob(&s, p, 1, 0);
            acid_synth_set_route(&s, k, ACID_ROUTE_OWN, k);
        }
        acid_synth_set_knob(&s, sp, 2, 100);
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 2 + 3 * v, 0); // Vk PAN влево
        rms(960);
        CHECK_NEAR(s.voice[v].bus.pan_r_s, 0.0f, 1e-6f);
        on((uint8_t)ch, 45, 120);
        acid_synth_render_lr(&s, l, r, 4800);
        double el = 0.0, er = 0.0;
        for (int i = 0; i < 4800; i++) {
            el += (double)l[i] * l[i];
            er += (double)r[i] * r[i];
        }
        CHECK(el > 0.01 && er < 1e-9);

        live();
        for (int k = 0; k < 4; k++) {
            int p = k < 2 ? 6 + k : ACID_PAGE_LAYER1 + k - 2;
            acid_synth_set_knob(&s, p, 1, 0);
            acid_synth_set_route(&s, k, ACID_ROUTE_OWN, k);
        }
        acid_synth_set_knob(&s, sp, 2, 100);
        acid_synth_set_knob(&s, ACID_PAGE_BUS, 2 + 3 * v, 127); // Vk PAN вправо
        rms(960);
        CHECK_NEAR(s.voice[v].bus.pan_l_s, 0.0f, 1e-6f);
        on((uint8_t)ch, 45, 120);
        acid_synth_render_lr(&s, l, r, 4800);
        el = er = 0.0;
        for (int i = 0; i < 4800; i++) {
            el += (double)l[i] * l[i];
            er += (double)r[i] * r[i];
        }
        CHECK(er > 0.01 && el < 1e-9);
    }
}

// OFF (29) доступен на всех V1..V4 и молчит; POLY VA/EP - заглушки, отдают тишину без мусора.
TEST(test_off_and_poly_stubs_silent)
{
    static float l[4800], r[4800];
    for (int v = 0; v < 4; v++) {
        int page = v < 2 ? 6 + v : ACID_PAGE_LAYER1 + v - 2;
        live();
        acid_synth_set_knob(&s, page, 1, ACID_TYPE_OFF);
        rms(960);
        CHECK(s.voice[v].type == ACID_TYPE_OFF);
        on((uint8_t)(v == 0 ? BASS : v == 1 ? SEQ2 : 4 + v), 45, 120); // каналы 5..8
        acid_synth_render_lr(&s, l, r, 4800);
        double e = 0.0;
        for (int i = 0; i < 4800; i++) e += (double)l[i] * l[i] + (double)r[i] * r[i];
        CHECK(e == 0.0);
    }
    // POLY VA звучит, POLY EP пока заглушка (этап 4c).
    for (int t = 0; t < 2; t++) {
        live();
        int type = t ? ACID_TYPE_POLY_EP : ACID_TYPE_POLY_VA;
        acid_synth_set_knob(&s, 6, 1, type);
        rms(960);
        CHECK(s.voice[0].type == type);
        on(BASS, 45, 120);
        acid_synth_render_lr(&s, l, r, 4800);
        double e = 0.0;
        for (int i = 0; i < 4800; i++) {
            CHECK(isfinite(l[i]) && isfinite(r[i]));
            e += (double)l[i] * l[i] + (double)r[i] * r[i];
        }
        CHECK(e > 1e-4); // оба нативных поли-движка звучат
    }
}

// Симметрия голосов: V3 и V4 (voice[2] и voice[3]) играют как самостоятельные 303 на своих дорожках.
TEST(test_voice_symmetric_render)
{
    live();
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1, 1, 0);
    acid_synth_set_knob(&s, ACID_PAGE_LAYER1 + 1, 1, 0);
    acid_synth_set_route(&s, 2, ACID_ROUTE_OWN, 2);
    acid_synth_set_route(&s, 3, ACID_ROUTE_OWN, 3);
    rms(960);
    CHECK(s.voice[2].type == 0 && s.voice[3].type == 0);
    on(6, 45, 100); // V3
    float r3 = rms(4800);
    CHECK(r3 > 0.005f);
    CHECK(s.voice[2].nheld == 1 && s.voice[0].nheld == 0 && s.voice[3].nheld == 0);
    off(6, 45);
    rms(4800);
    on(7, 52, 100); // V4
    float r4 = rms(4800);
    CHECK(r4 > 0.005f);
    CHECK(s.voice[3].nheld == 1 && s.voice[1].nheld == 0);
    off(7, 52);
    rms(4800);
}

// Тройное правило сна: пока резонанс ladder или вой перегруза активны, голос не обрывается в ноль.
TEST(test_voice_triple_sleep_filter_tail)
{
    live();
    acid_synth_set_knob(&s, 6, 3, 115);  // высокий, но затухающий резонанс 303
    acid_synth_set_knob(&s, 6, 2, 110);  // срез
    on(BASS, 45, 120);
    rms(4800);
    off(BASS, 45);
    for (int i = 0; i < 200 && s.voice[0].amp.value != 0.0f; i++) {
        rms(64);
    }
    CHECK(s.voice[0].amp.value == 0.0f); // движок замолчал
    CHECK(!acid_vfilt_ladder_quiet(&s.voice[0].flt, 1e-4f)); // но фильтр ещё звенит
    float prev = last;
    int nonzero = 0;
    float max_jump = 0.0f;
    for (int k = 0; k < 1000; k++) {
        acid_synth_render(&s, buf, 64);
        for (int i = 0; i < 64; i++) {
            if (buf[i] != 0.0f) {
                nonzero++;
            }
            float j = fabsf(buf[i] - prev);
            max_jump = j > max_jump ? j : max_jump;
            prev = buf[i];
        }
        if (acid_vfilt_ladder_quiet(&s.voice[0].flt, 1e-4f) && s.voice[0].amp.value == 0.0f && k > 2) {
            break;
        }
    }
    CHECK(nonzero > 0); // хвост фильтра не срезан сразу
    CHECK(max_jump < 0.5f); // без щелчка на стыке
    rms(4800);
    CHECK(rms(4800) == 0.0f); // после затухания голос спит
}

TEST(test_voice_triple_sleep_drive_tail)
{
    live();
    acid_synth_set_knob(&s, 6, 2, 100);
    acid_synth_set_knob(&s, 6, 13, 127); // перегруз
    acid_synth_set_knob(&s, 6, 15, 127); // вой
    on(BASS, 45, 120);
    rms(4800);
    off(BASS, 45);
    for (int i = 0; i < 300 && s.voice[0].amp.value != 0.0f; i++) {
        rms(64);
    }
    CHECK(s.voice[0].amp.value == 0.0f);
    CHECK(acid_drive_on(&s.voice[0].drv));
    CHECK(s.voice[0].drv.quiet < ACID_DRIVE_SLEEP); // перегруз ещё доживает вой
    float prev = last;
    int nonzero = 0;
    float max_jump = 0.0f;
    for (int k = 0; k < 1000; k++) {
        acid_synth_render(&s, buf, 64);
        for (int i = 0; i < 64; i++) {
            if (buf[i] != 0.0f) {
                nonzero++;
            }
            float j = fabsf(buf[i] - prev);
            max_jump = j > max_jump ? j : max_jump;
            prev = buf[i];
        }
        if (s.voice[0].drv.quiet == ACID_DRIVE_SLEEP && acid_vfilt_ladder_quiet(&s.voice[0].flt, 1e-4f)) {
            break;
        }
    }
    CHECK(nonzero > 0); // хвост воя перегруза не срезан
    CHECK(max_jump < 0.5f);
    rms(4800);
    CHECK(rms(4800) == 0.0f);
    CHECK(s.voice[0].drv.quiet == ACID_DRIVE_SLEEP);
}

// 303 с самовозбуждением лесенки на RES=127 и воем перегруза после отпускания ноты всё равно засыпает:
// VCA-хвост tail_gain спадает до нуля, перегруз получает точный ноль и досчитывает свои 0.5 с до сна.
TEST(test_voice_self_osc_drive_sleeps)
{
    live();
    acid_synth_set_knob(&s, 6, 3, 127);  // RES=127: лесенка сама звенит бесконечно
    acid_synth_set_knob(&s, 6, 13, 127); // DRIVE=127
    acid_synth_set_knob(&s, 6, 15, 127); // HOWL=127
    on(BASS, 45, 120);
    rms(4800);
    off(BASS, 45);
    acid_voice_t *v = &s.voice[0];
    int slept = 0;
    for (int i = 0; i < 40; i++) {
        rms(4800);
        if (v->tail_gain == 0.0f && v->drv.quiet == ACID_DRIVE_SLEEP) {
            slept = 1;
            break;
        }
    }
    CHECK(slept); // голос обязан уснуть даже при бесконечном самовозбуждении фильтра
    CHECK(v->tail_gain == 0.0f);
    CHECK(v->drv.quiet == ACID_DRIVE_SLEEP);
    CHECK(rms(4800) == 0.0f); // после сна выход ровно ноль
}

TEST(test_slot_draw_user_bank)
{
    live();
    static _Alignas(4) uint8_t page[ACID_DRAW_PAGE_SIZE];
    acid_draw_t d;
    acid_draw_init(&d);
    acid_draw_page_build(&d, page);
    acid_plaits_set_user_data(page);
    type(13);
    CHECK(s.voice[0].type == 13);
    on(BASS, 45, 100);
    float r = rms(4800);
    if (!(r > 0.005f)) {
        printf("    draw slot rms %f\n", r);
    }
    CHECK(r > 0.005f);
    off(BASS, 45);
    acid_plaits_set_user_data(NULL);
    acid_synth_init(&s, SR);
}

int main(void)
{
    RUN(test_slot_defaults);
    RUN(test_slot_type_is_screen_value);
    RUN(test_slot_type_select);
    RUN(test_slot_plaits_plays);
    RUN(test_slot_plaits_level);
    RUN(test_plaits_slot_retrigger);
    RUN(test_plaits_slot_slide);
    RUN(test_slot_type_switch_no_click);
    RUN(test_slot_knob_memory);
    RUN(test_slot_switch_pending_out_of_render);
    RUN(test_slot_switch_pending_retypes);
    RUN(test_slot_knob_during_switch);
    RUN(test_slot_plaits_page);
    RUN(test_slot_idle_plaits_silent);
    RUN(test_slot_plaits_sleeps_after_note);
    RUN(test_slot_303_sleeps_after_note);
    RUN(test_slot_save_flag);
    RUN(test_engine_registry);
    RUN(test_voice_chunk_matches_single_step);
    RUN(test_voice_bus_init_and_sync);
    RUN(test_mix_fx_bus_raw_sync);
    RUN(test_bus_audio_mix);
    RUN(test_off_and_poly_stubs_silent);
    RUN(test_voice_symmetric_render);
    RUN(test_voice_triple_sleep_filter_tail);
    RUN(test_voice_triple_sleep_drive_tail);
    RUN(test_voice_self_osc_drive_sleeps);
    RUN(test_slot_draw_user_bank);
    RUN(test_slot_export_import);
    RUN(test_tonal_blob_roundtrip);
    RUN(test_blob_old_magic_rejected);
    RUN(test_slot_import_applies_type);
    RUN(test_blob_v5_all_pages_roundtrip);
    RUN(test_blob_v5_skips_performance_knobs);
    RUN(test_blob_v4_still_imports);
    TEST_MAIN_END();
}
