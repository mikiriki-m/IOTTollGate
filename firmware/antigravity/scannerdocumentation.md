# Scanner (RC522 RFID) Component Documentation

## High-Level Description

The `scanner` component handles driver identification for the Smart Toll Gate using an **MFRC522 RFID reader** connected over **SPI2** via the `abobija/rc522` ESP-IDF component. Its job is to detect RFID cards/tags, convert their full UID into an uppercase hex string, and hand it safely to the main application.

### How It Fits Into the System
- **Single responsibility:** `scanner` only manages the RC522 hardware and delivers fresh tag UIDs. It does not validate users, talk to MQTT, or control the gate.
- **On-demand polling (`rfid_pause` / `rfid_resume`):** The RC522 only needs to scan while a vehicle is waiting at the gate. Pausing it while idle cuts unnecessary SPI/RF activity and reduces false noise triggers.
- **Full UID support:** Supports 4-, 7-, and 10-byte UIDs formatted directly as hex strings (e.g., `"374AC663"` or `"04A1B2C3D4E5F6"`), ready for JSON/MQTT payloads without truncation.
- **Thread-safe & stale-proof:** The RC522 event callback runs in its own task, so scanned UIDs are passed to `main` through a 1-slot FreeRTOS queue (`xQueueOverwrite`). Each scan is timestamped and discarded if older than `2000 ms`, preventing an earlier tap from opening the gate for the next vehicle.
- **Safe on failure:** If initialization fails, `scanner_ready` stays `false`, all handles are cleaned up, and all public functions safely return `false` or `ESP_ERR_INVALID_STATE`.

## Hardware Mapping
- **SPI Host:** `SPI2_HOST` @ `500 kHz` (`RFID_SPI_CLOCK_HZ`)
- **MISO:** `GPIO 20` (`RFID_SPI_MISO_PIN`)
- **MOSI:** `GPIO 21` (`RFID_SPI_MOSI_PIN`)
- **SCK:** `GPIO 47` (`RFID_SPI_SCK_PIN`)
- **CS / SDA:** `GPIO 48` (`RFID_SPI_SDA_PIN`)
- **RST:** `GPIO 19` (`RFID_RST_PIN`)

---

## Public API Functions (`scanner.h`)

### `esp_err_t rfid_init(void)`
- **Purpose:** Creates the internal UID queue, initializes the SPI2 RC522 driver and `rc522` instance, registers `on_picc_state_changed`, and runs `rc522_start()` once to verify hardware communication (RW test + chip init).
- **Parameters:** None.
- **Returns:**
  - `ESP_OK` if initialization succeeded (or already initialized).
  - An `esp_err_t` error code if queue creation, SPI setup, event registration, or the RC522 startup test fails.
- **Behavior on Failure:** Destroys any partially created `rc522` or SPI driver handles, leaves `scanner_ready = false`, and logs the failure.

### `esp_err_t rfid_resume(void)`
- **Purpose:** Resumes RC522 polling when a vehicle is detected at the gate. Safe to call if already polling (returns `ESP_OK`).
- **Parameters:** None.
- **Returns:** `ESP_OK` on success, `ESP_ERR_INVALID_STATE` if not initialized, or an error from `rc522_start()`.

### `esp_err_t rfid_pause(void)`
- **Purpose:** Pauses RC522 polling when no vehicle is present or while the gate is opening/closing. Safe to call if already paused (returns `ESP_OK`).
- **Parameters:** None.
- **Returns:** `ESP_OK` on success, `ESP_ERR_INVALID_STATE` if not initialized, or an error from `rc522_pause()`.

### `void rfid_flush(void)`
- **Purpose:** Clears any pending UID from `uid_queue`. Useful right when a new vehicle enters the detection zone or after a transaction finishes to prevent duplicate/stale reads.
- **Parameters:** None.

### `bool rfid_scan_uid(char *out_uid, size_t out_size)`
- **Purpose:** Non-blocking check for a freshly scanned RFID UID. Copies the uppercase hex UID string into `out_uid` if a valid, non-expired scan is available.
- **Parameters:**
  - `out_uid`: Destination buffer for the null-terminated hex UID string.
  - `out_size`: Buffer size in bytes (must be ≥ `RFID_UID_STR_MAX_LEN`, i.e., `21`).
- **Returns:**
  - `true` if a fresh UID (≤ `RFID_UID_MAX_AGE_MS`) was copied into `out_uid`.
  - `false` if no card was scanned, the cached scan expired, the scanner is not initialized, or arguments are invalid.

---

## Internal Helper Functions (`scanner.c`)

### `static void on_picc_state_changed(void *arg, esp_event_base_t base, int32_t event_id, void *event_data)`
- **Purpose:** Event callback invoked by `abobija/rc522` whenever a card changes state (e.g., `IDLE` → `READY` → `ACTIVE`). When a card enters `RC522_PICC_STATE_ACTIVE` with a valid UID (`1–10` bytes), it formats all UID bytes into uppercase hex, records `esp_timer_get_time()`, and stores the entry in `uid_queue` using `xQueueOverwrite()`.
- **Parameters:** Standard ESP event handler arguments (`event_data` is cast to `rc522_picc_state_changed_event_t *`).
