#ifndef BUZZER_H
#define BUZZER_H

#include <stdbool.h>
#include <stdint.h>

void buzzer_init(void);
void buzzer_update_combustivel(uint8_t combustivel_pct);
void buzzer_confirmar_comando(void);
void buzzer_set_mute(bool mute);

#endif
