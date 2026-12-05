#include "buzzer.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BUZZER_GPIO GPIO_NUM_23
#define COMBUSTIVEL_ALARME_PCT 15U
#define BUZZER_BIP_MS 70U
#define BUZZER_INTERVALO_MS 70U

static bool s_alarme_combustivel;
static bool s_confirmando;
static bool s_muted;
static uint8_t s_confirmacao_estado;
static TickType_t s_confirmacao_fim;

void buzzer_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << BUZZER_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    gpio_config(&config);
    gpio_set_level(BUZZER_GPIO, 0);
}

void buzzer_update_combustivel(uint8_t combustivel_pct)
{
    s_alarme_combustivel = combustivel_pct < COMBUSTIVEL_ALARME_PCT;

    if (s_confirmando) {
        const TickType_t now = xTaskGetTickCount();
        if (s_confirmacao_estado == 1U) {
            gpio_set_level(BUZZER_GPIO, 1);
            if ((int32_t)(now - s_confirmacao_fim) >= 0) {
                s_confirmacao_estado = 2U;
                s_confirmacao_fim = now + pdMS_TO_TICKS(BUZZER_INTERVALO_MS);
            }
        } else if (s_confirmacao_estado == 2U) {
            gpio_set_level(BUZZER_GPIO, 0);
            if ((int32_t)(now - s_confirmacao_fim) >= 0) {
                s_confirmacao_estado = 3U;
                s_confirmacao_fim = now + pdMS_TO_TICKS(BUZZER_BIP_MS);
                gpio_set_level(BUZZER_GPIO, 1);
            }
        } else if (s_confirmacao_estado == 3U) {
            gpio_set_level(BUZZER_GPIO, 1);
            if ((int32_t)(now - s_confirmacao_fim) >= 0) {
                s_confirmando = false;
                s_confirmacao_estado = 0U;
                gpio_set_level(BUZZER_GPIO,
                               (!s_muted && s_alarme_combustivel) ? 1 : 0);
            }
        }
    } else {
        gpio_set_level(BUZZER_GPIO,
                       (!s_muted && s_alarme_combustivel) ? 1 : 0);
    }
}

void buzzer_confirmar_comando(void)
{
    if (s_muted) {
        gpio_set_level(BUZZER_GPIO, 0);
        return;
    }

    s_confirmando = true;
    s_confirmacao_estado = 1U;
    s_confirmacao_fim = xTaskGetTickCount() + pdMS_TO_TICKS(BUZZER_BIP_MS);
    gpio_set_level(BUZZER_GPIO, 1);
}

void buzzer_set_mute(bool mute)
{
    s_muted = mute;
    s_confirmando = false;
    s_confirmacao_estado = 0U;
    if (s_muted) {
        gpio_set_level(BUZZER_GPIO, 0);
    } else if (s_alarme_combustivel) {
        gpio_set_level(BUZZER_GPIO, 1);
    }
}
