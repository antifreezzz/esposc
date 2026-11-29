#include "petri_task.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "link.h"
#include "petri_knobs.h"

#define TAG "petri"
#define FRAME_MS 50
#define IDLE_MS 200  // нет PETRI: проверяем реже
#define RETRY_MS 2000 // не хватило внутренней RAM: пробуем снова
#define WARMUP 600   // шагов до первой таблицы: на экране сразу живая структура
#define DROP_R 2.0f

typedef struct {
    float x, y;
} drop_t;

static const pl_model_t *s_model;
static petri_t *volatile s_dish;
static QueueHandle_t s_drops;
static volatile uint32_t s_frames;
static volatile int s_no_ram;

void petri_task_drop(float x, float y)
{
    drop_t d = {x, y};
    if (s_drops) {
        xQueueSend(s_drops, &d, 0);
    }
}

const petri_t *petri_task_dish(void)
{
    return s_dish;
}

int petri_task_no_ram(void)
{
    return s_no_ram;
}

uint32_t petri_task_frames(void)
{
    return s_frames;
}

// Одна сетка u (18,4 КБ) берётся до буферов экрана: после них во внутренней RAM не остаётся
// двух кусков по 18,4 КБ (largest 31,7 КБ). Вторая сетка, struct и dk выделяются при первом PETRI.
static int16_t *s_res_u;

int petri_task_reserve(void)
{
    if (s_res_u) {
        return 1;
    }
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const size_t nn = PETRI_N * PETRI_N;
    int16_t *u = heap_caps_malloc(nn * 2, caps);
    if (!u) {
        ESP_LOGE(TAG, "no internal RAM to reserve the dish grid");
        return 0;
    }
    s_res_u = u;
    ESP_LOGI(TAG, "dish grid reserved; internal free %u, largest %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return 1;
}

// Только до старта задачи (аварийный вход в OTA на загрузке): после старта сетка принадлежит чашке.
void petri_task_release(void)
{
    heap_caps_free(s_res_u);
    s_res_u = NULL;
}

static petri_t *alloc_dish(void)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const size_t nn = PETRI_N * PETRI_N;
    // Сначала большой кусок (сетка v), потом мелкие: иначе мелкие разбирают единственный блок 31,7 КБ.
    int16_t *v = heap_caps_malloc(nn * 2, caps);
    int8_t *dk = heap_caps_malloc(nn, caps);
    petri_t *p = heap_caps_malloc(sizeof *p, caps);
    int16_t *u = s_res_u ? s_res_u : heap_caps_malloc(nn * 2, caps);
    if (!(p && u && v && dk)) {
        ESP_LOGE(TAG, "no internal RAM for the dish: p %p u %p v %p dk %p", (void *)p, (void *)u, (void *)v,
                 (void *)dk);
        heap_caps_free(p);
        heap_caps_free(v);
        heap_caps_free(dk);
        if (!s_res_u) {
            heap_caps_free(u);
        }
        return NULL;
    }
    petri_bind(p, u, v, dk);
    petri_init(p, esp_random());
    for (int s = 0; s < WARMUP; s++) {
        petri_step(p);
        if (s % 20 == 19) {
            vTaskDelay(1); // разгон ~3 с: не держим ядро интерфейса
        }
    }
    ESP_LOGI(TAG, "dish ready; internal RAM free %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return p;
}

static void task(void *arg)
{
    (void)arg;
    static petri_knobs_t knobs;
    static int16_t tab[PETRI_TABLE];
    static int8_t mods[PETRI_MODS];
    static uint8_t out[4][PL_PETRI_PART_MAX];
    static size_t len[4];
    petri_knobs_init(&knobs);
    uint8_t seq = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        int on = s_model->have && pl_petri_synth(s_model->raw) >= 0;
        if (!on) {
            vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
            wake = xTaskGetTickCount();
            continue;
        }
        if (!s_dish) {
            s_dish = alloc_dish();
            s_no_ram = !s_dish;
            if (!s_dish) {
                vTaskDelay(pdMS_TO_TICKS(RETRY_MS)); // синт пока играет зашитые таблицы
                continue;
            }
            wake = xTaskGetTickCount();
        }
        petri_t *p = s_dish;
        petri_knobs_apply(p, &knobs, s_model->raw);
        drop_t d;
        while (xQueueReceive(s_drops, &d, 0) == pdTRUE) {
            petri_drop(p, d.x, d.y, DROP_R);
        }
        int64_t ft0 = esp_timer_get_time();
        petri_frame(p, knobs.steps);
        int64_t fdt = esp_timer_get_time() - ft0;
        static int64_t ft_sum, ft_max;
        static int ft_n;
        ft_sum += fdt;
        ft_max = fdt > ft_max ? fdt : ft_max;
        if (++ft_n >= 200) {
            ESP_LOGI(TAG, "petri 10 s: frame mean %lld worst %lld us; steps %d; internal free %u, largest %u",
                     ft_sum / ft_n, ft_max, knobs.steps, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            ft_sum = ft_max = ft_n = 0;
        }
        petri_capture(p, tab, mods);
        pl_petri_split(tab, mods, p->jumps, seq++, out, len);
        link_petri(out, len);
        s_frames++;
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS)); // не успели за 50 мс - кадр реже, звук не ломается
    }
}

void petri_task_start(const pl_model_t *m)
{
    s_model = m;
    s_drops = xQueueCreate(16, sizeof(drop_t));
    // Ядро 1 с LVGL, приоритет ниже его (4): интерфейс вытесняет чашку.
    xTaskCreatePinnedToCore(task, "petri", 4096, NULL, 1, NULL, 1);
}
