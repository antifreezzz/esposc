#pragma once
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "pl_proto.h"

// Запись стерео-звука (48 кГц, 16 бит WAV) на USB-флешку (MSC + FAT32).
// Звать после usb_host_start(). Своя задача на ядре 0, буфер 512 КБ в PSRAM.
esp_err_t usb_rec_start(void);

// Подать блок готовых стерео-сэмплов из synth_task (ядро 1). Без локов, аллокаций и ожидания.
void usb_rec_feed(const int16_t *pcm, size_t frames);

// Команда с панели (PL_REC_CMD_START / STOP / TOGGLE). Без ожидания.
void usb_rec_cmd(uint8_t cmd);

// Текущее состояние записи для кадра PL_REC_STATE.
void usb_rec_get_state(pl_rec_state_t *out);
