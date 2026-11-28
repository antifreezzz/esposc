#pragma once

#include "pl_proto.h"

// Чистый режим приёма прошивки синта по UART1 от панели (без звука и USB) и сведения для rollback.
// Возвращает 1 (фактически перезагружает плату), если плата запущена в режиме UART-OTA; 0 в обычной работе.
int synth_ota_check_and_run(void);

// Взводит флаг RTC и перезагружает синт в режим приёма прошивки по UART.
void synth_ota_request_reboot(void);

// 1, если запущенный раздел ждёт подтверждения (ESP_OTA_IMG_PENDING_VERIFY), иначе 0.
int synth_ota_is_pending(void);

// Подтверждает новую прошивку после успешного старта (отменяет автооткат загрузчика).
// 1, если раздел перешёл из PENDING_VERIFY в VALID, иначе 0.
int synth_ota_mark_valid(void);

// Заполняет сведения о текущем слоте и версии прошивки для кадра PL_SYS_INFO.
void synth_ota_fill_sys_info(pl_sys_info_t *out);
