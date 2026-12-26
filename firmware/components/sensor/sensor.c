#include "sensor.h"
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

static const char *TAG = "SENSOR";

// 50 ms covers the HC-SR04's ~38 ms no-echo pulse without false timeouts
#define SENSOR_WAIT_TIMEOUT_MS 50
#define SENSOR_COOLDOWN_MS     60
#define SENSOR_MUTEX_WAIT_MS   100

static SemaphoreHandle_t echo_sem = NULL;
static SemaphoreHandle_t sensor_mutex = NULL;
static bool sensor_ready = false;

static volatile int64_t echo_start_us = 0;
static volatile int64_t echo_end_us = 0;
static volatile bool measuring = false;
static int64_t last_trigger_us = 0;

// Capture ECHO rising and falling edge timestamps accurately in ISR context
static void IRAM_ATTR echo_isr_handler(void *arg) {
    (void)arg;
    if (!measuring) {
        return;
    }

    int64_t now = esp_timer_get_time();
    if (gpio_get_level(ECHO_PIN) == 1) {
        echo_start_us = now;
    } else if (echo_start_us > 0) {
        echo_end_us = now;
        measuring = false;
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(echo_sem, &woken);
        if (woken) {
            portYIELD_FROM_ISR();
        }
    }
}

esp_err_t sensor_init(void) {
    if (sensor_ready) {
        return ESP_OK;
    }

    if (echo_sem == NULL) {
        echo_sem = xSemaphoreCreateBinary();
        if (echo_sem == NULL) {
            ESP_LOGE(TAG, "Failed to create echo semaphore");
            return ESP_ERR_NO_MEM;
        }
    }

    if (sensor_mutex == NULL) {
        sensor_mutex = xSemaphoreCreateMutex();
        if (sensor_mutex == NULL) {
            ESP_LOGE(TAG, "Failed to create sensor mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    gpio_config_t trig_conf = {
        .pin_bit_mask = (1ULL << TRIG_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&trig_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TRIG GPIO config failed: %s", esp_err_to_name(err));
        return err;
    }
    gpio_set_level(TRIG_PIN, 0);

    gpio_config_t echo_conf = {
        .pin_bit_mask = (1ULL << ECHO_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    err = gpio_config(&echo_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ECHO GPIO config failed: %s", esp_err_to_name(err));
        return err;
    }

    // ESP_ERR_INVALID_STATE means another component already installed the ISR service
    err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "GPIO ISR service install failed: %s", esp_err_to_name(err));
        return err;
    }

    err = gpio_isr_handler_add(ECHO_PIN, echo_isr_handler, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to attach ECHO ISR: %s", esp_err_to_name(err));
        return err;
    }

    sensor_ready = true;
    ESP_LOGI(TAG, "Ultrasonic sensor initialized (TRIG=%d, ECHO=%d)", TRIG_PIN, ECHO_PIN);
    return ESP_OK;
}

float sensor_measure_cm(void) {
    if (!sensor_ready || sensor_mutex == NULL) {
        return -1.0f;
    }

    if (xSemaphoreTake(sensor_mutex, pdMS_TO_TICKS(SENSOR_MUTEX_WAIT_MS)) != pdTRUE) {
        return -1.0f;
    }

    // Enforce >= 60 ms gap between pings so previous acoustic echoes die out
    if (last_trigger_us > 0) {
        int64_t elapsed_ms = (esp_timer_get_time() - last_trigger_us) / 1000;
        if (elapsed_ms < SENSOR_COOLDOWN_MS) {
            vTaskDelay(pdMS_TO_TICKS(SENSOR_COOLDOWN_MS - elapsed_ms) + 1);
        }
    }

    // Check if ECHO is genuinely stuck HIGH before triggering
    if (gpio_get_level(ECHO_PIN) == 1) {
        ESP_LOGW(TAG, "ECHO (GPIO %d) stuck HIGH before trigger", ECHO_PIN);
        xSemaphoreGive(sensor_mutex);
        return -2.0f;
    }

    // Clear any stale semaphore signal and arm the ISR
    xSemaphoreTake(echo_sem, 0);
    echo_start_us = 0;
    echo_end_us = 0;
    measuring = true;

    // Send 10 us HIGH trigger pulse
    gpio_set_level(TRIG_PIN, 0);
    esp_rom_delay_us(2);
    gpio_set_level(TRIG_PIN, 1);
    esp_rom_delay_us(10);
    gpio_set_level(TRIG_PIN, 0);
    last_trigger_us = esp_timer_get_time();

    // Sleep while waiting for the falling edge (frees CPU for Wi-Fi/MQTT/RFID)
    if (xSemaphoreTake(echo_sem, pdMS_TO_TICKS(SENSOR_WAIT_TIMEOUT_MS)) != pdTRUE) {
        measuring = false;
        xSemaphoreGive(sensor_mutex);
        return -1.0f;
    }

    int64_t duration_us = echo_end_us - echo_start_us;
    xSemaphoreGive(sensor_mutex);

    // Speed of sound: ~0.0343 cm/us (divide by 2 for round-trip)
    float distance_cm = (duration_us * 0.0343f) / 2.0f;

    // Filter out-of-range readings (including the HC-SR04's ~38 ms no-echo pulse)
    if (distance_cm < SENSOR_MIN_RANGE_CM || distance_cm > SENSOR_MAX_RANGE_CM) {
        return -1.0f;
    }

    return distance_cm;
}
