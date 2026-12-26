# Toll Gate System — Test Cases Documentation

## 1. Test Environment & Seeded Data

### Hardware & Infrastructure
- **Edge Node:** ESP32-S3 (`GATE_ID = 1`, `North Gate`) with HC-SR04 ultrasonic sensor (`<= 40 cm` threshold), RFID module, LCD screen (`ecran`), step motor barrier, and buzzer.
- **MQTT Broker:** `toll_mosquitto` (`eclipse-mosquitto:2`, port `1883`).
- **Database:** `toll_timescaledb` (PostgreSQL 16 + TimescaleDB, database `tollgate`, port `5433`).
- **Backend Service:** Subscribes to `toll/+/scan` and `toll/+/telemetry`, validates/updates `tollgate`, and publishes to `toll/+/response` and `toll/+/cmd`.

### Seeded Test Users (`public.users`)
| RFID UID | Owner Name | Starting Balance | Intended Test Role |
|---|---|---|---|
| `374AC663` | Alice Kovac | `25.00` | Valid user with sufficient balance (happy path) |
| `6A8AC6A5` | Bob Novak | `2.00` | Valid user with insufficient balance (`< 5.00`) |
| *(Unregistered tag / `DEADBEEF`)* | — | — | Unknown tag (negative test) |

### Configured Routes (`public.routes`)
| Entry Gate | Exit Gate | Toll Price |
|---|---|---|
| `1` (North Gate) | `1` (North Gate) | `5.00` |
| `1` (North Gate) | `2` (South Gate) | `10.00` |
| `2` (South Gate) | `1` (North Gate) | `10.00` |

> **Note:** Route `1 -> 1` (`5.00`) allows testing a complete **Entry -> Exit** trip using a single physical ESP32-S3 by switching Gate 1's mode remotely via MQTT (`ENTRY` -> `EXIT`).

---

## 2. Test Cases

### Category A — Proximity Sensor & RFID Gating

| ID | Test Case | Preconditions | Steps | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|---|
| **TC-01** | **RFID Disabled Without Vehicle** | Gate idle; no object within `40 cm` of HC-SR04 sensor. | 1. Tap tag `374AC663` on the RFID reader while keeping the ultrasonic sensor clear (`> 40 cm`). | RFID reader remains paused. No message is published to `toll/1/scan`; barrier stays `CLOSED`. | | |
| **TC-02** | **Vehicle Detection Activates RFID** | Gate idle (`CLOSED`), MQTT connected. | 1. Place an object/hand within `40 cm` of the HC-SR04 sensor.<br>2. Move the object away (`> 40 cm`). | 1. Monitor logs `Vehicle detected ... -> enabling RFID` and publishes telemetry to `toll/1/telemetry`.<br>2. Moving away logs `Vehicle left -> pausing RFID`, publishes telemetry, and restores the LCD welcome screen. | | |

---

### Category B — Core Entry & Exit Toll Workflow

| ID | Test Case | Preconditions | Steps | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|---|
| **TC-03** | **Authorized Vehicle Entry** | Gate 1 in `ENTRY` mode; `374AC663` (Alice Kovac, balance `25.00`) has no active trip. | 1. Trigger vehicle presence (`<= 40 cm`).<br>2. Scan tag `374AC663`. | • ESP32 publishes `{"rfid_uid":"374AC663","distance_cm":...}` to `toll/1/scan`.<br>• Backend inserts `(374AC663, 1, now())` into `active_trips` and publishes `{"authorized":true,"balance":"25.00","reason":"OK"}` on `toll/1/response`.<br>• LCD shows success + balance; buzzer gives short beep (`150 ms`); barrier opens for `10 s` then closes automatically. | | |
| **TC-04** | **Remote Mode Switch & NVS Persistence** | Gate 1 connected to MQTT in `ENTRY` mode. | 1. Publish `{"mode":"EXIT"}` to `toll/1/cmd`.<br>2. Press **RST** on the ESP32-S3 and wait for boot. | • Gate switches to `EXIT` and publishes telemetry with `"mode":"EXIT"`.<br>• After reboot, monitor logs `Loaded gate mode from NVS: EXIT` and `Toll gate 1 ready (mode=EXIT)`. | | |
| **TC-05** | **Authorized Vehicle Exit & Balance Deduction** | Gate 1 in `EXIT` mode; `374AC663` has an active trip from Gate 1 (from TC-03). | 1. Trigger vehicle presence (`<= 40 cm`).<br>2. Scan tag `374AC663`. | • Backend calculates route `1 -> 1` (`5.00`), deducts `5.00` from Alice Kovac (`25.00` -> `20.00`), removes the row from `active_trips`, and logs the transaction in `telemetry`.<br>• ESP32 receives `{"authorized":true,"balance":"20.00","reason":"OK"}`, shows updated balance `20.00` on LCD, beeps (`150 ms`), opens barrier for `10 s`, then closes. | | |

---

### Category C — Authorization Denials & Edge Cases

| ID | Test Case | Preconditions | Steps | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|---|
| **TC-06** | **Insufficient Funds Denial** | `6A8AC6A5` (Bob Novak) has balance `2.00` (`< 5.00` route price). | 1. Trigger vehicle presence (`<= 40 cm`).<br>2. Scan tag `6A8AC6A5`. | • Backend publishes `{"authorized":false,"balance":"2.00","reason":"INSUFFICIENT_FUNDS"}` on `toll/1/response`.<br>• LCD displays insufficient funds message for `3 s`; buzzer gives long beep (`600 ms`); barrier stays `CLOSED`; balance remains `2.00`. | | |
| **TC-07** | **Balance Top-Up & Recovery** | After TC-06, Bob Novak (`6A8AC6A5`) was denied. | 1. Update Bob's balance in DB to `15.00`.<br>2. Re-scan tag `6A8AC6A5` while vehicle is in range. | • Authorization succeeds (`authorized: true`), toll is deducted (`15.00` -> `10.00`), LCD shows updated balance, barrier opens for `10 s` then closes. | | |
| **TC-08** | **Unregistered / Unknown RFID Tag** | A physical tag not in `public.users` (or simulated via `mosquitto_pub` with `"rfid_uid":"DEADBEEF"`). | 1. Trigger vehicle presence (`<= 40 cm`) and scan unknown tag. | • Backend replies `{"authorized":false,"reason":"UNKNOWN_TAG"}` (or equivalent denial).<br>• LCD displays error message for `3 s`; buzzer gives long beep (`600 ms`); barrier stays `CLOSED`. | | |

---

### Category D — Remote Control & Telemetry

| ID | Test Case | Preconditions | Steps | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|---|
| **TC-09** | **Remote Barrier Open & Close** | Gate 1 idle and connected to MQTT. | 1. Publish `{"action":"open"}` to `toll/1/cmd`.<br>2. Verify state, then publish `{"action":"close"}` to `toll/1/cmd`. | • On `open`: LCD shows `REMOTE`, short beep (`150 ms`), barrier opens, telemetry reports `"gate_state":"OPEN"`.<br>• On `close`: barrier closes, telemetry reports `"gate_state":"CLOSED"`. | | |
| **TC-10** | **Periodic Heartbeat & Database Telemetry** | Gate 1 connected to MQTT; backend running. | 1. Leave gate idle for `35 s`.<br>2. Query `SELECT * FROM telemetry ORDER BY time DESC LIMIT 10;`. | • ESP32 publishes heartbeat to `toll/1/telemetry` every `30 s` with `distance_cm`, `gate_state`, and `mode`.<br>• Telemetry and scan events are persisted in `public.telemetry`. | | |

---

### Category E — Fault Tolerance & Offline Handling

| ID | Test Case | Preconditions | Steps | Expected Result | Actual Result | Status |
|---|---|---|---|---|---|---|
| **TC-11** | **Backend Response Timeout (5 s)** | `toll_mosquitto` is running, but the backend service is stopped. | 1. Trigger vehicle presence (`<= 40 cm`) and scan `374AC663`. | • ESP32 publishes to `toll/1/scan`, waits `5 s`, logs `Timed out waiting for MQTT auth response`, shows `SERVER TIMEOUT` on LCD, beeps (`300 ms`), and keeps barrier `CLOSED`. | | |
| **TC-12** | **MQTT Broker Offline & Auto-Reconnect** | Gate 1 connected to MQTT. | 1. Stop `toll_mosquitto`.<br>2. Trigger vehicle presence and scan `374AC663`.<br>3. Restart `toll_mosquitto`. | • While offline, ESP32 logs `MQTT offline; cannot validate UID 374AC663`, shows `SERVER OFFLINE` on LCD, beeps (`300 ms`), and keeps barrier `CLOSED`.<br>• After restart, ESP32 automatically reconnects and resumes normal operation. | | |

---

## 3. Useful Testing Commands

### Watch All Toll MQTT Traffic
```bash
docker exec -it toll_mosquitto mosquitto_sub -h localhost -t 'toll/#' -v
```

### Send Remote Commands to Gate 1
```bash
# Switch mode to EXIT / ENTRY
docker exec toll_mosquitto mosquitto_pub -h localhost -t 'toll/1/cmd' -m '{"mode":"EXIT"}'
docker exec toll_mosquitto mosquitto_pub -h localhost -t 'toll/1/cmd' -m '{"mode":"ENTRY"}'

# Remote open / close
docker exec toll_mosquitto mosquitto_pub -h localhost -t 'toll/1/cmd' -m '{"action":"open"}'
docker exec toll_mosquitto mosquitto_pub -h localhost -t 'toll/1/cmd' -m '{"action":"close"}'
```

### Reset Test Users & Active Trips Before a Demo
```bash
docker exec toll_timescaledb psql -U toll -d tollgate -c "
  DELETE FROM active_trips;
  UPDATE users SET balance = 25.00 WHERE rfid_uid = '374AC663';
  UPDATE users SET balance = 2.00  WHERE rfid_uid = '6A8AC6A5';
"
```

### Inspect Current DB State
```bash
docker exec toll_timescaledb psql -U toll -d tollgate -c "SELECT * FROM users;" -c "SELECT * FROM active_trips;" -c "SELECT * FROM telemetry ORDER BY time DESC LIMIT 10;"
```
