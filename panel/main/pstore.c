#include "pstore.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"

#define PATCH_AREA_OFF 0x000000u
#define PATCH_SLOT_STRIDE 0x001000u
#define PROJ_AREA_OFF 0x010000u
#define PROJ_SLOT_STRIDE 0x010000u

static const char *TAG = "pstore";
static const esp_partition_t *s_part;
static pl_proj_blob_t *s_stage;
static uint8_t s_patch_used[PL_PATCH_SLOTS];
static uint8_t s_patch_type[PL_PATCH_SLOTS];
static uint8_t s_proj_used[PL_PROJ_SLOTS];
static uint8_t s_proj_bpm[PL_PROJ_SLOTS];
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
    if (!s_stage) {
        ESP_LOGE(TAG, "no PSRAM for staging buffer (%u bytes)", (unsigned)sizeof *s_stage);
        return;
    }
    pl_patch_t pt;
    for (int i = 0; i < PL_PATCH_SLOTS; i++) {
        uint32_t off = PATCH_AREA_OFF + (uint32_t)i * PATCH_SLOT_STRIDE;
        if (esp_partition_read(s_part, off, &pt, sizeof pt) == ESP_OK && pl_patch_valid(&pt)) {
            s_patch_used[i] = 1;
            s_patch_type[i] = pt.type;
        }
    }
    for (int i = 0; i < PL_PROJ_SLOTS; i++) {
        uint32_t off = PROJ_AREA_OFF + (uint32_t)i * PROJ_SLOT_STRIDE;
        if (esp_partition_read(s_part, off, s_stage, sizeof *s_stage) == ESP_OK && pl_proj_valid(s_stage)) {
            s_proj_used[i] = 1;
            s_proj_bpm[i] = s_stage->bpm;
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
    if (esp_partition_read(s_part, off, out, sizeof *out) != ESP_OK || !pl_patch_valid(out)) {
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

const pl_proj_blob_t *pstore_proj_stage(int slot)
{
    if (!s_part || !s_stage || slot < 0 || slot >= PL_PROJ_SLOTS || !s_proj_used[slot]) {
        return NULL;
    }
    uint32_t off = PROJ_AREA_OFF + (uint32_t)slot * PROJ_SLOT_STRIDE;
    if (esp_partition_read(s_part, off, s_stage, sizeof *s_stage) != ESP_OK || !pl_proj_valid(s_stage)) {
        s_proj_used[slot] = 0;
        s_rev++;
        return NULL;
    }
    return s_stage;
}
