#pragma once
#include <stddef.h>
#include <stdint.h>

#define ACID_REC_WAV_HDR_SIZE 44

// Кольцевой буфер записи WAV (один писатель из synth_task, один читатель из задачи USB).
// Размер буфера (bytes) должен быть степенью двойки >= 16 и кратен 4 (размеру стерео-кадра int16).
typedef struct {
    uint8_t *buf;
    uint32_t mask;
    uint32_t cap;
    uint32_t wr;
    uint32_t rd;
    uint32_t drops;
} acid_rec_ring_t;

// Инициализация кольца. 1 при успехе, 0 если аргументы неверны.
int acid_rec_ring_init(acid_rec_ring_t *r, uint8_t *buf, uint32_t cap_bytes);
// Сброс счётчиков перед новой записью (звать при остановленном писателе).
void acid_rec_ring_reset(acid_rec_ring_t *r);
// Сколько байт доступно для чтения / свободно для записи.
uint32_t acid_rec_ring_used(const acid_rec_ring_t *r);
uint32_t acid_rec_ring_free(const acid_rec_ring_t *r);
// Положить frames стерео-кадров int16 (4 байта на кадр). 1 - записано, 0 - не влезло (drops++).
int acid_rec_ring_push(acid_rec_ring_t *r, const int16_t *pcm, size_t frames);
// Непрерывный кусок для чтения (без копирования, не длиннее max_bytes). Возвращает 0 если пусто.
size_t acid_rec_ring_peek(const acid_rec_ring_t *r, const uint8_t **ptr, size_t max_bytes);
// Подтвердить чтение n байт.
void acid_rec_ring_consume(acid_rec_ring_t *r, size_t n);

// Заполнить 44-байтный заголовок WAV (PCM 16 бит, стерео, sample_rate Гц, data_bytes байт данных).
void acid_rec_wav_header(uint8_t hdr[ACID_REC_WAV_HDR_SIZE], uint32_t sample_rate, uint32_t data_bytes);
// Имя файла 8.3: "REC_001.WAV" .. "REC_999.WAV". 1 при успехе, 0 если num вне 1..999 или мал буфер.
int acid_rec_filename(char *out, size_t cap, int num);
