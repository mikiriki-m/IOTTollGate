#ifndef SENSOR_H
#define SENSOR_H

#include "driver/gpio.h"
#include "esp_err.h"

#define TRIG_PIN GPIO_NUM_7
#define ECHO_PIN GPIO_NUM_6

#define SENSOR_MIN_RANGE_CM 2.0f
#define SENSOR_MAX_RANGE_CM 400.0f

esp_err_t sensor_init(void);
float sensor_measure_cm(void);

#endif
