#include "motor.h"
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"

static const char *TAG = "MOTOR";

// 2-phase full-step sequence for maximum torque
static const uint8_t step_sequence[4][4] = {
    {1, 1, 0, 0},
    {0, 1, 1, 0},
    {0, 0, 1, 1},
    {1, 0, 0, 1}
};

static SemaphoreHandle_t motor_mutex = NULL;
static bool motor_ready = false;
static int current_step = 0; // 0 = closed, STEPS_FOR_90_DEG = open
static volatile gate_state_t gate_state = GATE_CLOSED;

static void motor_set_step(int step_idx) {
    int phase = step_idx & 0x03;
    gpio_set_level(MOTOR_GPIO_IN1, step_sequence[phase][0]);
    gpio_set_level(MOTOR_GPIO_IN2, step_sequence[phase][1]);
    gpio_set_level(MOTOR_GPIO_IN3, step_sequence[phase][2]);
    gpio_set_level(MOTOR_GPIO_IN4, step_sequence[phase][3]);
}

// De-energize all coils after moving so the motor doesn't overheat
static void motor_stop(void) {
    gpio_set_level(MOTOR_GPIO_IN1, 0);
    gpio_set_level(MOTOR_GPIO_IN2, 0);
    gpio_set_level(MOTOR_GPIO_IN3, 0);
    gpio_set_level(MOTOR_GPIO_IN4, 0);
}

static TickType_t motor_step_ticks(void) {
    TickType_t ticks = pdMS_TO_TICKS(STEP_DELAY_MS);
    return (ticks > 0) ? ticks : 1;
}

esp_err_t motor_init(void) {
    if (motor_ready) {
        return ESP_OK;
    }

    if (motor_mutex == NULL) {
        motor_mutex = xSemaphoreCreateMutex();
        if (motor_mutex == NULL) {
            ESP_LOGE(TAG, "Failed to create motor mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << MOTOR_GPIO_IN1) | (1ULL << MOTOR_GPIO_IN2) |
                        (1ULL << MOTOR_GPIO_IN3) | (1ULL << MOTOR_GPIO_IN4),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Motor GPIO config failed: %s", esp_err_to_name(err));
        return err;
    }

    motor_stop();
    current_step = 0;
    gate_state = GATE_CLOSED;
    motor_ready = true;
    ESP_LOGI(TAG, "Stepper motor initialized (IN1=%d IN2=%d IN3=%d IN4=%d)",
             MOTOR_GPIO_IN1, MOTOR_GPIO_IN2, MOTOR_GPIO_IN3, MOTOR_GPIO_IN4);
    return ESP_OK;
}

void open_gate(void) {
    if (!motor_ready || motor_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(motor_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    if (current_step >= STEPS_FOR_90_DEG) {
        gate_state = GATE_OPEN;
        xSemaphoreGive(motor_mutex);
        return;
    }

    ESP_LOGI(TAG, "Opening gate...");
    gate_state = GATE_OPENING;
    TickType_t ticks = motor_step_ticks();

    while (current_step < STEPS_FOR_90_DEG) {
        motor_set_step(current_step);
        current_step++;
        vTaskDelay(ticks);
    }

    motor_stop();
    gate_state = GATE_OPEN;
    ESP_LOGI(TAG, "Gate open");
    xSemaphoreGive(motor_mutex);
}

void close_gate(void) {
    if (!motor_ready || motor_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(motor_mutex, portMAX_DELAY) != pdTRUE) {
        return;
    }

    if (current_step <= 0) {
        gate_state = GATE_CLOSED;
        xSemaphoreGive(motor_mutex);
        return;
    }

    ESP_LOGI(TAG, "Closing gate...");
    gate_state = GATE_CLOSING;
    TickType_t ticks = motor_step_ticks();

    while (current_step > 0) {
        current_step--;
        motor_set_step(current_step);
        vTaskDelay(ticks);
    }

    motor_stop();
    gate_state = GATE_CLOSED;
    ESP_LOGI(TAG, "Gate closed");
    xSemaphoreGive(motor_mutex);
}

gate_state_t motor_get_state(void) {
    return gate_state;
}
