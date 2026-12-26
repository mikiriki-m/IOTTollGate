#ifndef ECRAN_H
#define ECRAN_H

#include "driver/gpio.h"
#include "esp_err.h"

#define LCD_I2C_SDA_PIN GPIO_NUM_5
#define LCD_I2C_SCL_PIN GPIO_NUM_4
#define LCD_ADDR        0x27

esp_err_t ecran_init(void);
void ecran_show_welcome(void);
void ecran_show_success(const char *balance_str);
void ecran_show_insufficient_funds(void);
void ecran_show_error(const char *err_msg);

#endif
