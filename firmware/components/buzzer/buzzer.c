#include "buzzer.h"
#include <stdbool.h>
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "BUZZER";

static esp_timer_handle_t beep_timer = NULL;
static bool buzzer_ready = false;

// Automatically turns the buzzer off when a timed beep finishes
static void beep_timer_cb(void *arg) {
    (void)arg;
    gpio_set_level(BUZZER_GPIO_PIN, 0);
}

esp_err_t buzzer_init(void) {
    if (buzzer_ready) {
        return ESP_OK;
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << BUZZER_GPIO_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Buzzer GPIO config failed: %s", esp_err_to_name(err));
        return err;
    }

    gpio_set_level(BUZZER_GPIO_PIN, 0);

    const esp_timer_create_args_t timer_args = {
        .callback = beep_timer_cb,
        .name = "buzzer_beep",
    };

    err = esp_timer_create(&timer_args, &beep_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create buzzer timer: %s", esp_err_to_name(err));
        return err;
    }

    buzzer_ready = true;
    ESP_LOGI(TAG, "Buzzer initialized (GPIO=%d)", BUZZER_GPIO_PIN);
    return ESP_OK;
}

void buzzer_on(void) {
    if (!buzzer_ready) {
        return;
    }
    esp_timer_stop(beep_timer);
    gpio_set_level(BUZZER_GPIO_PIN, 1);
}

void buzzer_off(void) {
    if (!buzzer_ready) {
        return;
    }
    esp_timer_stop(beep_timer);
    gpio_set_level(BUZZER_GPIO_PIN, 0);
}

// Non-blocking beep: turns buzzer ON and schedules automatic turn-off
void buzzer_beep(uint32_t duration_ms) {
    if (!buzzer_ready || duration_ms == 0) {
        return;
    }

    esp_timer_stop(beep_timer);
    gpio_set_level(BUZZER_GPIO_PIN, 1);

    esp_err_t err = esp_timer_start_once(beep_timer, (uint64_t)duration_ms * 1000ULL);
    if (err != ESP_OK) {
        gpio_set_level(BUZZER_GPIO_PIN, 0);
        ESP_LOGW(TAG, "Failed to start beep timer: %s", esp_err_to_name(err));
    }
}
