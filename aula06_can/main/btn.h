#ifndef BTN_H
#define BTN_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

void btn_init(void);
bool btn_cruise_active(void);
uint8_t btn_cruise_speed(void);

#endif
