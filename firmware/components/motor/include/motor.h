#ifndef MOTOR_H
#define MOTOR_H

#include "driver/gpio.h"
#include "esp_err.h"

#define MOTOR_GPIO_IN1   GPIO_NUM_14
#define MOTOR_GPIO_IN2   GPIO_NUM_13
#define MOTOR_GPIO_IN3   GPIO_NUM_12
#define MOTOR_GPIO_IN4   GPIO_NUM_11

#define STEPS_FOR_90_DEG 512
#define STEP_DELAY_MS    10

typedef enum {
    GATE_CLOSED = 0,
    GATE_OPENING,
    GATE_OPEN,
    GATE_CLOSING,
} gate_state_t;

esp_err_t motor_init(void);
void open_gate(void);
void close_gate(void);
gate_state_t motor_get_state(void);

#endif
