#ifndef OLED_H
#define OLED_H

#include "esp_err.h"
#include <stdint.h>

esp_err_t oled_init(void);

void oled_set_ecm_data(uint8_t temp_motor_c, uint8_t velocidade_kmh,
                      uint16_t rotacao_rpm);

void oled_set_bcm_data(uint8_t farol, uint8_t freio,
                      uint8_t porta, uint8_t seta);

void oled_set_potenciometros(uint8_t combustivel_pct, uint8_t iluminacao_pct);

void oled_set_button_message(const char *message);

void oled_reset_trip(void);

#endif
