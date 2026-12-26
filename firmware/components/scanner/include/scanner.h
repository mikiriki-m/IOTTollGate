#ifndef SCANNER_H
#define SCANNER_H

#include <stdbool.h>
#include <stddef.h>
#include "driver/gpio.h"
#include "esp_err.h"

#define RFID_SPI_MISO_PIN    20
#define RFID_SPI_MOSI_PIN    21
#define RFID_SPI_SCK_PIN     47
#define RFID_SPI_SDA_PIN     48
#define RFID_RST_PIN         19

// 500 kHz is more reliable than 1 MHz over breadboard jumper wires
#define RFID_SPI_CLOCK_HZ    500000
#define RFID_POLL_INTERVAL_MS 200

// Up to 10-byte UID -> 20 hex chars + null terminator
#define RFID_UID_STR_MAX_LEN 21

// Ignore cached scans older than 2 seconds to prevent stale ("ghost") reads
#define RFID_UID_MAX_AGE_MS  2000

esp_err_t rfid_init(void);
esp_err_t rfid_resume(void);
esp_err_t rfid_pause(void);
void rfid_flush(void);
bool rfid_scan_uid(char *out_uid, size_t out_size);

#endif
