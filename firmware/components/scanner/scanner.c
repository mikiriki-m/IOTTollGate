#include "scanner.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "rc522.h"
#include "driver/rc522_spi.h"
#include "rc522_picc.h"

static const char *TAG = "RFID_SCANNER";

typedef struct {
    char uid_str[RFID_UID_STR_MAX_LEN];
    int64_t timestamp_us;
} rfid_scan_entry_t;

static rc522_handle_t scanner_handle = NULL;
static rc522_driver_handle_t driver_handle = NULL;
static QueueHandle_t uid_queue = NULL;
static bool scanner_ready = false;
static bool scanner_polling = false;

static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t event_id, void *event_data) {
    (void)arg;
    (void)base;
    (void)event_id;

    rc522_picc_state_changed_event_t *event = (rc522_picc_state_changed_event_t *)event_data;
    if (event == NULL || event->picc == NULL) {
        return;
    }

    rc522_picc_t *picc = event->picc;
    ESP_LOGD(TAG, "PICC state: %d -> %d (uid_len=%d)", event->old_state, picc->state, picc->uid.length);

    // Capture full UID (4, 7, or 10 bytes) as uppercase hex when a tag becomes ACTIVE
    if (picc->state == RC522_PICC_STATE_ACTIVE && picc->uid.length > 0 && picc->uid.length <= 10) {
        rfid_scan_entry_t entry = { .timestamp_us = esp_timer_get_time() };
        for (int i = 0; i < picc->uid.length; i++) {
            snprintf(entry.uid_str + (i * 2), 3, "%02X", picc->uid.value[i]);
        }

        if (uid_queue != NULL) {
            xQueueOverwrite(uid_queue, &entry);
        }

        ESP_LOGI(TAG, "TAG DETECTED! UID: %s (%d bytes)", entry.uid_str, picc->uid.length);
    }
}

esp_err_t rfid_init(void) {
    if (scanner_ready) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing RC522 (SPI2 @ %d Hz | MISO=%d MOSI=%d SCK=%d CS=%d RST=%d)",
             RFID_SPI_CLOCK_HZ, RFID_SPI_MISO_PIN, RFID_SPI_MOSI_PIN,
             RFID_SPI_SCK_PIN, RFID_SPI_SDA_PIN, RFID_RST_PIN);

    if (uid_queue == NULL) {
        uid_queue = xQueueCreate(1, sizeof(rfid_scan_entry_t));
        if (uid_queue == NULL) {
            ESP_LOGE(TAG, "Failed to create UID queue");
            return ESP_ERR_NO_MEM;
        }
    }

    rc522_spi_config_t driver_config = {
        .host_id = SPI2_HOST,
        .bus_config = &(spi_bus_config_t){
            .miso_io_num = RFID_SPI_MISO_PIN,
            .mosi_io_num = RFID_SPI_MOSI_PIN,
            .sclk_io_num = RFID_SPI_SCK_PIN,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
        },
        .dev_config = {
            .clock_speed_hz = RFID_SPI_CLOCK_HZ,
            .spics_io_num = RFID_SPI_SDA_PIN,
        },
        .rst_io_num = RFID_RST_PIN,
    };

    esp_err_t ret = rc522_spi_create(&driver_config, &driver_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create RC522 SPI driver: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = rc522_driver_install(driver_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to install RC522 driver: %s", esp_err_to_name(ret));
        goto fail;
    }

    rc522_config_t scanner_config = {
        .driver = driver_handle,
        .poll_interval_ms = RFID_POLL_INTERVAL_MS,
    };

    ret = rc522_create(&scanner_config, &scanner_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create RC522 instance: %s", esp_err_to_name(ret));
        goto fail;
    }

    ret = rc522_register_events(scanner_handle, RC522_EVENT_PICC_STATE_CHANGED, on_picc_state_changed, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register RC522 events: %s", esp_err_to_name(ret));
        goto fail;
    }

    // Start once to run the RC522 hardware RW test & init
    ret = rc522_start(scanner_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start RC522 (check wiring/3.3V power): %s", esp_err_to_name(ret));
        goto fail;
    }

    scanner_ready = true;
    scanner_polling = true;
    ESP_LOGI(TAG, "RC522 initialized and ready");
    return ESP_OK;

fail:
    if (scanner_handle != NULL) {
        rc522_destroy(scanner_handle);
        scanner_handle = NULL;
    }
    if (driver_handle != NULL) {
        rc522_driver_uninstall(driver_handle);
        driver_handle = NULL;
    }
    scanner_ready = false;
    scanner_polling = false;
    return ret;
}

esp_err_t rfid_resume(void) {
    if (!scanner_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (scanner_polling) {
        return ESP_OK;
    }

    esp_err_t ret = rc522_start(scanner_handle);
    if (ret == ESP_OK) {
        scanner_polling = true;
    }
    return ret;
}

esp_err_t rfid_pause(void) {
    if (!scanner_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!scanner_polling) {
        return ESP_OK;
    }

    esp_err_t ret = rc522_pause(scanner_handle);
    if (ret == ESP_OK) {
        scanner_polling = false;
    }
    return ret;
}

void rfid_flush(void) {
    if (uid_queue != NULL) {
        xQueueReset(uid_queue);
    }
}

bool rfid_scan_uid(char *out_uid, size_t out_size) {
    if (!scanner_ready || uid_queue == NULL || out_uid == NULL || out_size < RFID_UID_STR_MAX_LEN) {
        return false;
    }

    rfid_scan_entry_t entry;
    if (xQueueReceive(uid_queue, &entry, 0) != pdTRUE) {
        return false;
    }

    // Discard stale scans taken before the vehicle arrived
    int64_t age_ms = (esp_timer_get_time() - entry.timestamp_us) / 1000;
    if (age_ms > RFID_UID_MAX_AGE_MS) {
        ESP_LOGW(TAG, "Discarding stale UID %s (age=%lld ms)", entry.uid_str, (long long)age_ms);
        return false;
    }

    strncpy(out_uid, entry.uid_str, out_size - 1);
    out_uid[out_size - 1] = '\0';
    return true;
}
