#include "btn.h"

#include "bt.h"
#include "buzzer.h"
#include "oled.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BTN_RESET_GPIO GPIO_NUM_4
#define BTN_CRUISE_GPIO GPIO_NUM_16
#define BTN_CRUISE_SPEED_GPIO GPIO_NUM_17
#define BTN_MUTE_GPIO GPIO_NUM_5

#define BTN_DEBOUNCE_MS 30U
#define BTN_LONG_PRESS_MS 800U
#define BTN_REPEAT_MS 250U

static bool s_cruise_active;
static uint8_t s_cruise_speed;
static bool s_initialized;

static bool s_mute_state;

static void poll_button(gpio_num_t gpio,
                        bool *stable_low,
                        TickType_t *changed_at,
                        TickType_t *pressed_at,
                        bool *long_sent,
                        bool *released,
                        bool *long_pressed)
{
    static bool s_last_raw[4];
    static bool s_last_raw_ready;

    (void)s_last_raw_ready;

    const TickType_t now = xTaskGetTickCount();
    const bool raw_low = gpio_get_level(gpio) == 0;

    int index = 0;
    if (gpio == BTN_CRUISE_GPIO) index = 1;
    else if (gpio == BTN_CRUISE_SPEED_GPIO) index = 2;
    else if (gpio == BTN_MUTE_GPIO) index = 3;

    if (!s_last_raw_ready) {
        for (uint8_t i = 0; i < 4U; ++i) {
            s_last_raw[i] = true;
        }
        s_last_raw_ready = true;
    }

    if (raw_low != s_last_raw[index]) {
        s_last_raw[index] = raw_low;
        *changed_at = now;
    } else if (raw_low != *stable_low &&
               (TickType_t)(now - *changed_at) >= pdMS_TO_TICKS(BTN_DEBOUNCE_MS)) {
        *stable_low = raw_low;
        if (raw_low) {
            *pressed_at = now;
            *long_sent = false;
        } else if (!*long_sent) {
            *released = true;
        }
    }

    if (*stable_low && !*long_sent &&
        (TickType_t)(now - *pressed_at) >= pdMS_TO_TICKS(BTN_LONG_PRESS_MS)) {
        *long_sent = true;
        if (long_pressed != NULL) {
            *long_pressed = true;
        }
    }
}

static void btn_task(void *arg)
{
    (void)arg;

    static bool stable[4];
    static TickType_t changed[4];
    static TickType_t pressed_at[4];
    static bool long_sent[4];

    for (;;) {
        gpio_num_t gpios[4] = {BTN_RESET_GPIO, BTN_CRUISE_GPIO,
                               BTN_CRUISE_SPEED_GPIO, BTN_MUTE_GPIO};

        bool released[4] = {false};
        bool long_pressed[4] = {false};

        for (uint8_t i = 0; i < 4U; ++i) {
            poll_button(gpios[i], &stable[i], &changed[i], &pressed_at[i],
                        &long_sent[i], &released[i], &long_pressed[i]);
        }

        if (released[0]) {
            oled_set_button_message("Reset Trip");
            oled_reset_trip();
            bt_request_trip_reset();
            buzzer_confirmar_comando();
        }

        if (released[1]) {
            s_cruise_active = !s_cruise_active;
            oled_set_button_message(s_cruise_active
                                    ? "Cruise Control Ativado"
                                    : "Cruise Control Desativado");
            buzzer_confirmar_comando();
        }

        if (released[2] && !long_sent[2]) {
            if (s_cruise_speed >= 10U) {
                s_cruise_speed -= 10U;
            } else {
                s_cruise_speed = 0U;
            }
            oled_set_button_message("Velocidade Cruise Diminuida");
            buzzer_confirmar_comando();
        }

        if (stable[2] && long_sent[2]) {
            static TickType_t last_repeat;
            const TickType_t now = xTaskGetTickCount();
            if ((TickType_t)(now - last_repeat) >= pdMS_TO_TICKS(BTN_REPEAT_MS)) {
                if (s_cruise_speed <= 245U) {
                    s_cruise_speed += 10U;
                } else {
                    s_cruise_speed = 255U;
                }
                oled_set_button_message("Velocidade do Cruise Aumentada");
                buzzer_confirmar_comando();
                last_repeat = now;
            }
        }

        if (released[3]) {
            s_mute_state = !s_mute_state;
            buzzer_set_mute(s_mute_state);
            bt_request_mute_state(s_mute_state);
            oled_set_button_message(s_mute_state ? "Mute" : "Som Ativado");
            if (!s_mute_state) {
                buzzer_confirmar_comando();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void btn_init(void)
{
    if (s_initialized) {
        return;
    }

    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << BTN_RESET_GPIO) |
                        (1ULL << BTN_CRUISE_GPIO) |
                        (1ULL << BTN_CRUISE_SPEED_GPIO) |
                        (1ULL << BTN_MUTE_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    gpio_config(&config);
    s_cruise_active = false;
    s_cruise_speed = 60U;
    s_initialized = true;

    xTaskCreate(btn_task, "btn_task", 3072, NULL, 3, NULL);
}

bool btn_cruise_active(void)
{
    return s_cruise_active;
}

uint8_t btn_cruise_speed(void)
{
    return s_cruise_speed;
}
