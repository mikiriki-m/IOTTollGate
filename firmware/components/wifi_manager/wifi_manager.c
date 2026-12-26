#include "wifi_manager.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "sdkconfig.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_NVS_NAMESPACE "wifi_cfg"
#define WIFI_NVS_KEY_SSID  "ssid"
#define WIFI_NVS_KEY_PASS  "pass"

static const char *TAG = "WIFI_MANAGER";

static EventGroupHandle_t wifi_event_group = NULL;
static esp_netif_t *wifi_netif = NULL;
static bool initialized = false;
static bool started = false;

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi started; connecting...");
        esp_err_t err = esp_wifi_connect();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Initial connect failed: %s", esp_err_to_name(err));
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(wifi_event_group, WIFI_CONNECTED_BIT);
        ESP_LOGW(TAG, "Wi-Fi disconnected");

        if (started) {
            esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Reconnect failed: %s", esp_err_to_name(err));
            }
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_manager_save_credentials(const char *ssid, const char *password)
{
    if (ssid == NULL || strlen(ssid) == 0 || strlen(ssid) >= 32) {
        return ESP_ERR_INVALID_ARG;
    }
    if (password != NULL && strlen(password) >= 64) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(WIFI_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(nvs, WIFI_NVS_KEY_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(nvs, WIFI_NVS_KEY_PASS, password ? password : "");
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }

    nvs_close(nvs);
    return err;
}

// Load credentials from NVS; on first boot, seed NVS from Kconfig defaults
static esp_err_t wifi_load_credentials(char *ssid, size_t ssid_len,
                                       char *pass, size_t pass_len)
{
    nvs_handle_t nvs;
    if (nvs_open(WIFI_NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        size_t s_len = ssid_len;
        size_t p_len = pass_len;
        esp_err_t s_err = nvs_get_str(nvs, WIFI_NVS_KEY_SSID, ssid, &s_len);
        esp_err_t p_err = nvs_get_str(nvs, WIFI_NVS_KEY_PASS, pass, &p_len);
        nvs_close(nvs);

        if (s_err == ESP_OK && strlen(ssid) > 0) {
            if (p_err != ESP_OK) {
                pass[0] = '\0';
            }
            ESP_LOGI(TAG, "Loaded Wi-Fi credentials from NVS (SSID: %s)", ssid);
            return ESP_OK;
        }
    }

    // Fallback to Kconfig defaults on first boot and persist them to NVS
    if (strlen(CONFIG_WIFI_MANAGER_SSID) == 0 ||
        strlen(CONFIG_WIFI_MANAGER_SSID) >= ssid_len ||
        strlen(CONFIG_WIFI_MANAGER_PASSWORD) >= pass_len) {
        ESP_LOGE(TAG, "No Wi-Fi credentials in NVS and invalid Kconfig defaults");
        return ESP_ERR_INVALID_ARG;
    }

    strncpy(ssid, CONFIG_WIFI_MANAGER_SSID, ssid_len - 1);
    ssid[ssid_len - 1] = '\0';
    strncpy(pass, CONFIG_WIFI_MANAGER_PASSWORD, pass_len - 1);
    pass[pass_len - 1] = '\0';

    if (wifi_manager_save_credentials(ssid, pass) == ESP_OK) {
        ESP_LOGI(TAG, "Seeded NVS with default Wi-Fi credentials (SSID: %s)", ssid);
    }
    return ESP_OK;
}

esp_err_t wifi_manager_init(void)
{
    if (initialized) {
        return ESP_OK;
    }

    esp_err_t err = esp_netif_init();
    if (err != ESP_OK) return err;

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    wifi_netif = esp_netif_create_default_wifi_sta();
    if (wifi_netif == NULL) return ESP_FAIL;

    wifi_event_group = xEventGroupCreate();
    if (wifi_event_group == NULL) return ESP_ERR_NO_MEM;

    wifi_init_config_t wifi_config = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifi_config);
    if (err != ESP_OK) return err;

    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL);
    if (err != ESP_OK) return err;

    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL);
    if (err != ESP_OK) return err;

    char ssid[32] = {0};
    char pass[64] = {0};
    err = wifi_load_credentials(ssid, sizeof(ssid), pass, sizeof(pass));
    if (err != ESP_OK) return err;

    wifi_config_t sta_config = {0};
    memcpy(sta_config.sta.ssid, ssid, strlen(ssid));
    memcpy(sta_config.sta.password, pass, strlen(pass));
    sta_config.sta.threshold.authmode = (strlen(pass) > 0) ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;

    err = esp_wifi_set_config(WIFI_IF_STA, &sta_config);
    if (err != ESP_OK) return err;

    initialized = true;
    ESP_LOGI(TAG, "Wi-Fi manager initialized");
    return ESP_OK;
}

esp_err_t wifi_manager_start(void)
{
    if (!initialized) return ESP_ERR_INVALID_STATE;
    if (started) return ESP_OK;

    started = true;
    esp_err_t err = esp_wifi_start();
    if (err != ESP_OK) {
        started = false;
        return err;
    }

    ESP_LOGI(TAG, "Wi-Fi started");
    return ESP_OK;
}

bool wifi_manager_is_connected(void)
{
    if (wifi_event_group == NULL) return false;
    return (xEventGroupGetBits(wifi_event_group) & WIFI_CONNECTED_BIT) != 0;
}

esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms)
{
    if (!initialized || !started) return ESP_ERR_INVALID_STATE;

    TickType_t ticks = (timeout_ms == 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    if (ticks == 0) ticks = 1;

    EventBits_t bits = xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_BIT,
                                           pdFALSE, pdTRUE, ticks);
    return ((bits & WIFI_CONNECTED_BIT) != 0) ? ESP_OK : ESP_ERR_TIMEOUT;
}
