#include <stdio.h>
#include <stdbool.h>
#include "ecran.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

static const char *TAG = "ECRAN";

// PCF8574 I2C backpack bit mapping
#define LCD_RS           0x01  // P0: 0 = command, 1 = data
#define LCD_RW           0x02  // P1: 0 = write
#define LCD_EN           0x04  // P2: enable pulse
#define LCD_BACKLIGHT    0x08  // P3: backlight ON

#define LCD_I2C_TIMEOUT_MS 20
#define LCD_MUTEX_WAIT_MS  100

static i2c_master_bus_handle_t bus_handle = NULL;
static i2c_master_dev_handle_t lcd_handle = NULL;
static SemaphoreHandle_t lcd_mutex = NULL;
static bool lcd_ready = false;

static esp_err_t lcd_write_raw(uint8_t val) {
    esp_err_t ret = i2c_master_transmit(lcd_handle, &val, 1, LCD_I2C_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C write 0x%02X failed: %s", val, esp_err_to_name(ret));
    }
    return ret;
}

// Send 4 bits (upper nibble) with an EN pulse so the HD44780 latches it
static esp_err_t lcd_send_nibble(uint8_t upper_nibble, bool is_data) {
    uint8_t base = (upper_nibble & 0xF0) | (is_data ? LCD_RS : 0x00) | LCD_BACKLIGHT;
    esp_err_t ret;

    ret = lcd_write_raw(base);
    if (ret != ESP_OK) return ret;
    esp_rom_delay_us(50);

    ret = lcd_write_raw(base | LCD_EN);
    if (ret != ESP_OK) return ret;
    esp_rom_delay_us(50);

    ret = lcd_write_raw(base);
    if (ret != ESP_OK) return ret;
    esp_rom_delay_us(100);

    return ESP_OK;
}

// Send an 8-bit command or character as two 4-bit transfers (high nibble first)
static esp_err_t lcd_send_byte(uint8_t data, bool is_data) {
    esp_err_t ret = lcd_send_nibble(data & 0xF0, is_data);
    if (ret != ESP_OK) return ret;
    return lcd_send_nibble((data << 4) & 0xF0, is_data);
}

static esp_err_t lcd_send_cmd(uint8_t cmd) {
    return lcd_send_byte(cmd, false);
}

static esp_err_t lcd_send_data(uint8_t data) {
    return lcd_send_byte(data, true);
}

static esp_err_t lcd_clear(void) {
    esp_err_t ret = lcd_send_cmd(0x01);
    if (ret != ESP_OK) return ret;
    // HD44780 clear command needs >= 1.52 ms (use us delay so tick rate doesn't matter)
    esp_rom_delay_us(2000);
    return ESP_OK;
}

static esp_err_t lcd_print(const char *str) {
    for (int i = 0; i < 16 && str[i] != '\0'; i++) {
        esp_err_t ret = lcd_send_data((uint8_t)str[i]);
        if (ret != ESP_OK) return ret;
    }
    return ESP_OK;
}

// Thread-safe helper that writes both 16-char rows without needing a full clear
static void lcd_show_lines(const char *line1, const char *line2) {
    if (!lcd_ready || lcd_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(lcd_mutex, pdMS_TO_TICKS(LCD_MUTEX_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "LCD mutex timeout");
        return;
    }

    char buf1[17];
    char buf2[17];
    snprintf(buf1, sizeof(buf1), "%-16.16s", line1 ? line1 : "");
    snprintf(buf2, sizeof(buf2), "%-16.16s", line2 ? line2 : "");

    // Bail out immediately on the first I2C error
    if (lcd_send_cmd(0x80) == ESP_OK && lcd_print(buf1) == ESP_OK &&
        lcd_send_cmd(0xC0) == ESP_OK) {
        lcd_print(buf2);
    }

    xSemaphoreGive(lcd_mutex);
}

esp_err_t ecran_init(void) {
    if (lcd_ready) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing I2C LCD...");

    if (lcd_mutex == NULL) {
        lcd_mutex = xSemaphoreCreateMutex();
        if (lcd_mutex == NULL) {
            ESP_LOGE(TAG, "Failed to create LCD mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = LCD_I2C_SCL_PIN,
        .sda_io_num = LCD_I2C_SDA_PIN,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &bus_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // Fail fast if the LCD is disconnected or not responding
    ret = i2c_master_probe(bus_handle, LCD_ADDR, 50);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "LCD not found at 0x%02X: %s", LCD_ADDR, esp_err_to_name(ret));
        goto fail;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = LCD_ADDR,
        .scl_speed_hz = 50000,
    };

    ret = i2c_master_bus_add_device(bus_handle, &dev_cfg, &lcd_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C add device failed: %s", esp_err_to_name(ret));
        goto fail;
    }

    // Wait for LCD power-up before sending reset sequence
    vTaskDelay(pdMS_TO_TICKS(100));

    // HD44780 4-bit mode reset sequence
    if ((ret = lcd_send_nibble(0x30, false)) != ESP_OK) goto fail;
    esp_rom_delay_us(5000);
    if ((ret = lcd_send_nibble(0x30, false)) != ESP_OK) goto fail;
    esp_rom_delay_us(5000);
    if ((ret = lcd_send_nibble(0x30, false)) != ESP_OK) goto fail;
    esp_rom_delay_us(5000);
    if ((ret = lcd_send_nibble(0x20, false)) != ESP_OK) goto fail;
    esp_rom_delay_us(2000);

    // Configure 2-line 5x8 font, display ON (no cursor), clear, and left-to-right entry
    if ((ret = lcd_send_cmd(0x28)) != ESP_OK) goto fail;
    esp_rom_delay_us(2000);
    if ((ret = lcd_send_cmd(0x0C)) != ESP_OK) goto fail;
    esp_rom_delay_us(2000);
    if ((ret = lcd_clear()) != ESP_OK) goto fail;
    if ((ret = lcd_send_cmd(0x06)) != ESP_OK) goto fail;
    esp_rom_delay_us(2000);

    lcd_ready = true;
    ecran_show_welcome();
    ESP_LOGI(TAG, "I2C LCD initialized");
    return ESP_OK;

fail:
    if (lcd_handle != NULL) {
        i2c_master_bus_rm_device(lcd_handle);
        lcd_handle = NULL;
    }
    if (bus_handle != NULL) {
        i2c_del_master_bus(bus_handle);
        bus_handle = NULL;
    }
    lcd_ready = false;
    ESP_LOGW(TAG, "LCD disabled due to init error (%s)", esp_err_to_name(ret));
    return ret;
}

void ecran_show_welcome(void) {
    lcd_show_lines("    WELCOME!    ", "PLEASE SCAN CARD");
}

void ecran_show_success(const char *balance_str) {
    char line2[17];
    snprintf(line2, sizeof(line2), "BAL: %s", balance_str ? balance_str : "OK");
    lcd_show_lines(" ACCESS GRANTED ", line2);
}

void ecran_show_insufficient_funds(void) {
    lcd_show_lines(" ACCESS DENIED  ", "NO FUNDS AVAIL  ");
}

void ecran_show_error(const char *err_msg) {
    lcd_show_lines(" SYSTEM ERROR   ", err_msg ? err_msg : "TRY AGAIN");
}
