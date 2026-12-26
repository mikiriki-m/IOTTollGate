# Main Application & MQTT Communication Documentation

## High-Level Description

`main.c` ties all hardware components (`sensor`, `scanner`, `ecran`, `motor`, `buzzer`, `wifi_manager`) together and connects the ESP32-S3 toll gate to the backend over **MQTT**.

### How It Works
- **Non-blocking MQTT callback:** `mqtt_event_handler()` runs in the ESP-IDF MQTT task. It only parses incoming JSON with `cJSON` and pushes small `app_event_t` structs onto `app_evt_queue`. It never calls blocking functions like `open_gate()` or `vTaskDelay()`.
- **Single hardware owner (`app_main`):** The main loop owns all hardware actions — processing MQTT responses/commands, polling the ultrasonic sensor, enabling RFID only when a vehicle is within `40 cm`, and publishing telemetry.
- **Persistent gate mode:** Operating mode (`"ENTRY"` or `"EXIT"`) is persisted in the `"gate_cfg"` NVS namespace so remote mode switches survive reboots.

### MQTT Topics (`GATE_ID = 1`)
- **Publish `toll/1/scan`:** `{"rfid_uid":"...","distance_cm":18.5}`
- **Subscribe `toll/1/response`:** `{"authorized":true,"balance":"15.00","reason":"OK"}`
- **Publish `toll/1/telemetry`:** `{"distance_cm":18.5,"gate_state":"CLOSED","mode":"ENTRY"}`
- **Subscribe `toll/1/cmd`:** `{"action":"open"|"close"}` or `{"mode":"ENTRY"|"EXIT"}`

---

## Functions (`main.c`)

### `static void mqtt_event_handler(...)`
- **Purpose:** Tracks `mqtt_connected`, subscribes to `TOPIC_RESPONSE` and `TOPIC_CMD` on connect, and parses incoming JSON messages into `app_event_t` entries posted to `app_evt_queue`.

### `static void handle_app_event(const app_event_t *evt, float distance_cm)`
- **Purpose:** Executes hardware actions for each MQTT event:
  - `EVT_AUTH_RESPONSE`: Opens the gate for 10 s + shows balance on success; shows insufficient funds or error + long beep on denial.
  - `EVT_CMD_OPEN` / `EVT_CMD_CLOSE`: Remotely opens or closes the gate and publishes updated telemetry.
  - `EVT_CMD_MODE`: Updates `gate_mode`, saves it to NVS, and publishes telemetry.

### `static void publish_telemetry(float distance_cm)`
- **Purpose:** Publishes current distance, gate state, and operating mode to `TOPIC_TELEMETRY` if MQTT is connected.

### `static void load_gate_mode_from_nvs(void)` / `static void save_gate_mode_to_nvs(const char *mode)`
- **Purpose:** Loads and saves the gate's `"ENTRY"` / `"EXIT"` mode in NVS (`"gate_cfg"` / `"mode"`).

### `static void mqtt_start(void)`
- **Purpose:** Initializes and starts `esp_mqtt_client` against `MQTT_BROKER_URI`.

### `void app_main(void)`
- **Purpose:** Initializes NVS, all hardware drivers, Wi-Fi (from NVS), and MQTT, then runs the main proximity → RFID → MQTT → gate loop.
