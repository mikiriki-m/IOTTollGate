#ifndef BUZZER_H
#define BUZZER_H

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_err.h"

// Note: GPIO 35 is shared with Octal PSRAM on 8 MB PSRAM ESP32-S3 modules
#define BUZZER_GPIO_PIN GPIO_NUM_35

esp_err_t buzzer_init(void);
void buzzer_on(void);
void buzzer_off(void);
void buzzer_beep(uint32_t duration_ms);

#endif
