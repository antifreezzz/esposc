#pragma once
#include <stddef.h>
#include <stdint.h>

// Кадр PL_LOG: первый байт нагрузки - длина текста, дальше текст, хвост нули.
// Длина нагрузки фиксирована, чтобы приемник сразу отличал кадр от мусора.
#define PL_LOG_CHUNK 128
#define PL_LOG_TEXT_MAX (PL_LOG_CHUNK - 1)

// Упаковать начало текста в нагрузку PL_LOG. Возвращает число байт текста 0..127.
size_t pl_log_pack(const char *text, size_t len, uint8_t out[PL_LOG_CHUNK]);

// Достать текст из нагрузки PL_LOG. Возвращает полную длину текста 0..127,
// в out пишет не больше cap-1 байт и всегда закрывает нулем.
size_t pl_log_unpack(const uint8_t *payload, size_t len, char *out, size_t cap);
