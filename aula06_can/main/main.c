#include <stdbool.h>
#include <inttypes.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/twai.h"
#include "esp_err.h"
#include "esp_log.h"

#include "Potenciometros.h"
#include "buzzer.h"
#include "btn.h"
#include "bt.h"
#include "oled.h"
#include "twai_app.h"
#include "esp_timer.h"

/* CAN IDs and bit positions from CANdb_Atividade01_Cluster_FELLYPE.dbc. */
#define DBC_ID_ECM             0x100U
#define DBC_ID_BCM             0x200U
#define DBC_ID_CRUISE_CONTROL  0x300U
#define DBC_FRAME_DLC          8U
#define CRUISE_TX_PERIOD_MS    100U
#define TWAI_APP_ALERTS        (TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED | \
                                TWAI_ALERT_TX_FAILED | TWAI_ALERT_TX_SUCCESS | \
                                TWAI_ALERT_BUS_ERROR)

static const char TAG[] = "cluster_dbc";
static bt_vehicle_data_t s_vehicle_data;

static const char *seta_to_string(uint8_t value)
{
    static const char *const labels[] = {"Desligado", "Esquerda", "Direita", "Alerta"};
    return value < (sizeof(labels) / sizeof(labels[0])) ? labels[value] : "Desconhecido";
}

static const char *farol_to_string(uint8_t value)
{
    static const char *const labels[] = {"Desligado", "Baixo", "Medio", "Alto", "Erro"};
    return value < (sizeof(labels) / sizeof(labels[0])) ? labels[value] : "Desconhecido";
}

static void decode_ecm(const twai_message_t *frame)
{
    const uint16_t rotacao_raw = (uint16_t)frame->data[2] |
                                 ((uint16_t)(frame->data[3] & 0x3FU) << 8U);

    s_vehicle_data.temperatura_motor_c = frame->data[0];
    s_vehicle_data.velocidade_kmh = frame->data[1];
    s_vehicle_data.rotacao_rpm = rotacao_raw;

    oled_set_ecm_data(frame->data[0], frame->data[1], rotacao_raw);

    ESP_LOGI(TAG, "ECM 0x100: Temp_Motor=%u C, Velocidade=%u km/h, Rotacao=%u rpm",
             (unsigned)frame->data[0], (unsigned)frame->data[1], (unsigned)rotacao_raw);
}

static void decode_bcm(const twai_message_t *frame)
{
    const uint8_t farol = frame->data[0] & 0x07U;
    const uint8_t freio = (frame->data[0] >> 3U) & 0x01U;
    const uint8_t porta = (frame->data[0] >> 4U) & 0x01U;
    const uint8_t seta = (frame->data[0] >> 5U) & 0x03U;
    const uint8_t iluminacao = frame->data[1] & 0x7FU;

    s_vehicle_data.farol = farol;
    s_vehicle_data.freio_acionado = freio != 0U;
    s_vehicle_data.porta_aberta = porta != 0U;
    s_vehicle_data.seta = seta;
    s_vehicle_data.iluminacao_pct = iluminacao;

    oled_set_bcm_data(farol, freio, porta, seta);

    ESP_LOGI(TAG, "BCM 0x200: Farol=%s, Freio=%s, Porta=%s, Seta_E_D=%s, Iluminacao=%u%%",
             farol_to_string(farol), freio ? "Acionado" : "Nao Acionado",
             porta ? "Aberta" : "Fechada", seta_to_string(seta), (unsigned)iluminacao);
}

static void log_frame(const twai_message_t *frame)
{
    if (frame->rtr) {
        ESP_LOGW(TAG, "Frame remoto ignorado: ID=0x%" PRIx32, frame->identifier);
        return;
    }

    switch (frame->identifier) {
    case DBC_ID_ECM:
        if (frame->extd || frame->data_length_code != DBC_FRAME_DLC) {
            ESP_LOGW(TAG, "Frame ECM fora do DBC: formato=%s DLC=%u",
                     frame->extd ? "estendido" : "padrao", (unsigned)frame->data_length_code);
            return;
        }
        decode_ecm(frame);
        break;
    case DBC_ID_BCM:
        if (frame->extd || frame->data_length_code != DBC_FRAME_DLC) {
            ESP_LOGW(TAG, "Frame BCM fora do DBC: formato=%s DLC=%u",
                     frame->extd ? "estendido" : "padrao", (unsigned)frame->data_length_code);
            return;
        }
        decode_bcm(frame);
        break;
    case DBC_ID_CRUISE_CONTROL:
        if (frame->extd || frame->data_length_code != DBC_FRAME_DLC) {
            ESP_LOGW(TAG, "Frame CruiseControl fora do DBC: formato=%s DLC=%u",
                     frame->extd ? "estendido" : "padrao", (unsigned)frame->data_length_code);
            return;
        }
        ESP_LOGI(TAG, "CruiseControl 0x300 RX: Velocidade_Cruise=%u km/h, Cruise_Ativo=%u",
                 (unsigned)frame->data[0], (unsigned)(frame->data[1] & 0x01U));
        break;
    default:
        ESP_LOGI(TAG, "CAN RX: ID=0x%" PRIx32 " DLC=%u%s",
                 frame->identifier, (unsigned)frame->data_length_code,
                 frame->extd ? " estendido" : " padrao");
        break;
    }
}

/* O Cluster e o transmissor do ID 0x300 conforme o DBC. Inicialmente, o
 * controle de cruzeiro fica desligado; os valores podem ser alterados aqui. */
static void transmit_cruise_control(void)
{
    twai_message_t frame = {
        .identifier = DBC_ID_CRUISE_CONTROL,
        .extd = 0,
        .rtr = 0,
        .data_length_code = DBC_FRAME_DLC,
        .data = {btn_cruise_speed(), (uint8_t)btn_cruise_active(), 0, 0, 0, 0, 0, 0},
    };

    const esp_err_t err = twai_transmit(&frame, pdMS_TO_TICKS(20));
    if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
        ESP_LOGW(TAG, "Falha ao transmitir CruiseControl: %s", esp_err_to_name(err));
    }
}

/* Task exclusiva da rede CAN. BT, OLED e ADC nunca podem atrasar RX/TX. */
static void can_task(void *arg)
{
    (void)arg;
    bool can_tx_enabled = true;
    TickType_t last_tx_tick = xTaskGetTickCount();
    TickType_t last_status_tick = last_tx_tick;
    int64_t last_odometer_update_us = esp_timer_get_time();

    for (;;) {
        twai_message_t frame;
        if (twai_receive(&frame, pdMS_TO_TICKS(2)) == ESP_OK) {
            log_frame(&frame);
        }

        const int64_t odometer_now_us = esp_timer_get_time();
        if (odometer_now_us > last_odometer_update_us) {
            s_vehicle_data.odometro_km +=
                (double)s_vehicle_data.velocidade_kmh *
                (double)(odometer_now_us - last_odometer_update_us) / 3600000000.0;
            last_odometer_update_us = odometer_now_us;
        }

        uint32_t alerts = 0;
        if (twai_read_alerts(&alerts, 0) == ESP_OK) {
            if (alerts & TWAI_ALERT_BUS_OFF) {
                can_tx_enabled = false;
                ESP_LOGE(TAG, "TWAI em BUS-OFF; iniciando recuperacao");
                (void)twai_initiate_recovery();
            }

            if (alerts & TWAI_ALERT_BUS_RECOVERED) {
                ESP_LOGI(TAG, "Barramento recuperado; reiniciando TWAI");
                if (twai_start() == ESP_OK) {
                    can_tx_enabled = true;
                }
            }

            if (alerts & TWAI_ALERT_TX_FAILED) {
                ESP_LOGW(TAG, "Uma transmissao CAN falhou");
            }
            if (alerts & TWAI_ALERT_TX_SUCCESS) {
                ESP_LOGI(TAG, "CAN TX OK: CruiseControl 0x300");
            }
            if (alerts & TWAI_ALERT_BUS_ERROR) {
                ESP_LOGW(TAG, "Erro detectado no barramento CAN");
            }
        }

        const TickType_t now = xTaskGetTickCount();
        if ((TickType_t)(now - last_status_tick) >= pdMS_TO_TICKS(5000U)) {
            twai_status_info_t status;
            if (twai_get_status_info(&status) == ESP_OK) {
                const char *state_name;
                switch (status.state) {
                case TWAI_STATE_STOPPED: state_name = "STOPPED"; break;
                case TWAI_STATE_RUNNING: state_name = "RUNNING"; break;
                case TWAI_STATE_BUS_OFF: state_name = "BUS-OFF"; break;
                case TWAI_STATE_RECOVERING: state_name = "RECOVERING"; break;
                default: state_name = "DESCONHECIDO"; break;
                }
                ESP_LOGI(TAG,
                         "CAN STATUS: %s | RX=%lu TX=%lu | erros TX=%lu RX=%lu | TX falhas=%lu RX perdidos=%lu",
                         state_name,
                         (unsigned long)status.msgs_to_rx,
                         (unsigned long)status.msgs_to_tx,
                         (unsigned long)status.tx_error_counter,
                         (unsigned long)status.rx_error_counter,
                         (unsigned long)status.tx_failed_count,
                         (unsigned long)status.rx_missed_count);
            }
            last_status_tick = now;
        }

        if (can_tx_enabled &&
            (TickType_t)(now - last_tx_tick) >= pdMS_TO_TICKS(CRUISE_TX_PERIOD_MS)) {
            transmit_cruise_control();
            last_tx_tick = now;
        }

        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void app_main(void)
{
    twai_general_config_t general_config =
        TWAI_GENERAL_CONFIG_DEFAULT(TWAI_APP_TX_GPIO, TWAI_APP_RX_GPIO, TWAI_MODE_NORMAL);
    const twai_timing_config_t timing_config = TWAI_TIMING_CONFIG_500KBITS();
    const twai_filter_config_t filter_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    general_config.alerts_enabled = TWAI_APP_ALERTS;

    esp_log_level_set("*", ESP_LOG_INFO);
    ESP_LOGI(TAG, "Monitor serial ativo: baud 115200");
    ESP_LOGI(TAG, "Cluster DBC: TX GPIO%d, RX GPIO%d, CAN 500 kbit/s",
             TWAI_APP_TX_GPIO, TWAI_APP_RX_GPIO);

    potenciometros_init();
    buzzer_init();
    btn_init();

    ESP_ERROR_CHECK(twai_driver_install(&general_config, &timing_config, &filter_config));
    ESP_ERROR_CHECK(twai_start());

    BaseType_t can_task_created = xTaskCreatePinnedToCore(
        can_task, "can_priority_task", 4096, NULL,
        TWAI_APP_TASK_PRIORITY, NULL, TWAI_APP_TASK_CORE_ID);
    if (can_task_created != pdPASS) {
        ESP_LOGE(TAG, "Falha ao criar tarefa prioritaria CAN");
        return;
    }

    const esp_err_t bt_err = bt_init();
    if (bt_err != ESP_OK) {
        ESP_LOGW(TAG, "Bluetooth indisponivel; CAN continua ativo: %s", esp_err_to_name(bt_err));
    }

    const esp_err_t oled_err = oled_init();
    if (oled_err != ESP_OK) {
        ESP_LOGW(TAG, "OLED indisponivel; CAN continua ativo: %s", esp_err_to_name(oled_err));
    }

    ESP_LOGI(TAG, "Recebendo ECM 0x100 e BCM 0x200; transmitindo CruiseControl 0x300");

    TickType_t last_bt_tick = xTaskGetTickCount();
    for (;;) {
        uint16_t combustivel_raw = 0U;
        uint16_t iluminacao_raw = 0U;
        uint8_t combustivel_pct = 0U;
        uint8_t iluminacao_pct = 0U;
        potenciometros_leitura_tudo(&combustivel_raw, &iluminacao_raw,
                                   &combustivel_pct, &iluminacao_pct);
        oled_set_potenciometros(combustivel_pct, iluminacao_pct);
        buzzer_update_combustivel(combustivel_pct);
        s_vehicle_data.combustivel_pct = combustivel_pct;
        s_vehicle_data.cruise_ativo = btn_cruise_active();
        s_vehicle_data.velocidade_cruise_kmh = btn_cruise_speed();

        ESP_LOGI(TAG, "POT: combustivel=%u%% (%u), iluminacao=%u%% (%u)",
                 (unsigned)combustivel_pct, (unsigned)combustivel_raw,
                 (unsigned)iluminacao_pct, (unsigned)iluminacao_raw);

        const TickType_t now = xTaskGetTickCount();
        if ((TickType_t)(now - last_bt_tick) >= pdMS_TO_TICKS(CRUISE_TX_PERIOD_MS)) {
            bt_update_data(&s_vehicle_data);
            last_bt_tick = now;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
