#include "Potenciometros.h"

#include <stdint.h>

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"

#define POT_COMBUSTIVEL_CANAL ADC_CHANNEL_6   // GPIO34
#define POT_ILUMINACAO_CANAL ADC_CHANNEL_7    // GPIO35
#define ADC_MAX_RAW 4095U

static const char *TAG = "potenciometros";
static adc_oneshot_unit_handle_t s_adc_handle = NULL;

void potenciometros_init(void)
{
    if (s_adc_handle != NULL) {
        return;
    }

    const adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = ADC_UNIT_1,
        .clk_src = ADC_DIGI_CLK_SRC_DEFAULT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &s_adc_handle));

    const adc_oneshot_chan_cfg_t chan_config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };

    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc_handle, POT_COMBUSTIVEL_CANAL, &chan_config));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc_handle, POT_ILUMINACAO_CANAL, &chan_config));

    ESP_LOGI(TAG, "ADC iniciado: GPIO34 (combustivel) e GPIO35 (iluminacao)");
}

static uint16_t potenciometro_read_raw(adc_channel_t canal)
{
    if (s_adc_handle == NULL) {
        return 0U;
    }

    int raw = 0;
    const esp_err_t err = adc_oneshot_read(s_adc_handle, canal, &raw);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Falha ao ler ADC canal %d: %s", canal, esp_err_to_name(err));
        return 0U;
    }

    return (uint16_t)raw;
}

uint16_t potenciometros_leitura_combustivel_raw(void)
{
    return potenciometro_read_raw(POT_COMBUSTIVEL_CANAL);
}

uint16_t potenciometros_leitura_iluminacao_raw(void)
{
    return potenciometro_read_raw(POT_ILUMINACAO_CANAL);
}

uint8_t potenciometros_leitura_combustivel_pct(void)
{
    const uint16_t raw = potenciometros_leitura_combustivel_raw();
    return (uint8_t)((raw * 100U) / ADC_MAX_RAW);
}

uint8_t potenciometros_leitura_iluminacao_pct(void)
{
    const uint16_t raw = potenciometros_leitura_iluminacao_raw();
    return (uint8_t)((raw * 100U) / ADC_MAX_RAW);
}

void potenciometros_leitura_tudo(uint16_t *combustivel_raw,
                                uint16_t *iluminacao_raw,
                                uint8_t *combustivel_pct,
                                uint8_t *iluminacao_pct)
{
    const uint16_t combustivel = potenciometros_leitura_combustivel_raw();
    const uint16_t iluminacao = potenciometros_leitura_iluminacao_raw();

    if (combustivel_raw != NULL) {
        *combustivel_raw = combustivel;
    }

    if (iluminacao_raw != NULL) {
        *iluminacao_raw = iluminacao;
    }

    if (combustivel_pct != NULL) {
        *combustivel_pct = (uint8_t)((combustivel * 100U) / ADC_MAX_RAW);
    }

    if (iluminacao_pct != NULL) {
        *iluminacao_pct = (uint8_t)((iluminacao * 100U) / ADC_MAX_RAW);
    }
}
