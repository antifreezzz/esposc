#pragma once
#include <stdint.h>
#include "esp_err.h"

// Приём событий крышки управления RP2040 по UART2 (GPIO 7 RX, GPIO 15 TX, 115200 8N1).
// Задача чтения работает на ядре 0 и кладёт события в неблокирующую очередь для synth_task.

typedef enum {
    LID_EV_STATE = 4, // сверка после SYNC или потери связи
    LID_EV_KEY = 1, // клавиша матрицы K01..K12: id 1..12, val 1=нажата / 0=отпущена
    LID_EV_BTN = 2, // кнопка энкодера SW1..SW3: id 1..3,  val 1=нажата / 0=отпущена
    LID_EV_ENC = 3, // поворот энкодера ENC1..3: id 1..3,  val дельта щелчков (+/-)
} lid_ev_type_t;

typedef struct {
    uint8_t type;
    uint8_t id;
    int8_t val;
    uint16_t keys;
} lid_ev_t;

esp_err_t lid_uart_start(void);
// Неблокирующее чтение очередного события крышки (для вызова из synth_task). 1 если есть.
int lid_uart_receive(lid_ev_t *out);
// 1 если RP2040 ответила READY или PONG.
int lid_uart_online(void);
