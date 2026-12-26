# Buzzer (Audio Feedback) Component Documentation

## High-Level Description

The `buzzer` component provides simple audio feedback for the Smart Toll Gate using an **active DC buzzer** driven by a single GPIO pin. It signals events such as access granted (short beep) or access denied / error (long beep).

### How It Fits Into the System
- **Single responsibility:** `buzzer` only turns the buzzer on/off and runs timed beeps. It does not decide when or why to beep.
- **Non-blocking beeps:** Uses a one-shot `esp_timer` instead of `vTaskDelay()`, so calling `buzzer_beep(600)` returns immediately without stalling the main loop, motor, sensor, or MQTT callbacks. If a new beep starts while one is already playing, the timer cleanly restarts.
- **Safe on failure:** If `buzzer_init()` fails, `buzzer_ready` remains `false` and all calls to `buzzer_on()`, `buzzer_off()`, and `buzzer_beep()` are safe no-ops. If the timer fails to start during `buzzer_beep()`, the buzzer is turned off immediately so it never gets stuck on.

## Hardware Mapping
- **Buzzer Pin:** `GPIO_NUM_35` (`BUZZER_GPIO_PIN`) — active-high DC output
- **ESP32-S3 Note:** On ESP32-S3 modules with 8 MB Octal PSRAM, GPIOs `35–37` are shared with PSRAM. If PSRAM is enabled in `sdkconfig`, move `BUZZER_GPIO_PIN` to a free GPIO.

---

## Public API Functions (`buzzer.h`)

### `esp_err_t buzzer_init(void)`
- **Purpose:** Configures `BUZZER_GPIO_PIN` as a low output, creates the one-shot `esp_timer` used for timed beeps, and marks the driver ready.
- **Parameters:** None.
- **Returns:**
  - `ESP_OK` if initialization succeeded (or already initialized).
  - An `esp_err_t` error code if `gpio_config()` or `esp_timer_create()` fails.
- **Behavior on Failure:** Logs the error and leaves `buzzer_ready = false`.

### `void buzzer_on(void)`
- **Purpose:** Cancels any active beep timer and drives `BUZZER_GPIO_PIN` HIGH continuously.
- **Parameters:** None.

### `void buzzer_off(void)`
- **Purpose:** Cancels any active beep timer and drives `BUZZER_GPIO_PIN` LOW.
- **Parameters:** None.

### `void buzzer_beep(uint32_t duration_ms)`
- **Purpose:** Turns the buzzer ON immediately and schedules it to turn OFF automatically after `duration_ms` milliseconds without blocking the caller.
- **Parameters:**
  - `duration_ms`: Beep length in milliseconds (`0` is ignored).
- **Behavior on Failure:** Safely ignored if not initialized; turns the buzzer off immediately if `esp_timer_start_once()` fails.

---

## Internal Helper Functions (`buzzer.c`)

### `static void beep_timer_cb(void *arg)`
- **Purpose:** One-shot `esp_timer` callback that drives `BUZZER_GPIO_PIN` LOW when a `buzzer_beep()` duration expires.
- **Parameters:** `arg` (unused).
