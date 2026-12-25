#pragma once
#include <stdint.h>

void ui_console_open(uint32_t ms);
int ui_console_active(void);
int ui_console_step(int touch,int x,int y,uint32_t ms);
