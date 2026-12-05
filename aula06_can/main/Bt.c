#include "bt.h"

#include <stdio.h>
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "esp_log.h"
#include "esp_spp_api.h"
#include "freertos/FreeRTOS.h"
#include "nvs_flash.h"

#define BT_DEVICE_NAME "ESP32_Cluster"
#define BT_SERVICE_NAME "ESP32 Cluster"

static const char *TAG = "bt_cluster";
static volatile bool s_connected;
static volatile bool s_congested;
static volatile uint32_t s_connection_handle;
static portMUX_TYPE s_pending_event_lock = portMUX_INITIALIZER_UNLOCKED;
static bool s_trip_reset_pending;
static bool s_mute_state_pending = true;
static bool s_mute_state;

static bool take_trip_reset_request(void)
{
    bool pending;
    portENTER_CRITICAL(&s_pending_event_lock);
    pending = s_trip_reset_pending;
    s_trip_reset_pending = false;
    portEXIT_CRITICAL(&s_pending_event_lock);
    return pending;
}

static void restore_trip_reset_request(void)
{
    portENTER_CRITICAL(&s_pending_event_lock);
    s_trip_reset_pending = true;
    portEXIT_CRITICAL(&s_pending_event_lock);
}

static bool take_mute_state_request(bool *muted)
{
    bool pending;
    portENTER_CRITICAL(&s_pending_event_lock);
    pending = s_mute_state_pending;
    if (pending) {
        *muted = s_mute_state;
        s_mute_state_pending = false;
    }
    portEXIT_CRITICAL(&s_pending_event_lock);
    return pending;
}

static void restore_mute_state_request(void)
{
    portENTER_CRITICAL(&s_pending_event_lock);
    s_mute_state_pending = true;
    portEXIT_CRITICAL(&s_pending_event_lock);
}

static const char *seta_name(uint8_t value)
{
    static const char *const names[] = {"desligado", "esquerda", "direita", "alerta"};
    return value < (sizeof(names) / sizeof(names[0])) ? names[value] : "desligado";
}

static const char *farol_name(uint8_t value)
{
    static const char *const names[] = {"desligado", "baixo", "medio", "alto", "erro"};
    return value < (sizeof(names) / sizeof(names[0])) ? names[value] : "desligado";
}

static void spp_callback(esp_spp_cb_event_t event, esp_spp_cb_param_t *param)
{
    switch (event) {
    case ESP_SPP_INIT_EVT:
        if (param->init.status != ESP_SPP_SUCCESS) {
            ESP_LOGE(TAG, "Falha ao inicializar SPP: %d", param->init.status);
            return;
        }
        ESP_ERROR_CHECK(esp_spp_start_srv(ESP_SPP_SEC_AUTHENTICATE, ESP_SPP_ROLE_SLAVE,
                                          0, BT_SERVICE_NAME));
        break;

    case ESP_SPP_START_EVT:
        if (param->start.status != ESP_SPP_SUCCESS) {
            ESP_LOGE(TAG, "Falha ao iniciar servidor SPP: %d", param->start.status);
            return;
        }
        ESP_ERROR_CHECK(esp_bt_gap_set_device_name(BT_DEVICE_NAME));
        ESP_ERROR_CHECK(esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_GENERAL_DISCOVERABLE));
        ESP_LOGI(TAG, "Servidor SPP iniciado; dispositivo visivel como %s", BT_DEVICE_NAME);
        break;

    case ESP_SPP_SRV_OPEN_EVT:
        if (param->srv_open.status == ESP_SPP_SUCCESS) {
            s_connection_handle = param->srv_open.handle;
            s_congested = false;
            s_connected = true;
            portENTER_CRITICAL(&s_pending_event_lock);
            s_mute_state_pending = true;
            portEXIT_CRITICAL(&s_pending_event_lock);
            ESP_LOGI(TAG, "Aplicativo conectado por Bluetooth SPP: %02X:%02X:%02X:%02X:%02X:%02X",
                     param->srv_open.rem_bda[0], param->srv_open.rem_bda[1],
                     param->srv_open.rem_bda[2], param->srv_open.rem_bda[3],
                     param->srv_open.rem_bda[4], param->srv_open.rem_bda[5]);
        } else {
            ESP_LOGE(TAG, "Falha na conexao SPP: %d", param->srv_open.status);
        }
        break;

    case ESP_SPP_CLOSE_EVT:
        if (param->close.handle == s_connection_handle) {
            s_connected = false;
            s_congested = false;
            ESP_LOGI(TAG, "Conexao Bluetooth SPP encerrada");
        }
        break;

    case ESP_SPP_CONG_EVT:
        if (param->cong.handle == s_connection_handle) {
            s_congested = param->cong.cong;
        }
        break;

    default:
        break;
    }
}

esp_err_t bt_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS inconsistente; apagando e reinicializando");
        err = nvs_flash_erase();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Falha ao apagar NVS: %s", esp_err_to_name(err));
            return err;
        }
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao inicializar NVS para Bluetooth: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_bt_controller_mem_release(ESP_BT_MODE_BLE);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Falha ao liberar memoria BLE: %s", esp_err_to_name(err));
        return err;
    }

    esp_bt_controller_config_t controller_config = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    err = esp_bt_controller_init(&controller_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao inicializar controlador Bluetooth: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_bt_controller_enable(ESP_BT_MODE_CLASSIC_BT);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao ativar Bluetooth Classic: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_bluedroid_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao inicializar Bluedroid: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_bluedroid_enable();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao ativar Bluedroid: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_spp_register_callback(spp_callback);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao registrar callback SPP: %s", esp_err_to_name(err));
        return err;
    }

    const esp_spp_cfg_t spp_config = {
        .mode = ESP_SPP_MODE_CB,
        .enable_l2cap_ertm = false,
        .tx_buffer_size = 0,
    };
    err = esp_spp_enhanced_init(&spp_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao iniciar SPP: %s", esp_err_to_name(err));
        return err;
    }

    return ESP_OK;
}

void bt_request_trip_reset(void)
{
    portENTER_CRITICAL(&s_pending_event_lock);
    s_trip_reset_pending = true;
    portEXIT_CRITICAL(&s_pending_event_lock);
}

void bt_request_mute_state(bool muted)
{
    portENTER_CRITICAL(&s_pending_event_lock);
    s_mute_state = muted;
    s_mute_state_pending = true;
    portEXIT_CRITICAL(&s_pending_event_lock);
}

void bt_update_data(const bt_vehicle_data_t *data)
{
    if (data == NULL || !s_connected || s_congested) {
        return;
    }

    if (take_trip_reset_request()) {
        static const uint8_t payload[] = "{\"command\":\"reset_trip\"}\n";
        const esp_err_t err = esp_spp_write(s_connection_handle,
                                            (uint32_t)(sizeof(payload) - 1U),
                                            (uint8_t *)payload);
        if (err != ESP_OK) {
            restore_trip_reset_request();
            ESP_LOGW(TAG, "Falha ao enviar reset do trip por SPP: %s",
                     esp_err_to_name(err));
        }
        return;
    }

    bool muted;
    if (take_mute_state_request(&muted)) {
        static const uint8_t muted_payload[] = "{\"command\":\"mute\",\"muted\":true}\n";
        static const uint8_t sound_payload[] = "{\"command\":\"mute\",\"muted\":false}\n";
        const uint8_t *payload = muted ? muted_payload : sound_payload;
        const uint32_t length = muted
                                    ? (uint32_t)(sizeof(muted_payload) - 1U)
                                    : (uint32_t)(sizeof(sound_payload) - 1U);
        const esp_err_t err = esp_spp_write(s_connection_handle, length, (uint8_t *)payload);
        if (err != ESP_OK) {
            restore_mute_state_request();
            ESP_LOGW(TAG, "Falha ao enviar estado de mute por SPP: %s",
                     esp_err_to_name(err));
        }
        return;
    }

    const uint32_t odometer_tenths_km =
        data->odometro_km >= (double)(UINT32_MAX / 10U)
            ? UINT32_MAX
            : (uint32_t)(data->odometro_km * 10.0);
    char payload[256];
    const int length = snprintf(payload, sizeof(payload),
                                "{\"seta\":\"%s\",\"farol\":\"%s\","
                                "\"porta\":\"%s\",\"rotacao\":%u,"
                                "\"velocidade\":%u,\"cruise_control\":%s,"
                                "\"velocidade_cruise\":%u,\"temperatura_motor\":%u,"
                                "\"odometro\":%u.%u,\"combustivel\":%u,"
                                "\"iluminacao\":%u,\"freio\":%s}\n",
                                seta_name(data->seta), farol_name(data->farol),
                                data->porta_aberta ? "aberta" : "fechada",
                                (unsigned)data->rotacao_rpm,
                                (unsigned)data->velocidade_kmh,
                                data->cruise_ativo ? "true" : "false",
                                (unsigned)data->velocidade_cruise_kmh,
                                (unsigned)data->temperatura_motor_c,
                                (unsigned)(odometer_tenths_km / 10U),
                                (unsigned)(odometer_tenths_km % 10U),
                                (unsigned)data->combustivel_pct,
                                (unsigned)data->iluminacao_pct,
                                data->freio_acionado ? "true" : "false");
    if (length < 0 || (size_t)length >= sizeof(payload)) {
        ESP_LOGE(TAG, "Mensagem de telemetria excedeu o buffer");
        return;
    }

    const esp_err_t err = esp_spp_write(s_connection_handle, (uint32_t)length,
                                        (uint8_t *)payload);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Falha ao enviar telemetria SPP: %s", esp_err_to_name(err));
    }
}