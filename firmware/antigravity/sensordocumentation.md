# Sensor (HC-SR04 Ultrasonic) Component Documentation

## High-Level Description

The `sensor` component handles vehicle proximity detection for the Smart Toll Gate using an **HC-SR04 ultrasonic distance sensor**. Its job is to measure the distance to the nearest object in front of the gate so the main application knows when a vehicle has arrived (≤ 40 cm) and should trigger RFID scanning.

### How It Fits Into the System
- **Single responsibility:** `sensor` only measures distance in centimeters. It does not decide when to scan RFID cards or open the gate.
- **Interrupt-driven measurement:** Instead of spinning the CPU in a `while` loop waiting for the `ECHO` pin, a small GPIO edge interrupt records the exact microsecond timestamps of the `ECHO` rising and falling edges and wakes the calling task via a binary semaphore. This keeps timing accurate even while Wi-Fi, MQTT, and RC522 tasks are active, and frees the CPU while waiting.
- **Clean handling of "no vehicle":** When nothing is in front of an HC-SR04, the sensor normally outputs a ~38 ms `ECHO` pulse. Waiting up to `50 ms` and filtering results outside the rated `2–400 cm` range lets the driver quietly return `-1.0f` (no object in range) instead of spamming timeout warnings.
- **Safe & thread-safe:** If initialization fails, `sensor_measure_cm()` safely returns `-1.0f`. A FreeRTOS mutex ensures concurrent callers cannot overlap pings, and a 60 ms cooldown prevents acoustic echoes from one ping interfering with the next.

## Hardware Mapping
- **TRIG Pin:** `GPIO_NUM_7` (`TRIG_PIN`) — output, 10 µs trigger pulse
- **ECHO Pin:** `GPIO_NUM_6` (`ECHO_PIN`) — input with `GPIO_INTR_ANYEDGE` (stepped down from 5 V to 3.3 V via voltage divider)
- **Valid Measurement Range:** `2.0 cm` to `400.0 cm` (`SENSOR_MIN_RANGE_CM` / `SENSOR_MAX_RANGE_CM`)

---

## Public API Functions (`sensor.h`)

### `esp_err_t sensor_init(void)`
- **Purpose:** Creates the internal binary semaphore and mutex, configures `TRIG_PIN` as a low output and `ECHO_PIN` as an edge-triggered input, installs the GPIO ISR service (tolerating `ESP_ERR_INVALID_STATE` if already installed), and attaches `echo_isr_handler`.
- **Parameters:** None.
- **Returns:**
  - `ESP_OK` if initialization succeeded (or if already initialized).
  - An `esp_err_t` error code if semaphore/mutex creation, GPIO configuration, or ISR registration fails.
- **Behavior on Failure:** Logs the error and leaves `sensor_ready = false` so later calls to `sensor_measure_cm()` are safe no-ops returning `-1.0f`.

### `float sensor_measure_cm(void)`
- **Purpose:** Triggers a single ultrasonic measurement and returns the measured distance in centimeters.
- **Parameters:** None.
- **Returns:**
  - Distance in cm (`2.0` to `400.0`) when an object is detected within range.
  - `-1.0f` when no object is in range (out of range / timeout), when the sensor is not initialized, or if the mutex could not be acquired.
  - `-2.0f` if `ECHO_PIN` is already stuck HIGH *before* triggering (logs a warning).
- **Thread Safety & Cooldown:** Acquires `sensor_mutex` before measuring and enforces at least `60 ms` (`SENSOR_COOLDOWN_MS`) since the previous trigger pulse so lingering echoes do not corrupt the reading.

---

## Internal Helper Functions (`sensor.c`)

### `static void IRAM_ATTR echo_isr_handler(void *arg)`
- **Purpose:** Runs on both rising and falling edges of `ECHO_PIN` while `measuring` is `true`.
  - On **rising edge** (`level == 1`): stores `esp_timer_get_time()` in `echo_start_us`.
  - On **falling edge** (`level == 0`, after a valid rising edge): stores `esp_timer_get_time()` in `echo_end_us`, clears `measuring`, and signals `echo_sem` with `xSemaphoreGiveFromISR()` to wake `sensor_measure_cm()`.
- **Parameters:** `arg` (unused).
- **Why `IRAM_ATTR`:** Ensures the interrupt handler stays in internal RAM so it executes safely with minimal latency even during flash cache operations.
