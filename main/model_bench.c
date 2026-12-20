// Стенд цены голосов (сборка -DESPOSC_MODEL_BENCH=1, каталог build-modelbench): без звука, по кругу считает
// каждую модель Plaits, голос 303 через слот синта, перевод в PCM и ревёрб. В логе - мкс на блок 2 мс (96 сэмплов).
// Замер без соседей по кэшу: годится сравнивать прошивки между собой, итог проверять стендом build-stress.
#include <math.h>
#include <stdio.h>

#include "acid.h"
#include "acid_mem.h"
#include "acid_reverb.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SR 48000
#define BLOCK 96
#define SECONDS 1
#define CPU_MHZ 240

static const char *TAG = "bench";
static acid_synth_t s_synth;

static uint32_t us_per_block(uint64_t cycles, int samples)
{
    return (uint32_t)(cycles * BLOCK / samples / CPU_MHZ);
}

// Модель напрямую: нота A1, гейт 125 мс через 125 мс, ручки посередине.
static uint32_t bench_model(acid_plaits_t *p, int model)
{
    static float out[ACID_PLAITS_BLOCK];
    acid_plaits_params_t pp = {
        .model = model, .note = 45.0f, .harmonics = 0.5f, .timbre = 0.5f, .morph = 0.5f,
        .decay = 0.5f, .lpg_colour = 0.5f,
    };
    acid_plaits_init(p);
    uint64_t cycles = 0;
    int n = SR * SECONDS;
    for (int i = 0; i + ACID_PLAITS_BLOCK <= n; i += ACID_PLAITS_BLOCK) {
        pp.trigger = (i % 12000) < 6000;
        pp.level = (float)pp.trigger;
        uint32_t t = esp_cpu_get_cycle_count();
        acid_plaits_render(p, &pp, out, ACID_PLAITS_BLOCK);
        cycles += esp_cpu_get_cycle_count() - t;
    }
    return us_per_block(cycles, n);
}

// Слот синта 1 целиком (тип type, 0 - 303): нота держится, новая каждые 125 мс.
static uint32_t bench_slot_n(int type, int drive, int chord_n)
{
    static float out[32];
    static const uint8_t chord[6] = {45, 48, 52, 55, 57, 60};
    acid_synth_init(&s_synth, (float)SR);
    acid_synth_notes_off(&s_synth);
    acid_synth_set_knob(&s_synth, 6, 1, type); // индекс ручки с 0: энкодер 2
    acid_synth_set_knob(&s_synth, 6, 13, drive); // энкодер 14
    for (int i = 0; i < 30; i++) {
        acid_synth_flush_switches(&s_synth);
        acid_synth_render_slot(&s_synth, 0, out, 32); // смена типа: уход и приход
    }
    uint64_t cycles = 0;
    int n = SR * SECONDS;
    for (int i = 0; i + 32 <= n; i += 32) {
        if (i % 6000 < 32) {
            if (chord_n <= 1) {
                acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch = 4, .d1 = (uint8_t)(33 + (i / 6000) % 12), .d2 = 100};
                acid_synth_midi(&s_synth, &e);
            } else {
                for (int k = 0; k < chord_n && k < 6; k++) {
                    acid_midi_event_t e = {.type = ACID_MIDI_NOTE_ON, .ch = 4, .d1 = chord[k], .d2 = 100};
                    acid_synth_midi(&s_synth, &e);
                }
            }
        }
        acid_synth_flush_switches(&s_synth);
        uint32_t t = esp_cpu_get_cycle_count();
        acid_synth_render_slot(&s_synth, 0, out, 32);
        cycles += esp_cpu_get_cycle_count() - t;
    }
    return us_per_block(cycles, n);
}

static uint32_t bench_slot(int type, int drive)
{
    return bench_slot_n(type, drive, 1);
}

static uint32_t bench_pcm(void)
{
    static float l[BLOCK], r[BLOCK];
    static int16_t pcm[BLOCK * 2];
    for (int i = 0; i < BLOCK; i++) {
        l[i] = (float)(i - 48) / 50.0f; // и срез по краям тоже
        r[i] = -l[i] * 0.37f;
    }
    uint64_t cycles = 0;
    for (int i = 0; i < 2000; i++) {
        uint32_t t = esp_cpu_get_cycle_count();
        acid_pcm_lr_to_s16(l, r, pcm, BLOCK);
        cycles += esp_cpu_get_cycle_count() - t;
    }
    return (uint32_t)(cycles / 2000 / CPU_MHZ);
}

// Ревёрб кусками по 32 сэмпла: удар шума 50 мс раз в 250 мс, длинный хвост - не спит. Память - из кучи, как в синте.
static uint32_t bench_reverb(void)
{
    static acid_reverb_t rv;
    static float *mem;
    static float send[32], wl[32], wr[32];
    if (!mem) {
        mem = acid_mem_big(ACID_REVERB_MEM * sizeof *mem, 1);
    }
    acid_reverb_init(&rv, mem);
    acid_reverb_set(&rv, 110, 40);
    uint64_t cycles = 0;
    uint32_t rnd = 1;
    int n = SR * SECONDS;
    for (int i = 0; i + 32 <= n; i += 32) {
        for (int k = 0; k < 32; k++) {
            rnd = rnd * 1664525u + 1013904223u;
            send[k] = i % 12000 < 2400 ? (float)(int32_t)rnd * (1.0f / 2147483648.0f) : 0.0f;
        }
        uint32_t t = esp_cpu_get_cycle_count();
        acid_reverb_run(&rv, send, wl, wr, 32);
        cycles += esp_cpu_get_cycle_count() - t;
    }
    return us_per_block(cycles, n);
}

// Проверка быстрых замен на кремнии: recip0.s/rsqrt0.s/floor.s живут только в сборке под S3, на ПК их нет.
// Один прогон на старте стенда: 1/x и 1/sqrt(x) по всему ходу (плюс минус и отрицательные), PCM против lrintf.
static void silicon_check(void)
{
    float wr_acid = 0.0f, wr_plaits = 0.0f, ws = 0.0f;
    for (int i = 0; i <= 4000; i++) {
        float x = 1e-4f * powf(10.0f, (float)i / 1000.0f); // 1e-4 .. 1e4
        float e = fabsf(acid_rcp(x) * x - 1.0f);
        wr_acid = e > wr_acid ? e : wr_acid;
        e = fabsf(acid_rcp(-x) * -x - 1.0f);
        wr_acid = e > wr_acid ? e : wr_acid;
        e = fabsf(acid_plaits_test_rcp(x) * x - 1.0f);
        wr_plaits = e > wr_plaits ? e : wr_plaits;
        e = fabsf(acid_plaits_test_rcp(-x) * -x - 1.0f);
        wr_plaits = e > wr_plaits ? e : wr_plaits;
        e = fabsf(acid_plaits_test_rsqrt(x) * sqrtf(x) - 1.0f);
        ws = e > ws ? e : ws;
    }
    // floor.s в acid_exp2: целая часть обязана совпасть с формулой (int)x плюс поправка (это же значение
    // зашито в эталонный звук реверба и ударки).
    float we = 0.0f;
    for (float x = -20.0f; x <= 20.0f; x += 0.013f) {
        int i = (int)x;
        i -= x < (float)i;
        float f = x - (float)i;
        float m = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
        union {
            float f;
            int32_t i;
        } u = {m};
        u.i += i * (1 << 23);
        we = fmaxf(we, fabsf(acid_exp2(x) / u.f - 1.0f));
    }
    static const float edge[] = {-1.2f, -1.0f, -0.5f, -0.0001f, 0.0f, 0.0001f, 0.5f, 1.0f, 1.2f};
    int pcm_bad = 0;
    for (int i = 0; i < (int)(sizeof edge / sizeof *edge); i++) {
        float l[1] = {edge[i]}, r[1] = {edge[i]};
        int16_t o[2];
        acid_pcm_lr_to_s16(l, r, o, 1);
        float c = edge[i] > 1.0f ? 1.0f : edge[i] < -1.0f ? -1.0f : edge[i];
        int16_t want = (int16_t)lrintf(c * 32767.0f);
        pcm_bad += o[0] != want || o[1] != want;
    }
    for (int k = -2000; k <= 2000; k++) { // половины ступени: округление к чётному
        float v = ((float)k + 0.5f) / 32767.0f;
        float l[1] = {v}, r[1] = {-v};
        int16_t o[2];
        acid_pcm_lr_to_s16(l, r, o, 1);
        int16_t want_l = (int16_t)lrintf(v * 32767.0f), want_r = (int16_t)lrintf(-v * 32767.0f);
        pcm_bad += o[0] != want_l || o[1] != want_r;
    }
    if (wr_acid < 1e-6f && wr_plaits < 1e-6f && ws < 1e-6f && we < 1e-6f && pcm_bad == 0) {
        ESP_LOGI(TAG, "SILICON CHECK PASS rcp %.2e %.2e rsqrt %.2e exp2 %.2e pcm %d bad", (double)wr_acid,
                 (double)wr_plaits, (double)ws, (double)we, pcm_bad);
    } else {
        ESP_LOGE(TAG, "SILICON CHECK FAIL rcp %.2e %.2e rsqrt %.2e exp2 %.2e pcm %d bad", (double)wr_acid,
                 (double)wr_plaits, (double)ws, (double)we, pcm_bad);
    }
}

static void bench_task(void *arg)
{
    (void)arg;
    acid_plaits_t *p = acid_plaits_create();
    silicon_check();
    for (int pass = 0;; pass++) {
        char line[200];
        int n = 0;
        for (int m = 0; m < ACID_PLAITS_MODELS; m++) {
            n += snprintf(line + n, sizeof line - n, " %lu", (unsigned long)bench_model(p, m));
            vTaskDelay(1);
        }
        ESP_LOGI(TAG, "pass %d plaits us/block, models 0-23:%s", pass, line);
        uint32_t v303 = bench_slot(0, 0);
        vTaskDelay(1);
        uint32_t v303d = bench_slot(0, 100);
        vTaskDelay(1);
        uint32_t fm = bench_slot(11, 0);
        vTaskDelay(1);
        uint32_t petri = bench_slot(ACID_TYPE_PETRI, 0);
        vTaskDelay(1);
        uint32_t draw = bench_slot(ACID_TYPE_DRAW, 0);
        vTaskDelay(1);
        uint32_t pva1 = bench_slot_n(ACID_TYPE_POLY_VA, 0, 1);
        vTaskDelay(1);
        uint32_t pva6 = bench_slot_n(ACID_TYPE_POLY_VA, 0, 6);
        vTaskDelay(1);
        uint32_t pep1 = bench_slot_n(ACID_TYPE_POLY_EP, 0, 1);
        vTaskDelay(1);
        uint32_t pep6 = bench_slot_n(ACID_TYPE_POLY_EP, 0, 6);
        vTaskDelay(1);
        ESP_LOGI(TAG, "pass %d slot us/block: 303 %lu, 303+drive %lu, fm2 slot %lu; pcm %lu; reverb %lu", pass,
                 (unsigned long)v303, (unsigned long)v303d, (unsigned long)fm, (unsigned long)bench_pcm(),
                 (unsigned long)bench_reverb());
        ESP_LOGI(TAG, "pass %d new engines us/block: petri %lu, draw %lu, pva 1v %lu 6v %lu, pep 1v %lu 6v %lu", pass,
                 (unsigned long)petri, (unsigned long)draw, (unsigned long)pva1, (unsigned long)pva6,
                 (unsigned long)pep1, (unsigned long)pep6);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void model_bench_start(void)
{
    xTaskCreatePinnedToCore(bench_task, "bench", 8192, NULL, 6, NULL, 1);
}
