#ifndef POTENCIOMETROS_H_
#define POTENCIOMETROS_H_

#include <stdint.h>

void potenciometros_init(void);
uint16_t potenciometros_leitura_combustivel_raw(void);
uint16_t potenciometros_leitura_iluminacao_raw(void);
uint8_t potenciometros_leitura_combustivel_pct(void);
uint8_t potenciometros_leitura_iluminacao_pct(void);
void potenciometros_leitura_tudo(uint16_t *combustivel_raw,
                                uint16_t *iluminacao_raw,
                                uint8_t *combustivel_pct,
                                uint8_t *iluminacao_pct);

#endif
