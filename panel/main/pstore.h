#pragma once
#include <stdint.h>

#include "pl_preset.h"

// Хранилище патчей U01..U16 и проектов P01..P16 в разделе pstore на флэш панели (таблица и буфер staging в PSRAM).

void pstore_init(void);
uint32_t pstore_rev(void);

int pstore_patch_used(int slot);
int pstore_patch_type(int slot);
int pstore_patch_save(int slot, const pl_model_t *m, int voice);
int pstore_patch_load(int slot, pl_patch_t *out);

int pstore_proj_used(int slot);
int pstore_proj_bpm(int slot);
int pstore_proj_save(int slot, const pl_model_t *m);
// Живое состояние отличается от сохранённого в слоте (CRC снимка). 0 - совпадает или слот пуст.
int pstore_proj_dirty(int slot, const pl_model_t *m);
// Слот для загрузки: свой буфер, живёт до следующего вызова (синхронизация читает его шагами).
const pl_proj_blob_t *pstore_proj_stage(int slot);

int pstore_kit_used(int slot);
void pstore_kit_models(int slot, uint8_t out[3]);
int pstore_kit_save(int slot, const pl_model_t *m);
int pstore_kit_load(int slot, pl_kit_t *out);
