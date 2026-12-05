#ifndef MAIN_BT_H_
#define MAIN_BT_H_

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct
{
    uint8_t seta;
    uint8_t farol;
    bool porta_aberta;
    uint16_t rotacao_rpm;
    uint8_t velocidade_kmh;
    bool cruise_ativo;
    uint8_t velocidade_cruise_kmh;
    uint8_t temperatura_motor_c;
    double odometro_km;
    uint8_t combustivel_pct;
    uint8_t iluminacao_pct;
    bool freio_acionado;
} bt_vehicle_data_t;

esp_err_t bt_init(void);
void bt_request_trip_reset(void);
void bt_request_mute_state(bool muted);
void bt_update_data(const bt_vehicle_data_t *data);

#endif
