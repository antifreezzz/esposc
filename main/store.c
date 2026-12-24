#include "store.h"

#include <stdlib.h>
#include <string.h>

#include "acid_custom.h"
#include "acid_draw.h"
#include "acid_wt.h"
#include "acid_dseq.h"
#include "acid_mod.h"
#include "acid_scene.h"
#include "acid_seq.h"
#include "acid_synth.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "pl_grids.h"

#define NS "acid"
#define MAX3(a, b, c) ((a) > (b) ? ((a) > (c) ? (a) : (c)) : ((b) > (c) ? (b) : (c)))
#define BLOB_MAX MAX3(MAX3(ACID_SYNTH_BLOB, ACID_CUSTOM_BLOB, ACID_SCENE_BLOB), MAX3(ACID_SEQ_BLOB, ACID_MOD_BLOB, PL_GRIDS_BLOB), MAX3(ACID_DSEQ_BLOB, ACID_DRAW_BLOB, ACID_WT_BLOB))
#define ALIGN4(n) (((n) + 3u) & ~3u)

static const char *TAG = "store";

typedef struct {
    const char *key;
    uint8_t *buf;
    size_t cap;
    size_t len;
    int dirty;
} slot_t;

// Ключ без слота store_save молча не пишет: каждый ключ store.h - здесь. Буферы выделяются в PSRAM при старте.
static slot_t s_slots[] = {
    {.key = STORE_KNOBS, .cap = ACID_SYNTH_BLOB},
    {.key = STORE_CUSTOM, .cap = ACID_CUSTOM_BLOB},
    {.key = STORE_SCENES, .cap = ACID_SCENE_BLOB},
    {.key = STORE_SEQ, .cap = ACID_SEQ_BLOB},
    {.key = STORE_MOD, .cap = ACID_MOD_BLOB},
    {.key = STORE_MODE, .cap = 16},
    {.key = STORE_GRIDS, .cap = PL_GRIDS_BLOB},
    {.key = STORE_DSEQ, .cap = ACID_DSEQ_BLOB},
    {.key = STORE_DRAW, .cap = ACID_DRAW_BLOB},
    {.key = STORE_WT, .cap = ACID_WT_BLOB},
};
#define NSLOTS ((int)(sizeof s_slots / sizeof s_slots[0]))

static uint8_t *s_copy;
static TaskHandle_t s_task;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static slot_t *slot_of(const char *key)
{
    for (int i = 0; i < NSLOTS; i++) {
        if (strcmp(s_slots[i].key, key) == 0) {
            return &s_slots[i];
        }
    }
    return NULL;
}

static void log_nvs_usage(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, "nvs");
    nvs_stats_t stats;
    if (part && nvs_get_stats("nvs", &stats) == ESP_OK) {
        ESP_LOGI(TAG, "NVS %u KiB at 0x%lx, entries used %u, free %u", (unsigned)(part->size / 1024),
                 (unsigned long)part->address, (unsigned)stats.used_entries, (unsigned)stats.free_entries);
        if (part->size < 128 * 1024) ESP_LOGW(TAG, "old layout, update partition table via COM for 128 KiB NVS");
    }
}

static void write_one(const char *key, const uint8_t *buf, size_t len)
{
    int64_t t0 = esp_timer_get_time();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, key, buf, len);
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    int64_t dt = esp_timer_get_time() - t0;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "%s saved, %lld us", key, dt);
    } else {
        ESP_LOGW(TAG, "%s save failed: %s", key, esp_err_to_name(err));
        if (err == ESP_ERR_NVS_NOT_ENOUGH_SPACE) log_nvs_usage();
    }
}

static void store_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (int i = 0; i < NSLOTS; i++) {
            taskENTER_CRITICAL(&s_lock);
            int dirty = s_slots[i].dirty;
            size_t len = s_slots[i].len;
            if (dirty) {
                memcpy(s_copy, s_slots[i].buf, len);
                s_slots[i].dirty = 0;
            }
            taskEXIT_CRITICAL(&s_lock);
            if (dirty) {
                write_one(s_slots[i].key, s_copy, len);
            }
        }
    }
}

esp_err_t store_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }
    log_nvs_usage();
    // Холодные буферы NVS переносим в PSRAM, освобождая внутреннюю DRAM для кэша и горячих таблиц.
    size_t total = ALIGN4(BLOB_MAX);
    for (int i = 0; i < NSLOTS; i++) {
        total += ALIGN4(s_slots[i].cap);
    }
    uint8_t *slab = heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!slab) {
        slab = malloc(total);
    }
    if (!slab) {
        return ESP_ERR_NO_MEM;
    }
    size_t off = 0;
    s_copy = slab;
    off += ALIGN4(BLOB_MAX);
    for (int i = 0; i < NSLOTS; i++) {
        s_slots[i].buf = slab + off;
        off += ALIGN4(s_slots[i].cap);
    }
    xTaskCreatePinnedToCore(store_task, "store", 3072, NULL, 1, &s_task, 0);
    return ESP_OK;
}

size_t store_load(const char *key, void *buf, size_t cap)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        return 0;
    }
    size_t len = cap;
    esp_err_t err = nvs_get_blob(h, key, buf, &len);
    nvs_close(h);
    return err == ESP_OK ? len : 0;
}

void store_save(const char *key, const void *buf, size_t len)
{
    slot_t *sl = slot_of(key);
    if (!sl || !sl->buf || !s_copy || len > sl->cap) {
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    memcpy(sl->buf, buf, len);
    sl->len = len;
    sl->dirty = 1;
    taskEXIT_CRITICAL(&s_lock);
    xTaskNotifyGive(s_task);
}
