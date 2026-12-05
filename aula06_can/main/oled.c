#include "oled.h"
#include "buzzer.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_err.h"
#include "esp_log.h"
#include "encoder.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ssd1306.h"
#include "freertos/portmacro.h"

#define OLED_I2C_PORT       I2C_NUM_0
#define OLED_SDA_GPIO       GPIO_NUM_18
#define OLED_SCL_GPIO       GPIO_NUM_19
#define OLED_I2C_FREQUENCY  100000
#define OLED_POLL_MS        10
#define RESET_MESSAGE_MS    1500
#define DIAGNOSTIC_REFRESH_MS 100
#define BUTTON_MESSAGE_MS   2500U

static const char *TAG = "oled";
static ssd1306_handle_t s_display;
static uint8_t s_display_address = SSD1306_I2C_ADDRESS;
static bool s_encoder_ready;
static uint8_t s_selected_menu;
static bool s_menu_open;
static bool s_show_consumption_message;
static TickType_t s_message_started;

static portMUX_TYPE s_ecm_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_temp_motor_c;
static uint8_t s_velocidade_kmh;
static uint16_t s_rotacao_rpm;
static bool s_ecm_received;

static portMUX_TYPE s_bcm_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_farol;
static uint8_t s_freio;
static uint8_t s_porta;
static uint8_t s_seta;
static bool s_bcm_received;

static portMUX_TYPE s_pot_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_combustivel_pct;
static uint8_t s_iluminacao_pct;

static portMUX_TYPE s_trip_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_trip_tenths_km;
static uint64_t s_trip_remainder;
static TickType_t s_last_trip_update;

static portMUX_TYPE s_button_lock = portMUX_INITIALIZER_UNLOCKED;
static char s_button_message[32];
static TickType_t s_button_message_until;
static bool s_button_message_dirty;

void oled_set_ecm_data(uint8_t temp_motor_c, uint8_t velocidade_kmh,
                      uint16_t rotacao_rpm)
{
    portENTER_CRITICAL(&s_ecm_lock);
    s_temp_motor_c = temp_motor_c;
    s_velocidade_kmh = velocidade_kmh;
    s_rotacao_rpm = rotacao_rpm;
    s_ecm_received = true;
    portEXIT_CRITICAL(&s_ecm_lock);
}

void oled_set_bcm_data(uint8_t farol, uint8_t freio,
                      uint8_t porta, uint8_t seta)
{
    portENTER_CRITICAL(&s_bcm_lock);
    s_farol = farol;
    s_freio = freio;
    s_porta = porta;
    s_seta = seta;
    s_bcm_received = true;
    portEXIT_CRITICAL(&s_bcm_lock);
}

void oled_set_potenciometros(uint8_t combustivel_pct, uint8_t iluminacao_pct)
{
    portENTER_CRITICAL(&s_pot_lock);
    s_combustivel_pct = combustivel_pct;
    s_iluminacao_pct = iluminacao_pct;
    portEXIT_CRITICAL(&s_pot_lock);
}

void oled_set_button_message(const char *message)
{
    portENTER_CRITICAL(&s_button_lock);
    if (message != NULL) {
        (void)snprintf(s_button_message, sizeof(s_button_message), "%s", message);
    } else {
        s_button_message[0] = '\0';
    }
    s_button_message_until = xTaskGetTickCount() + pdMS_TO_TICKS(BUTTON_MESSAGE_MS);
    s_button_message_dirty = true;
    portEXIT_CRITICAL(&s_button_lock);
}

void oled_reset_trip(void)
{
    portENTER_CRITICAL(&s_trip_lock);
    s_trip_tenths_km = 0U;
    s_trip_remainder = 0U;
    s_last_trip_update = xTaskGetTickCount();
    portEXIT_CRITICAL(&s_trip_lock);
}

static void oled_update_trip(void)
{
    uint8_t velocidade_kmh;
    portENTER_CRITICAL(&s_ecm_lock);
    velocidade_kmh = s_velocidade_kmh;
    portEXIT_CRITICAL(&s_ecm_lock);

    portENTER_CRITICAL(&s_trip_lock);
    const TickType_t now = xTaskGetTickCount();
    const TickType_t elapsed_ticks = (TickType_t)(now - s_last_trip_update);
    s_last_trip_update = now;

    if (elapsed_ticks > 0U && velocidade_kmh > 0U) {
        const uint64_t elapsed_ms = (uint64_t)elapsed_ticks * portTICK_PERIOD_MS;
        s_trip_remainder += (uint64_t)velocidade_kmh * elapsed_ms * 10U;
        s_trip_tenths_km += (uint32_t)(s_trip_remainder / 3600000U);
        s_trip_remainder %= 3600000U;
    }
    portEXIT_CRITICAL(&s_trip_lock);
}

static void oled_draw_menu(void)
{
    static const char *const menu_names[] = {
        "CONDUCAO",
        "CARROCERIA",
        "DIAGNOSTICO OBD-II",
    };
    char line[24];

    char button_message[32];
    portENTER_CRITICAL(&s_button_lock);
    (void)snprintf(button_message, sizeof(button_message), "%s", s_button_message);
    const bool button_message_active =
        button_message[0] != '\0' &&
        (int32_t)(xTaskGetTickCount() - s_button_message_until) < 0;
    portEXIT_CRITICAL(&s_button_lock);

    ssd1306_clear_screen(s_display, 0x00);

    if (button_message_active) {
        if (strcmp(button_message, "Cruise Control Ativado") == 0) {
            ssd1306_draw_string(s_display, 0, 18, (const uint8_t *)"Cruise Control", 16, 1);
            ssd1306_draw_string(s_display, 40, 38, (const uint8_t *)"Ativado", 16, 1);
        } else if (strcmp(button_message, "Cruise Control Desativado") == 0) {
            ssd1306_draw_string(s_display, 0, 18, (const uint8_t *)"Cruise Control", 16, 1);
            ssd1306_draw_string(s_display, 24, 38, (const uint8_t *)"Desativado", 16, 1);
        } else if (strcmp(button_message, "Velocidade Cruise Diminuida") == 0) {
            ssd1306_draw_string(s_display, 16, 18, (const uint8_t *)"Cruise", 16, 1);
            ssd1306_draw_string(s_display, 0, 38, (const uint8_t *)"Diminuida", 16, 1);
        } else if (strcmp(button_message, "Velocidade do Cruise Aumentada") == 0) {
            ssd1306_draw_string(s_display, 16, 18, (const uint8_t *)"Cruise", 16, 1);
            ssd1306_draw_string(s_display, 8, 38, (const uint8_t *)"Aumentada", 16, 1);
        } else if (strcmp(button_message, "Reset Trip") == 0) {
            ssd1306_draw_string(s_display, 24, 26, (const uint8_t *)"Reset Trip", 16, 1);
        } else if (strcmp(button_message, "Mute") == 0) {
            ssd1306_draw_string(s_display, 48, 26, (const uint8_t *)"Mute", 16, 1);
        } else if (strcmp(button_message, "Som Ativado") == 0) {
            ssd1306_draw_string(s_display, 16, 26, (const uint8_t *)"Som Ativado", 16, 1);
        } else {
            ssd1306_draw_string(s_display, 0, 26, (const uint8_t *)button_message, 12, 1);
        }

        const esp_err_t err = ssd1306_refresh_gram(s_display);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Falha ao atualizar o display: %s", esp_err_to_name(err));
        }
        return;
    }

    if (s_show_consumption_message) {
        ssd1306_draw_string(s_display, 31, 13, (const uint8_t *)"Metricas de", 12, 1);
        ssd1306_draw_string(s_display, 25, 25, (const uint8_t *)"consumo medio", 12, 1);
        ssd1306_draw_string(s_display, 43, 37, (const uint8_t *)"zeradas", 12, 1);
    } else if (s_menu_open) {
        if (s_selected_menu == 0) {
            uint8_t combustivel_pct;
            uint8_t iluminacao_pct;
            uint32_t trip_tenths_km;

            portENTER_CRITICAL(&s_pot_lock);
            combustivel_pct = s_combustivel_pct;
            iluminacao_pct = s_iluminacao_pct;
            portEXIT_CRITICAL(&s_pot_lock);

            portENTER_CRITICAL(&s_trip_lock);
            trip_tenths_km = s_trip_tenths_km;
            portEXIT_CRITICAL(&s_trip_lock);

            ssd1306_draw_string(s_display, 16, 0, (const uint8_t *)"CONDUCAO", 16, 1);
            (void)snprintf(line, sizeof(line), "Combustivel: %u%%", (unsigned)combustivel_pct);
            ssd1306_draw_string(s_display, 0, 24, (const uint8_t *)line, 12, 1);
            (void)snprintf(line, sizeof(line), "Iluminacao: %u%%", (unsigned)iluminacao_pct);
            ssd1306_draw_string(s_display, 0, 38, (const uint8_t *)line, 12, 1);
            if (trip_tenths_km == 0U) {
                (void)snprintf(line, sizeof(line), "Dist: 0 KM");
            } else {
                (void)snprintf(line, sizeof(line), "Dist: %u.%u km",
                               (unsigned)(trip_tenths_km / 10U),
                               (unsigned)(trip_tenths_km % 10U));
            }
            ssd1306_draw_string(s_display, 0, 52, (const uint8_t *)line, 12, 1);
        } else if (s_selected_menu == 1) {
            static const char *const farol_labels[] = {
                "Desligado", "Baixo", "Medio", "Alto", "Erro"
            };
            static const char *const seta_labels[] = {
                "Desligado", "Esquerda", "Direita", "Alerta"
            };
            uint8_t farol;
            uint8_t freio;
            uint8_t porta;
            uint8_t seta;
            bool bcm_received;

            portENTER_CRITICAL(&s_bcm_lock);
            farol = s_farol;
            freio = s_freio;
            porta = s_porta;
            seta = s_seta;
            bcm_received = s_bcm_received;
            portEXIT_CRITICAL(&s_bcm_lock);

            ssd1306_draw_string(s_display, 12, 0, (const uint8_t *)"CARROCERIA", 16, 1);
            if (bcm_received) {
                const char *farol_text = farol < 5U ? farol_labels[farol] : "Desconhecido";
                const char *seta_text = seta < 4U ? seta_labels[seta] : "Desconhecido";

                (void)snprintf(line, sizeof(line), "Farol: %s", farol_text);
                ssd1306_draw_string(s_display, 0, 16, (const uint8_t *)line, 12, 1);
                (void)snprintf(line, sizeof(line), "Freio: %s", freio ? "ON" : "OFF");
                ssd1306_draw_string(s_display, 0, 28, (const uint8_t *)line, 12, 1);
                (void)snprintf(line, sizeof(line), "Porta: %s", porta ? "Aberta" : "Fechada");
                ssd1306_draw_string(s_display, 0, 40, (const uint8_t *)line, 12, 1);
                (void)snprintf(line, sizeof(line), "Seta_e_d: %s", seta_text);
                ssd1306_draw_string(s_display, 0, 52, (const uint8_t *)line, 12, 1);
            } else {
                ssd1306_draw_string(s_display, 20, 24, (const uint8_t *)"Aguardando", 12, 1);
                ssd1306_draw_string(s_display, 40, 38, (const uint8_t *)"ID 200", 12, 1);
            }
        } else {
            uint8_t temp_motor_c;
            uint8_t velocidade_kmh;
            uint16_t rotacao_rpm;
            bool ecm_received;

            portENTER_CRITICAL(&s_ecm_lock);
            temp_motor_c = s_temp_motor_c;
            velocidade_kmh = s_velocidade_kmh;
            rotacao_rpm = s_rotacao_rpm;
            ecm_received = s_ecm_received;
            portEXIT_CRITICAL(&s_ecm_lock);

            ssd1306_draw_string(s_display, 16, 0, (const uint8_t *)"DIAGNOSTICO", 16, 1);
            if (ecm_received) {
                (void)snprintf(line, sizeof(line), "Temp: %u C", (unsigned)temp_motor_c);
                ssd1306_draw_string(s_display, 0, 20, (const uint8_t *)line, 12, 1);
                (void)snprintf(line, sizeof(line), "Vel: %u km/h", (unsigned)velocidade_kmh);
                ssd1306_draw_string(s_display, 0, 34, (const uint8_t *)line, 12, 1);
                (void)snprintf(line, sizeof(line), "RPM: %u", (unsigned)rotacao_rpm);
                ssd1306_draw_string(s_display, 0, 48, (const uint8_t *)line, 12, 1);
            } else {
                ssd1306_draw_string(s_display, 20, 24, (const uint8_t *)"Aguardando", 12, 1);
                ssd1306_draw_string(s_display, 40, 38, (const uint8_t *)"ID 100", 12, 1);
            }
        }
    } else {
        ssd1306_draw_string(s_display, 0, 0, (const uint8_t *)"SELECIONE MENU", 16, 1);
        for (uint8_t i = 0; i < 3; ++i) {
            (void)snprintf(line, sizeof(line), "%c %s",
                           i == s_selected_menu ? '>' : ' ', menu_names[i]);
            ssd1306_draw_string(s_display, 0, (uint8_t)(18 + (i * 14)),
                                (const uint8_t *)line, 12, 1);
        }
    }

    const esp_err_t err = ssd1306_refresh_gram(s_display);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Falha ao atualizar o display: %s", esp_err_to_name(err));
    }
}

static void oled_task(void *arg)
{
    (void)arg;
    bool display_dirty = true;
    TickType_t last_diagnostic_refresh = xTaskGetTickCount();
    s_last_trip_update = last_diagnostic_refresh;

    while (true) {
        const TickType_t now = xTaskGetTickCount();
        oled_update_trip();
        if (s_encoder_ready) {
            const encoder_event_t event = encoder_poll();
            if (event.rotation != 0) {
                buzzer_confirmar_comando();
                if (!s_menu_open) {
                    s_selected_menu = (uint8_t)((s_selected_menu + 3 + event.rotation) % 3);
                    s_show_consumption_message = false;
                    display_dirty = true;
                    ESP_LOGI(TAG, "KY-040 girado; menu selecionado: %u",
                             (unsigned)(s_selected_menu + 1));
                }
            }
            if (event.pressed) {
                buzzer_confirmar_comando();
                if (s_menu_open) {
                    s_menu_open = false;
                } else {
                    s_menu_open = true;
                }
                s_show_consumption_message = false;
                display_dirty = true;
                ESP_LOGI(TAG, "KY-040 pressionado: %s",
                         s_menu_open ? "abrindo menu" : "voltando a lista");
            }
            if (event.long_pressed) {
                buzzer_confirmar_comando();
                s_show_consumption_message = true;
                s_message_started = now;
                display_dirty = true;
                ESP_LOGI(TAG, "KY-040 pressionado e segurado: metricas de consumo medio zeradas");
            }
        }

        if (s_show_consumption_message &&
            (TickType_t)(now - s_message_started) >= pdMS_TO_TICKS(RESET_MESSAGE_MS)) {
            s_show_consumption_message = false;
            display_dirty = true;
        }

        if (s_menu_open && s_selected_menu <= 2U &&
            (TickType_t)(now - last_diagnostic_refresh) >= pdMS_TO_TICKS(DIAGNOSTIC_REFRESH_MS)) {
            display_dirty = true;
            last_diagnostic_refresh = now;
        }

        portENTER_CRITICAL(&s_button_lock);
        const bool button_dirty = s_button_message_dirty;
        s_button_message_dirty = false;
        const bool button_expired = s_button_message[0] != '\0' &&
                                    (int32_t)(now - s_button_message_until) >= 0;
        portEXIT_CRITICAL(&s_button_lock);

        if (button_dirty || button_expired) {
            display_dirty = true;
        }

        if (display_dirty) {
            oled_draw_menu();
            display_dirty = false;
        }

        vTaskDelay(pdMS_TO_TICKS(OLED_POLL_MS));
    }
}

esp_err_t oled_init(void)
{
    const esp_err_t encoder_err = encoder_init();
    if (encoder_err == ESP_OK) {
        s_encoder_ready = true;
        ESP_LOGI(TAG, "KY-040 iniciado: CLK=GPIO27, DT=GPIO26, SW=GPIO25");
    } else {
        s_encoder_ready = false;
        ESP_LOGW(TAG, "KY-040 indisponivel: %s", esp_err_to_name(encoder_err));
    }

    const i2c_config_t config = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = OLED_SDA_GPIO,
        .scl_io_num = OLED_SCL_GPIO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = OLED_I2C_FREQUENCY,
        .clk_flags = 0,
    };

    esp_err_t err = i2c_param_config(OLED_I2C_PORT, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao configurar I2C: %s", esp_err_to_name(err));
        return err;
    }

    err = i2c_driver_install(OLED_I2C_PORT, config.mode, 0, 0, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao instalar I2C: %s", esp_err_to_name(err));
        return err;
    }

    const uint8_t probe_command[] = {0x00, 0xAE};
    const uint8_t candidate_addresses[] = {0x3C, 0x3D};
    err = ESP_FAIL;
    for (size_t i = 0; i < sizeof(candidate_addresses); ++i) {
        err = i2c_master_write_to_device(OLED_I2C_PORT, candidate_addresses[i],
                                         probe_command, sizeof(probe_command),
                                         pdMS_TO_TICKS(100));
        if (err == ESP_OK) {
            s_display_address = candidate_addresses[i];
            break;
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 nao respondeu nos enderecos 0x3C ou 0x3D: %s",
                 esp_err_to_name(err));
        (void)i2c_driver_delete(OLED_I2C_PORT);
        return err;
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    s_display = ssd1306_create(OLED_I2C_PORT, s_display_address);
#pragma GCC diagnostic pop
    if (s_display == NULL) {
        ESP_LOGE(TAG, "Nao foi possivel criar o display SSD1306");
        (void)i2c_driver_delete(OLED_I2C_PORT);
        return ESP_ERR_NO_MEM;
    }

    err = ssd1306_init(s_display);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao inicializar SSD1306 em 0x%02X: %s",
                 s_display_address, esp_err_to_name(err));
        ssd1306_delete(s_display);
        s_display = NULL;
        (void)i2c_driver_delete(OLED_I2C_PORT);
        return err;
    }

    if (xTaskCreate(oled_task, "oled_task", 3072, NULL, 1, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Falha ao criar tarefa do OLED");
        ssd1306_delete(s_display);
        s_display = NULL;
        (void)i2c_driver_delete(OLED_I2C_PORT);
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "SSD1306 iniciado em SDA=GPIO%d, SCK/SCL=GPIO%d, endereco 0x%02X",
             OLED_SDA_GPIO, OLED_SCL_GPIO, s_display_address);
    return ESP_OK;
}
