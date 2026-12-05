#include "encoder.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define ENCODER_CLK_GPIO GPIO_NUM_27
#define ENCODER_DT_GPIO  GPIO_NUM_26
#define ENCODER_SW_GPIO  GPIO_NUM_25
#define ENCODER_DEBOUNCE_MS 25
#define ENCODER_LONG_PRESS_MS 800
#define ENCODER_ROTATION_DEBOUNCE_MS 30

static int s_previous_clk_level;
static TickType_t s_last_rotation_at;
static int s_button_stable_level = 1;
static int s_button_last_level = 1;
static TickType_t s_button_changed_at;
static TickType_t s_button_pressed_at;
static bool s_long_press_sent;
static bool s_initialized;

esp_err_t encoder_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = (1ULL << ENCODER_CLK_GPIO) |
                        (1ULL << ENCODER_DT_GPIO) |
                        (1ULL << ENCODER_SW_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    const esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) {
        return err;
    }

    s_previous_clk_level = gpio_get_level(ENCODER_CLK_GPIO);
    s_button_stable_level = gpio_get_level(ENCODER_SW_GPIO);
    s_button_last_level = s_button_stable_level;
    s_button_changed_at = xTaskGetTickCount();
    s_button_pressed_at = s_button_changed_at;
    s_long_press_sent = false;
    s_last_rotation_at = s_button_changed_at - pdMS_TO_TICKS(ENCODER_ROTATION_DEBOUNCE_MS);
    s_initialized = true;
    return ESP_OK;
}

encoder_event_t encoder_poll(void)
{
    encoder_event_t event = {0};

    if (!s_initialized) {
        return event;
    }

    const TickType_t now = xTaskGetTickCount();

    const int clk_level = gpio_get_level(ENCODER_CLK_GPIO);
    if (s_previous_clk_level == 1 && clk_level == 0 &&
        (now - s_last_rotation_at) >= pdMS_TO_TICKS(ENCODER_ROTATION_DEBOUNCE_MS)) {
        event.rotation = gpio_get_level(ENCODER_DT_GPIO) ? 1 : -1;
        s_last_rotation_at = now;
    }
    s_previous_clk_level = clk_level;

    const int button_level = gpio_get_level(ENCODER_SW_GPIO);
    if (button_level != s_button_last_level) {
        s_button_last_level = button_level;
        s_button_changed_at = now;
    } else if ((button_level != s_button_stable_level) &&
               (now - s_button_changed_at) >= pdMS_TO_TICKS(ENCODER_DEBOUNCE_MS)) {
        s_button_stable_level = button_level;
        if (button_level == 0) {
            s_button_pressed_at = now;
            s_long_press_sent = false;
        } else if (!s_long_press_sent) {
            event.pressed = true;
        }
    }

    if (s_button_stable_level == 0 && !s_long_press_sent &&
        (now - s_button_pressed_at) >= pdMS_TO_TICKS(ENCODER_LONG_PRESS_MS)) {
        event.long_pressed = true;
        s_long_press_sent = true;
    }

    return event;
}
