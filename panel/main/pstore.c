#include "pstore.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"

#define PATCH_AREA_OFF 0x000000u
#define PATCH_SLOT_STRIDE 0x001000u
#define PROJ_AREA_OFF 0x010000u
#define PROJ_SLOT_STRIDE 0x010000u
#define KIT_AREA_OFF 0x110000u
#define KIT_SLOT_STRIDE 0x001000u

static const char *TAG = "pstore";
static const esp_partition_t *s_part;
static pl_proj_blob_t *s_stage; // подготовка записи и снимок живого состояния
static pl_proj_blob_t *s_load;  // слот для загрузки: его читает дозированная отправка в синт
static pl_proj_blob_t *s_check; // сравнение с живым состоянием, чтобы не рвать идущую загрузку
static uint8_t s_patch_used[PL_PATCH_SLOTS];
static uint8_t s_patch_type[PL_PATCH_SLOTS];
static uint8_t s_proj_used[PL_PROJ_SLOTS];
static uint8_t s_proj_bpm[PL_PROJ_SLOTS];
static uint8_t s_kit_used[PL_KIT_SLOTS];
static uint8_t s_kit_models[PL_KIT_SLOTS][3];
static uint32_t s_rev;

static size_t align_sector(size_t n)
{
    return (n + 0xFFFu) & ~0xFFFu;
}

void pstore_init(void)
{
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x41, "pstore");
    if (!s_part) {
        ESP_LOGE(TAG, "pstore partition not found");
        return;
    }
    s_stage = heap_caps_malloc(sizeof *s_stage, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_load = heap_caps_malloc(sizeof *s_load, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_check = heap_caps_malloc(sizeof *s_check, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_stage || !s_load || !s_check) {
        ESP_LOGE(TAG, "no PSRAM for project buffers (%u bytes each)", (unsigned)sizeof *s_stage);
        return;
    }
    pl_patch_t pt;
    for (int i = 0; i < PL_PATCH_SLOTS; i++) {
        uint32_t off = PATCH_AREA_OFF + (uint32_t)i * PATCH_SLOT_STRIDE;
        if (esp_partition_read(s_part, off, &pt, sizeof pt) == ESP_OK && pl_patch_unpack(&pt)) {
            s_patch_used[i] = 1;
            s_patch_type[i] = pt.type;
        }
    }
    for (int i = 0; i < PL_PROJ_SLOTS; i++) {
        uint32_t off = PROJ_AREA_OFF + (uint32_t)i * PROJ_SLOT_STRIDE;
        if (esp_partition_read(s_part, off, s_load, sizeof *s_load) == ESP_OK && pl_proj_unpack(s_load)) {
            s_proj_used[i] = 1;
            s_proj_bpm[i] = s_load->bpm;
        }
    }
    pl_kit_t kt;
    for (int i = 0; i < PL_KIT_SLOTS; i++) {
        uint32_t off = KIT_AREA_OFF + (uint32_t)i * KIT_SLOT_STRIDE;
        if (esp_partition_read(s_part, off, &kt, sizeof kt) == ESP_OK && pl_kit_valid(&kt)) {
            s_kit_used[i] = 1;
            s_kit_models[i][0] = kt.pages[2][1];
            s_kit_models[i][1] = kt.pages[3][1];
            s_kit_models[i][2] = kt.pages[4][1];
        }
    }
    s_rev = 1;
    ESP_LOGI(TAG, "ready: partition 0x%lx (%lu bytes)", (unsigned long)s_part->address, (unsigned long)s_part->size);
}

uint32_t pstore_rev(void)
{
    return s_rev;
}

int pstore_patch_used(int slot)
{
    return slot >= 0 && slot < PL_PATCH_SLOTS ? s_patch_used[slot] : 0;
}

int pstore_patch_type(int slot)
{
    return slot >= 0 && slot < PL_PATCH_SLOTS ? s_patch_type[slot] : 0;
}

int pstore_patch_save(int slot, const pl_model_t *m, int voice)
{
    if (!s_part || slot < 0 || slot >= PL_PATCH_SLOTS) {
        return 0;
    }
    pl_patch_t pt;
    if (!pl_patch_capture(&pt, m, voice)) {
        return 0;
    }
    uint32_t off = PATCH_AREA_OFF + (uint32_t)slot * PATCH_SLOT_STRIDE;
    if (esp_partition_erase_range(s_part, off, PATCH_SLOT_STRIDE) != ESP_OK ||
        esp_partition_write(s_part, off, &pt, sizeof pt) != ESP_OK) {
        ESP_LOGE(TAG, "patch save failed slot %d", slot);
        return 0;
    }
    s_patch_used[slot] = 1;
    s_patch_type[slot] = pt.type;
    s_rev++;
    return 1;
}

int pstore_patch_load(int slot, pl_patch_t *out)
{
    if (!s_part || !out || slot < 0 || slot >= PL_PATCH_SLOTS || !s_patch_used[slot]) {
        return 0;
    }
    uint32_t off = PATCH_AREA_OFF + (uint32_t)slot * PATCH_SLOT_STRIDE;
    if (esp_partition_read(s_part, off, out, sizeof *out) != ESP_OK || !pl_patch_unpack(out)) {
        s_patch_used[slot] = 0;
        s_rev++;
        return 0;
    }
    return 1;
}

int pstore_proj_used(int slot)
{
    return slot >= 0 && slot < PL_PROJ_SLOTS ? s_proj_used[slot] : 0;
}

int pstore_proj_bpm(int slot)
{
    return slot >= 0 && slot < PL_PROJ_SLOTS ? s_proj_bpm[slot] : 0;
}

int pstore_proj_save(int slot, const pl_model_t *m)
{
    if (!s_part || !s_stage || slot < 0 || slot >= PL_PROJ_SLOTS) {
        return 0;
    }
    if (!pl_proj_capture(s_stage, m)) {
        return 0;
    }
    uint32_t off = PROJ_AREA_OFF + (uint32_t)slot * PROJ_SLOT_STRIDE;
    size_t erase_sz = align_sector(sizeof *s_stage);
    if (erase_sz > PROJ_SLOT_STRIDE ||
        esp_partition_erase_range(s_part, off, erase_sz) != ESP_OK ||
        esp_partition_write(s_part, off, s_stage, sizeof *s_stage) != ESP_OK) {
        ESP_LOGE(TAG, "project save failed slot %d", slot);
        return 0;
    }
    s_proj_used[slot] = 1;
    s_proj_bpm[slot] = s_stage->bpm;
    s_rev++;
    return 1;
}

int pstore_proj_dirty(int slot, const pl_model_t *m)
{
    if (!s_part || !s_stage || !s_check || !m || slot < 0 || slot >= PL_PROJ_SLOTS || !s_proj_used[slot]) {
        return 0;
    }
    uint32_t off = PROJ_AREA_OFF + (uint32_t)slot * PROJ_SLOT_STRIDE;
    if (esp_partition_read(s_part, off, s_check, sizeof *s_check) != ESP_OK || !pl_proj_unpack(s_check)) {
        return 0;
    }
    if (!pl_proj_capture(s_stage, m)) {
        return 0;
    }
    return s_stage->crc32 != s_check->crc32;
}

const pl_proj_blob_t *pstore_proj_stage(int slot)
{
    if (!s_part || !s_load || slot < 0 || slot >= PL_PROJ_SLOTS || !s_proj_used[slot]) {
        return NULL;
    }
    uint32_t off = PROJ_AREA_OFF + (uint32_t)slot * PROJ_SLOT_STRIDE;
    if (esp_partition_read(s_part, off, s_load, sizeof *s_load) != ESP_OK || !pl_proj_unpack(s_load)) {
        s_proj_used[slot] = 0;
        s_rev++;
        return NULL;
    }
    return s_load;
}

int pstore_kit_used(int slot)
{
    return slot >= 0 && slot < PL_KIT_SLOTS ? s_kit_used[slot] : 0;
}

void pstore_kit_models(int slot, uint8_t out[3])
{
    if (!out) {
        return;
    }
    if (slot >= 0 && slot < PL_KIT_SLOTS) {
        out[0] = s_kit_models[slot][0];
        out[1] = s_kit_models[slot][1];
        out[2] = s_kit_models[slot][2];
    } else {
        memset(out, 0, 3);
    }
}

int pstore_kit_save(int slot, const pl_model_t *m)
{
    if (!s_part || slot < 0 || slot >= PL_KIT_SLOTS) {
        return 0;
    }
    pl_kit_t kt;
    if (!pl_kit_capture(&kt, m)) {
        return 0;
    }
    uint32_t off = KIT_AREA_OFF + (uint32_t)slot * KIT_SLOT_STRIDE;
    if (esp_partition_erase_range(s_part, off, KIT_SLOT_STRIDE) != ESP_OK ||
        esp_partition_write(s_part, off, &kt, sizeof kt) != ESP_OK) {
        ESP_LOGE(TAG, "kit save failed slot %d", slot);
        return 0;
    }
    s_kit_used[slot] = 1;
    s_kit_models[slot][0] = kt.pages[2][1];
    s_kit_models[slot][1] = kt.pages[3][1];
    s_kit_models[slot][2] = kt.pages[4][1];
    s_rev++;
    return 1;
}

int pstore_kit_load(int slot, pl_kit_t *out)
{
    if (!s_part || !out || slot < 0 || slot >= PL_KIT_SLOTS || !s_kit_used[slot]) {
        return 0;
    }
    uint32_t off = KIT_AREA_OFF + (uint32_t)slot * KIT_SLOT_STRIDE;
    if (esp_partition_read(s_part, off, out, sizeof *out) != ESP_OK || !pl_kit_valid(out)) {
        s_kit_used[slot] = 0;
        s_rev++;
        return 0;
    }
    return 1;
}
