#ifndef ENCODER_H
#define ENCODER_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    int8_t rotation;
    bool pressed;
    bool long_pressed;
} encoder_event_t;

esp_err_t encoder_init(void);
encoder_event_t encoder_poll(void);

#endif
