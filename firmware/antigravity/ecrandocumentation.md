# Ecran (LCD Display) Component Documentation

## High-Level Description

The `ecran` component is the visual feedback module of the Smart Toll Gate firmware. Its job is to show short, clear status messages to the driver on a 16×2 character LCD—such as prompting to scan an RFID card, confirming access with the remaining balance, warning about insufficient funds, or reporting a system error.

### How It Fits Into the System
- **Single responsibility:** `ecran` only handles drawing text on the LCD. It does not know anything about Wi-Fi, MQTT, RFID, or the motor.
- **Layered design:**
  1. **Public screen functions (`ecran_show_*`)** let the rest of the firmware display high-level gate states with one simple call.
  2. **Central update helper (`lcd_show_lines`)** serializes access with a FreeRTOS mutex, pads/truncates both rows to 16 characters, and writes the entire screen cleanly without flicker.
  3. **Low-level HD44780/I2C helpers (`lcd_send_*`, `lcd_write_raw`)** translate ASCII characters and commands into 4-bit nibbles sent over I2C to the PCF8574 backpack.
- **Resilient by default:** The toll gate must keep working even if the LCD is unplugged or fails on the I2C bus. If initialization fails, `ecran` disables itself cleanly instead of rebooting the ESP32-S3, and all subsequent `ecran_show_*()` calls safely do nothing. If the display disconnects at runtime, any write aborts on the first failed byte (≤ 20 ms) rather than blocking the firmware.

## Overview

The `ecran` component drives a **16×2 HD44780 character LCD** connected through a **PCF8574 I2C backpack** (`0x27`) on an ESP32-S3 using the ESP-IDF v5 `driver/i2c_master.h` API.

### Hardware Mapping
- **I2C Port:** `I2C_NUM_0` (50 kHz)
- **SDA Pin:** `GPIO_NUM_5` (`LCD_I2C_SDA_PIN`)
- **SCL Pin:** `GPIO_NUM_4` (`LCD_I2C_SCL_PIN`)
- **I2C Address:** `0x27` (`LCD_ADDR`)
- **PCF8574 Bit Mapping (4-bit mode):**
  - `P0` (`0x01`) — `RS` (Register Select: `0` = command, `1` = character data)
  - `P1` (`0x02`) — `RW` (Read/Write: always `0` for write)
  - `P2` (`0x04`) — `EN` (Enable strobe: latched on falling edge)
  - `P3` (`0x08`) — `BACKLIGHT` (`1` = backlight ON)
  - `P4–P7` (`0xF0`) — 4-bit data bus (`D4–D7`)

### Safety & Design Guarantees
- **Non-fatal initialization:** If the LCD is missing or I2C fails, `ecran_init()` logs an error, marks the display as not ready (`lcd_ready = false`), and returns an `esp_err_t` instead of crashing the chip.
- **Safe to call on failure:** All `ecran_show_*()` functions check `lcd_ready` and `lcd_mutex` first. Calling them before initialization or after a failed initialization is a safe no-op.
- **Fast failure:** I2C writes use a short timeout (`20 ms`) and stop immediately on the first failed byte, preventing multi-second hangs if the display is disconnected at runtime.
- **Thread-safe:** All display updates are serialized with a FreeRTOS mutex (`lcd_mutex`) so concurrent callers (e.g., `main` and MQTT callbacks) cannot corrupt the 4-bit nibble sequence.
- **Tick-rate independent timing:** Short HD44780 delays (< 10 ms) use `esp_rom_delay_us()` instead of `vTaskDelay(pdMS_TO_TICKS(...))`, avoiding zero-tick delays when `CONFIG_FREERTOS_HZ = 100`.

---

## Public API Functions (`ecran.h`)

### `esp_err_t ecran_init(void)`
- **Purpose:** Initializes the I2C master bus, verifies that the LCD responds at `LCD_ADDR`, configures the HD44780 controller into 4-bit, 2-line mode, creates the internal thread-safety mutex, and displays the initial welcome screen.
- **Parameters:** None.
- **Returns:**
  - `ESP_OK` if initialization succeeded (or if already initialized).
  - An `esp_err_t` error code (e.g., `ESP_ERR_NO_MEM`, `ESP_ERR_NOT_FOUND`, `ESP_ERR_TIMEOUT`) if mutex creation, I2C bus setup, device probe, or LCD setup fails.
- **Behavior on Failure:** Cleans up any partially created I2C resources, leaves `lcd_ready = false`, logs the error, and returns without aborting the firmware.

### `void ecran_show_welcome(void)`
- **Purpose:** Displays the idle/ready prompt shown while waiting for a vehicle or RFID card.
- **Screen Output:**
  - Line 1: `"    WELCOME!    "`
  - Line 2: `"PLEASE SCAN CARD"`
- **Parameters:** None.
- **Thread Safety / Failure Behavior:** Delegates to `lcd_show_lines()`. Thread-safe and safely ignored if the LCD is not initialized.

### `void ecran_show_success(const char *balance_str)`
- **Purpose:** Displays an access-granted confirmation along with the user's remaining account balance (or `"OK"` if no balance string is provided).
- **Parameters:**
  - `balance_str`: Optional null-terminated string representing the balance (e.g., `"12.50"`). If `NULL`, `"OK"` is displayed instead. Truncated safely to fit the 16-character row.
- **Screen Output:**
  - Line 1: `" ACCESS GRANTED "`
  - Line 2: `"BAL: <balance>"` (padded/truncated to 16 characters)
- **Thread Safety / Failure Behavior:** Delegates to `lcd_show_lines()`. Thread-safe and safely ignored if the LCD is not initialized.

### `void ecran_show_insufficient_funds(void)`
- **Purpose:** Notifies the driver that their RFID card was recognized, but their account balance is too low to pay the toll.
- **Screen Output:**
  - Line 1: `" ACCESS DENIED  "`
  - Line 2: `"NO FUNDS AVAIL  "`
- **Parameters:** None.
- **Thread Safety / Failure Behavior:** Delegates to `lcd_show_lines()`. Thread-safe and safely ignored if the LCD is not initialized.

### `void ecran_show_error(const char *err_msg)`
- **Purpose:** Displays a system or communication error message (for example, Wi-Fi/MQTT offline, unknown card, or server timeout).
- **Parameters:**
  - `err_msg`: Optional null-terminated error text for line 2. If `NULL`, `"TRY AGAIN"` is displayed. Truncated/padded to 16 characters.
- **Screen Output:**
  - Line 1: `" SYSTEM ERROR   "`
  - Line 2: `"<err_msg>"` (padded/truncated to 16 characters)
- **Thread Safety / Failure Behavior:** Delegates to `lcd_show_lines()`. Thread-safe and safely ignored if the LCD is not initialized.

---

## Internal Helper Functions (`ecran.c`)

These `static` functions are private to `ecran.c` and handle the low-level PCF8574/HD44780 protocol.

### `static esp_err_t lcd_write_raw(uint8_t val)`
- **Purpose:** Transmits a single raw control/data byte to the PCF8574 I2C expander with a short `20 ms` timeout.
- **Parameters:**
  - `val`: 8-bit value combining the upper 4 data bits (`D4–D7`) and lower 4 control bits (`RS`, `RW`, `EN`, `BACKLIGHT`).
- **Returns:** `ESP_OK` on ACK, or the I2C error code from `i2c_master_transmit()`. Logs an error on failure.

### `static esp_err_t lcd_send_nibble(uint8_t upper_nibble, bool is_data)`
- **Purpose:** Sends 4 bits (the upper nibble of `upper_nibble`) to the HD44780 by setting the data/RS/backlight lines, pulsing the `EN` pin HIGH for `50 us`, and pulling `EN` LOW so the LCD latches the nibble.
- **Parameters:**
  - `upper_nibble`: Byte whose upper 4 bits (`0xF0`) carry the nibble to send.
  - `is_data`: `false` for an HD44780 command (`RS = 0`), `true` for character data (`RS = 1`).
- **Returns:** `ESP_OK` if all three I2C writes succeed; otherwise returns the first error immediately.

### `static esp_err_t lcd_send_byte(uint8_t data, bool is_data)`
- **Purpose:** Splits an 8-bit command or ASCII character into two 4-bit transfers (high nibble first, then low nibble) as required by HD44780 4-bit mode.
- **Parameters:**
  - `data`: Full 8-bit command or character byte.
  - `is_data`: `false` for command, `true` for character data.
- **Returns:** `ESP_OK` on success, or the first I2C error encountered.

### `static esp_err_t lcd_send_cmd(uint8_t cmd)`
- **Purpose:** Convenience wrapper around `lcd_send_byte(cmd, false)` for sending HD44780 instructions (e.g., cursor positioning `0x80`/`0xC0`, display mode `0x28`, clear `0x01`).
- **Parameters:**
  - `cmd`: HD44780 command byte.
- **Returns:** `esp_err_t` from `lcd_send_byte()`.

### `static esp_err_t lcd_send_data(uint8_t data)`
- **Purpose:** Convenience wrapper around `lcd_send_byte(data, true)` for writing a single ASCII character to the current cursor position.
- **Parameters:**
  - `data`: ASCII character byte.
- **Returns:** `esp_err_t` from `lcd_send_byte()`.

### `static esp_err_t lcd_clear(void)`
- **Purpose:** Sends the HD44780 Clear Display command (`0x01`) and waits `2000 us` (`2 ms`) using `esp_rom_delay_us()` so the controller finishes clearing DDRAM (datasheet requires ≥ 1.52 ms). Used during initialization.
- **Parameters:** None.
- **Returns:** `ESP_OK` on success, or the I2C error if sending `0x01` fails.

### `static esp_err_t lcd_print(const char *str)`
- **Purpose:** Writes up to 16 characters of a null-terminated string to the LCD at the current cursor position, stopping immediately if any I2C write fails.
- **Parameters:**
  - `str`: Null-terminated string to print.
- **Returns:** `ESP_OK` if all characters were written, or the first I2C error encountered.

### `static void lcd_show_lines(const char *line1, const char *line2)`
- **Purpose:** Central thread-safe screen update helper used by all `ecran_show_*()` functions. It checks `lcd_ready`, acquires `lcd_mutex`, pads/truncates both lines to exactly 16 characters (`"%-16.16s"`), moves the cursor to row 0 (`0x80`) and row 1 (`0xC0`), writes both lines, and releases `lcd_mutex`.
- **Why it avoids `lcd_clear()`:** Writing a full 16-character padded string to both rows overwrites any previous text without flickering or waiting an extra 2 ms per update.
- **Parameters:**
  - `line1`: Text for the top row (`NULL` treated as empty string).
  - `line2`: Text for the bottom row (`NULL` treated as empty string).
- **Behavior on Failure:** If the LCD is not ready, the mutex cannot be acquired within `100 ms`, or any I2C write fails, it exits early and releases the mutex cleanly.
