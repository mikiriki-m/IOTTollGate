# Motor (Stepper Gate Actuator) Component Documentation

## High-Level Description

The `motor` component controls the physical toll gate barrier using a **4-wire stepper motor** (2-phase full-step drive, 512 steps = 90°). Its job is to safely raise and lower the barrier while keeping track of the gate's position and state.

### How It Fits Into the System
- **Single responsibility:** `motor` only drives the stepper coils to open and close the gate and reports its current state. It does not handle RFID, ultrasonic proximity, or MQTT messaging.
- **Over-rotation protection:** Tracks `current_step` (`0` = closed, `512` = open). Calling `open_gate()` when already open or `close_gate()` when already closed is a safe no-op, preventing mechanical damage from duplicate commands (such as remote MQTT triggers).
- **Thermal protection:** Automatically de-energizes all four coils (`motor_stop()`) after every movement so the stepper motor does not overheat while idle.
- **Thread-safe & safe on failure:** A FreeRTOS mutex (`motor_mutex`) serializes all movements so concurrent callers cannot scramble coil phases. If `motor_init()` fails, `motor_ready` stays `false` and `open_gate()` / `close_gate()` safely do nothing.

## Hardware Mapping
- **IN1:** `GPIO_NUM_14` (`MOTOR_GPIO_IN1`)
- **IN2:** `GPIO_NUM_13` (`MOTOR_GPIO_IN2`)
- **IN3:** `GPIO_NUM_12` (`MOTOR_GPIO_IN3`)
- **IN4:** `GPIO_NUM_11` (`MOTOR_GPIO_IN4`)
- **Travel:** `512` full steps (`STEPS_FOR_90_DEG`) at `10 ms` per step (`STEP_DELAY_MS`) ≈ `5.12 s` per 90° move

---

## Public API Functions (`motor.h`)

### `esp_err_t motor_init(void)`
- **Purpose:** Creates `motor_mutex`, configures the four motor GPIOs as outputs, de-energizes all coils, initializes `current_step = 0` and `gate_state = GATE_CLOSED`, and marks the driver ready.
- **Parameters:** None.
- **Returns:**
  - `ESP_OK` if initialization succeeded (or already initialized).
  - An `esp_err_t` error code if mutex creation or `gpio_config()` fails.
- **Behavior on Failure:** Logs the error and leaves `motor_ready = false` so later movement calls are safe no-ops.

### `void open_gate(void)`
- **Purpose:** Steps the motor forward from `current_step` to `STEPS_FOR_90_DEG` (90°), updates `gate_state` (`GATE_OPENING` → `GATE_OPEN`), and de-energizes the coils when done.
- **Parameters:** None.
- **Safety & Thread Safety:** Acquires `motor_mutex`. Returns immediately if `motor_ready` is `false` or the gate is already open (`current_step >= STEPS_FOR_90_DEG`).

### `void close_gate(void)`
- **Purpose:** Steps the motor in exact reverse from `current_step` back to `0`, updates `gate_state` (`GATE_CLOSING` → `GATE_CLOSED`), and de-energizes the coils when done.
- **Parameters:** None.
- **Safety & Thread Safety:** Acquires `motor_mutex`. Returns immediately if `motor_ready` is `false` or the gate is already closed (`current_step <= 0`).

### `gate_state_t motor_get_state(void)`
- **Purpose:** Returns the current gate state (`GATE_CLOSED`, `GATE_OPENING`, `GATE_OPEN`, or `GATE_CLOSING`) for status checks or MQTT telemetry.
- **Parameters:** None.
- **Returns:** Current `gate_state_t` value.

---

## Internal Helper Functions (`motor.c`)

### `static void motor_set_step(int step_idx)`
- **Purpose:** Outputs the 4-bit coil pattern for `step_idx & 0x03` from `step_sequence[4][4]` onto `IN1–IN4`.

### `static void motor_stop(void)`
- **Purpose:** Sets `IN1–IN4` LOW to cut current to the motor coils when the gate finishes moving or on initialization.

### `static TickType_t motor_step_ticks(void)`
- **Purpose:** Converts `STEP_DELAY_MS` to FreeRTOS ticks with a minimum of `1` tick so lowering `STEP_DELAY_MS` below the tick period never silently collapses to a zero-tick busy loop.
