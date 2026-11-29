#pragma once
#include <stddef.h>

// Логи панели и синта в TCP-поток для агента. Порт 3333, текст, префиксы P:/S:.
// Кольцо в PSRAM: без клиента хранится хвост, при подключении отдается целиком.
void netlog_init(void);
void netlog_start_server(void);
// Строка синта (PL_LOG): префикс S: ставится только в начале строки.
void netlog_synth(const char *text, size_t len);
