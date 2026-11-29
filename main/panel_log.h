#pragma once
#include <stddef.h>
#include <stdint.h>

// Логи синта в кольцо PSRAM для отправки панели кадром PL_LOG.
// Ставить после synth_ota_check_and_run: в приемнике UART-OTA мост не нужен.
void panel_log_start(void);

// Забрать до cap байт текста. Пусто - 0.
size_t panel_log_read(void *out, size_t cap);
size_t panel_log_used(void);
uint32_t panel_log_dropped(void);
