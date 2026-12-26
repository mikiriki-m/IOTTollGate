# Wi-Fi Manager Component Documentation

## High-Level Description

The `wifi_manager` component connects the ESP32-S3 to a Wi-Fi network in Station (STA) mode, automatically reconnects if the connection drops, and loads/stores Wi-Fi credentials in **NVS (Non-Volatile Storage)**.

### How It Fits Into the System
- **NVS-first credentials:** On boot, `wifi_manager_init()` reads the SSID and password from the `"wifi_cfg"` NVS namespace. On a fresh chip with empty NVS, it seeds NVS once from Kconfig (`CONFIG_WIFI_MANAGER_SSID` / `CONFIG_WIFI_MANAGER_PASSWORD`) so future boots always load from NVS.
- **Ready for provisioning:** `wifi_manager_save_credentials()` allows updating Wi-Fi credentials in NVS at runtime (e.g., from BLE provisioning or an admin command) without reflashing firmware.
- **Event-driven status:** Uses a FreeRTOS `EventGroup` (`WIFI_CONNECTED_BIT`) so `main.c` can check or wait for an IP address cleanly.

---

## Public API Functions (`wifi_manager.h`)

### `esp_err_t wifi_manager_init(void)`
- **Purpose:** Initializes `esp_netif`, the default event loop, Wi-Fi STA driver, event handlers, and loads Wi-Fi credentials from NVS (seeding from Kconfig on first boot).
- **Returns:** `ESP_OK` on success, or an `esp_err_t` error code.

### `esp_err_t wifi_manager_start(void)`
- **Purpose:** Starts the Wi-Fi driver and initiates connection to the configured access point.
- **Returns:** `ESP_OK` on success, `ESP_ERR_INVALID_STATE` if not initialized, or an error from `esp_wifi_start()`.

### `bool wifi_manager_is_connected(void)`
- **Purpose:** Non-blocking check returning `true` if the ESP32 currently has an IP address.

### `esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms)`
- **Purpose:** Blocks until Wi-Fi obtains an IP address or `timeout_ms` elapses (`0` waits indefinitely).
- **Returns:** `ESP_OK` when connected, `ESP_ERR_TIMEOUT` on timeout, or `ESP_ERR_INVALID_STATE` if not started.

### `esp_err_t wifi_manager_save_credentials(const char *ssid, const char *password)`
- **Purpose:** Validates and commits new Wi-Fi credentials to the `"wifi_cfg"` NVS namespace (`"ssid"` and `"pass"` keys).
- **Returns:** `ESP_OK` on success, `ESP_ERR_INVALID_ARG` if SSID/password lengths are invalid, or an NVS error code.

---

## Internal Helper Functions (`wifi_manager.c`)

### `static esp_err_t wifi_load_credentials(char *ssid, size_t ssid_len, char *pass, size_t pass_len)`
- **Purpose:** Attempts to read `"ssid"` and `"pass"` from NVS. If not found, copies Kconfig defaults and writes them to NVS for future boots.

### `static void wifi_event_handler(...)`
- **Purpose:** Handles `WIFI_EVENT_STA_START` (initiates connection), `WIFI_EVENT_STA_DISCONNECTED` (clears connected bit and reconnects), and `IP_EVENT_STA_GOT_IP` (sets `WIFI_CONNECTED_BIT`).
