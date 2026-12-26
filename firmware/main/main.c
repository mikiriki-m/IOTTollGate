#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "mqtt_client.h"
#include "cJSON.h"

#include "wifi_manager.h"
#include "ecran.h"
#include "buzzer.h"
#include "motor.h"
#include "scanner.h"
#include "sensor.h"

static const char *TAG = "MAIN";

#define GATE_ID                  1
#define GATE_ID_STR              "1"
#define MQTT_BROKER_URI          "mqtt://192.168.1.9:1883"
#define VEHICLE_THRESHOLD_CM     40.0f
#define GATE_OPEN_DURATION_MS    10000
#define AUTH_RESPONSE_TIMEOUT_MS 5000
#define TELEMETRY_INTERVAL_MS    30000

#define TOPIC_SCAN               "toll/" GATE_ID_STR "/scan"
#define TOPIC_RESPONSE           "toll/" GATE_ID_STR "/response"
#define TOPIC_TELEMETRY          "toll/" GATE_ID_STR "/telemetry"
#define TOPIC_CMD                "toll/" GATE_ID_STR "/cmd"

typedef enum {
    EVT_AUTH_RESPONSE,
    EVT_CMD_OPEN,
    EVT_CMD_CLOSE,
    EVT_CMD_MODE,
} app_evt_type_t;

typedef struct {
    app_evt_type_t type;
    bool authorized;
    char balance[16];
    char reason[17];
    char mode[8];
} app_event_t;

static esp_mqtt_client_handle_t mqtt_client = NULL;
static QueueHandle_t app_evt_queue = NULL;
static volatile bool mqtt_connected = false;
static char gate_mode[8] = "ENTRY";

static const char *gate_state_str(gate_state_t state) {
    switch (state) {
        case GATE_OPENING: return "OPENING";
        case GATE_OPEN:    return "OPEN";
        case GATE_CLOSING: return "CLOSING";
        default:           return "CLOSED";
    }
}

static void load_gate_mode_from_nvs(void) {
    nvs_handle_t nvs;
    if (nvs_open("gate_cfg", NVS_READONLY, &nvs) == ESP_OK) {
        size_t len = sizeof(gate_mode);
        if (nvs_get_str(nvs, "mode", gate_mode, &len) == ESP_OK) {
            ESP_LOGI(TAG, "Loaded gate mode from NVS: %s", gate_mode);
        }
        nvs_close(nvs);
    }
}

static void save_gate_mode_to_nvs(const char *mode) {
    nvs_handle_t nvs;
    if (nvs_open("gate_cfg", NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_set_str(nvs, "mode", mode);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

static void publish_telemetry(float distance_cm) {
    if (!mqtt_connected || mqtt_client == NULL) {
        return;
    }

    char payload[128];
    snprintf(payload, sizeof(payload),
             "{\"distance_cm\":%.1f,\"gate_state\":\"%s\",\"mode\":\"%s\"}",
             distance_cm, gate_state_str(motor_get_state()), gate_mode);

    esp_mqtt_client_publish(mqtt_client, TOPIC_TELEMETRY, payload, 0, 0, 0);
}

// Parse incoming MQTT JSON and forward lightweight events to the main task
static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            mqtt_connected = true;
            ESP_LOGI(TAG, "MQTT connected to %s", MQTT_BROKER_URI);
            esp_mqtt_client_subscribe(mqtt_client, TOPIC_RESPONSE, 1);
            esp_mqtt_client_subscribe(mqtt_client, TOPIC_CMD, 1);
            publish_telemetry(-1.0f);
            break;

        case MQTT_EVENT_DISCONNECTED:
            mqtt_connected = false;
            ESP_LOGW(TAG, "MQTT disconnected");
            break;

        case MQTT_EVENT_DATA: {
            if (event->data_len <= 0 || event->data_len >= 256) {
                break;
            }
            char json_buf[256];
            memcpy(json_buf, event->data, event->data_len);
            json_buf[event->data_len] = '\0';

            cJSON *root = cJSON_Parse(json_buf);
            if (root == NULL) {
                ESP_LOGW(TAG, "Invalid JSON on MQTT");
                break;
            }

            if (event->topic_len == (int)strlen(TOPIC_RESPONSE) &&
                strncmp(event->topic, TOPIC_RESPONSE, event->topic_len) == 0) {
                app_event_t evt = { .type = EVT_AUTH_RESPONSE };
                cJSON *auth = cJSON_GetObjectItem(root, "authorized");
                cJSON *bal = cJSON_GetObjectItem(root, "balance");
                cJSON *reason = cJSON_GetObjectItem(root, "reason");

                evt.authorized = cJSON_IsTrue(auth);
                if (cJSON_IsString(bal)) {
                    snprintf(evt.balance, sizeof(evt.balance), "%s", bal->valuestring);
                }
                if (cJSON_IsString(reason)) {
                    snprintf(evt.reason, sizeof(evt.reason), "%s", reason->valuestring);
                }
                xQueueSend(app_evt_queue, &evt, 0);
            } else if (event->topic_len == (int)strlen(TOPIC_CMD) &&
                       strncmp(event->topic, TOPIC_CMD, event->topic_len) == 0) {
                cJSON *action = cJSON_GetObjectItem(root, "action");
                cJSON *mode = cJSON_GetObjectItem(root, "mode");

                if (cJSON_IsString(action)) {
                    app_event_t evt = {0};
                    if (strcmp(action->valuestring, "open") == 0) {
                        evt.type = EVT_CMD_OPEN;
                        xQueueSend(app_evt_queue, &evt, 0);
                    } else if (strcmp(action->valuestring, "close") == 0) {
                        evt.type = EVT_CMD_CLOSE;
                        xQueueSend(app_evt_queue, &evt, 0);
                    }
                }
                if (cJSON_IsString(mode) &&
                    (strcmp(mode->valuestring, "ENTRY") == 0 || strcmp(mode->valuestring, "EXIT") == 0)) {
                    app_event_t evt = { .type = EVT_CMD_MODE };
                    snprintf(evt.mode, sizeof(evt.mode), "%s", mode->valuestring);
                    xQueueSend(app_evt_queue, &evt, 0);
                }
            }

            cJSON_Delete(root);
            break;
        }

        default:
            break;
    }
}

static void handle_app_event(const app_event_t *evt, float distance_cm) {
    switch (evt->type) {
        case EVT_AUTH_RESPONSE:
            if (evt->authorized) {
                ESP_LOGI(TAG, "Access GRANTED (bal=%s)", evt->balance[0] ? evt->balance : "OK");
                ecran_show_success(evt->balance[0] ? evt->balance : NULL);
                buzzer_beep(150);
                open_gate();
                publish_telemetry(distance_cm);
                vTaskDelay(pdMS_TO_TICKS(GATE_OPEN_DURATION_MS));
                close_gate();
                publish_telemetry(distance_cm);
            } else if (strcmp(evt->reason, "INSUFFICIENT_FUNDS") == 0) {
                ESP_LOGW(TAG, "Access DENIED: insufficient funds");
                ecran_show_insufficient_funds();
                buzzer_beep(600);
                vTaskDelay(pdMS_TO_TICKS(3000));
            } else {
                ESP_LOGW(TAG, "Access DENIED: %s", evt->reason[0] ? evt->reason : "ERROR");
                ecran_show_error(evt->reason[0] ? evt->reason : "ACCESS DENIED");
                buzzer_beep(600);
                vTaskDelay(pdMS_TO_TICKS(3000));
            }
            ecran_show_welcome();
            break;

        case EVT_CMD_OPEN:
            ESP_LOGI(TAG, "Remote command: OPEN");
            ecran_show_success("REMOTE");
            buzzer_beep(150);
            open_gate();
            publish_telemetry(distance_cm);
            break;

        case EVT_CMD_CLOSE:
            ESP_LOGI(TAG, "Remote command: CLOSE");
            close_gate();
            publish_telemetry(distance_cm);
            ecran_show_welcome();
            break;

        case EVT_CMD_MODE:
            snprintf(gate_mode, sizeof(gate_mode), "%s", evt->mode);
            save_gate_mode_to_nvs(gate_mode);
            ESP_LOGI(TAG, "Gate mode switched to: %s", gate_mode);
            publish_telemetry(distance_cm);
            break;
    }
}

static void mqtt_start(void) {
    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
    };
    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (mqtt_client == NULL) {
        ESP_LOGE(TAG, "Failed to init MQTT client");
        return;
    }
    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);
}

void app_main(void) {
    // Standard NVS init with recovery if flash partition is full or outdated
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    load_gate_mode_from_nvs();
    app_evt_queue = xQueueCreate(8, sizeof(app_event_t));

    // Initialize hardware modules safely
    if (buzzer_init() != ESP_OK) ESP_LOGW(TAG, "Buzzer init failed");
    if (ecran_init() != ESP_OK)  ESP_LOGW(TAG, "LCD init failed");
    if (motor_init() != ESP_OK)  ESP_LOGW(TAG, "Motor init failed");
    if (rfid_init() != ESP_OK) {
        ESP_LOGW(TAG, "RFID init failed");
    } else {
        rfid_pause(); // Only poll RFID while a vehicle is within 40 cm
    }
    if (sensor_init() != ESP_OK) ESP_LOGW(TAG, "Sensor init failed");

    // Connect Wi-Fi (credentials loaded from NVS) and start MQTT
    if (wifi_manager_init() == ESP_OK && wifi_manager_start() == ESP_OK) {
        wifi_manager_wait_connected(10000);
    }
    mqtt_start();

    ecran_show_welcome();
    ESP_LOGI(TAG, "Toll gate %d ready (mode=%s)", GATE_ID, gate_mode);

    bool vehicle_present = false;
    int64_t last_telemetry_us = 0;
    char uid[RFID_UID_STR_MAX_LEN];
    app_event_t evt;

    while (1) {
        float distance_cm = sensor_measure_cm();
        bool in_range = (distance_cm > 0.0f && distance_cm <= VEHICLE_THRESHOLD_CM);

        // Handle any remote MQTT commands arriving while idle
        while (xQueueReceive(app_evt_queue, &evt, 0) == pdTRUE) {
            handle_app_event(&evt, distance_cm);
        }

        // Periodic heartbeat telemetry
        int64_t now_us = esp_timer_get_time();
        if ((now_us - last_telemetry_us) >= (TELEMETRY_INTERVAL_MS * 1000LL)) {
            publish_telemetry(distance_cm);
            last_telemetry_us = now_us;
        }

        // Enable RFID only when a vehicle enters the 40 cm zone
        if (in_range && !vehicle_present) {
            vehicle_present = true;
            ESP_LOGI(TAG, "Vehicle detected at %.1f cm -> enabling RFID", distance_cm);
            publish_telemetry(distance_cm);
            rfid_flush();
            rfid_resume();
        } else if (!in_range && vehicle_present) {
            vehicle_present = false;
            ESP_LOGI(TAG, "Vehicle left -> pausing RFID");
            rfid_pause();
            publish_telemetry(distance_cm);
            ecran_show_welcome();
        }

        // On RFID scan, publish to MQTT and wait for backend authorization
        if (vehicle_present && rfid_scan_uid(uid, sizeof(uid))) {
            rfid_pause();

            if (!mqtt_connected) {
                ESP_LOGW(TAG, "MQTT offline; cannot validate UID %s", uid);
                ecran_show_error("SERVER OFFLINE");
                buzzer_beep(300);
                vTaskDelay(pdMS_TO_TICKS(2000));
                ecran_show_welcome();
            } else {
                char payload[128];
                snprintf(payload, sizeof(payload),
                         "{\"rfid_uid\":\"%s\",\"distance_cm\":%.1f}", uid, distance_cm);
                ESP_LOGI(TAG, "Publishing scan -> %s : %s", TOPIC_SCAN, payload);
                esp_mqtt_client_publish(mqtt_client, TOPIC_SCAN, payload, 0, 1, 0);

                // Wait for server response on toll/<gate_id>/response
                if (xQueueReceive(app_evt_queue, &evt, pdMS_TO_TICKS(AUTH_RESPONSE_TIMEOUT_MS)) == pdTRUE) {
                    handle_app_event(&evt, distance_cm);
                } else {
                    ESP_LOGW(TAG, "Timed out waiting for MQTT auth response");
                    ecran_show_error("SERVER TIMEOUT");
                    buzzer_beep(300);
                    vTaskDelay(pdMS_TO_TICKS(2000));
                    ecran_show_welcome();
                }
            }

            rfid_flush();
            vTaskDelay(pdMS_TO_TICKS(2000));
            if (vehicle_present) {
                rfid_resume();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
