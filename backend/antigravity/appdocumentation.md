# Backend Application Documentation (`app/`)

## High-Level Description

The `app/` package is a single-process Python backend built with **FastAPI**, **paho-mqtt**, and **psycopg**. It connects the **Mosquitto MQTT broker** (talking to ESP32-S3 toll gates) with **TimescaleDB / PostgreSQL** (storing gate configs, users, route prices, active trips, and time-series telemetry) and exposes a REST API for the Admin & Telemetry Web UI.

### How It Fits Into the System
- **Single process, zero extra brokers/queues:** Starting `uvicorn app.main:app` launches both the REST API and `MqttWorker` (via FastAPI's `lifespan` hook).
- **Atomic billing:** `db.process_scan()` runs inside one PostgreSQL transaction with `SELECT ... FOR UPDATE` on the user's balance row, preventing double-charging if a card is tapped twice rapidly.
- **Instant admin commands:** Switching a gate's mode (`ENTRY` / `EXIT`) updates TimescaleDB and immediately publishes `{"mode": "..."}` to `toll/<gate_id>/cmd` over MQTT.
- **Built-in interactive API docs:** FastAPI automatically serves Swagger UI at `http://<host>:8000/docs` so every endpoint can be tested directly in a browser.

---

## Module & Function Reference

### `app/db.py` (Database & Toll Logic)
- **`get_conn()`**: Opens a PostgreSQL connection to `DATABASE_URL` with `dict_row` enabled.
- **`list_devices()` / `set_device_mode(gate_id, mode)`**: Reads registered gates and updates a gate's `ENTRY`/`EXIT` mode.
- **`list_routes()` / `upsert_route(entry_gate_id, exit_gate_id, price)`**: Reads and creates/updates toll prices between entry and exit gates.
- **`list_users()` / `upsert_user(rfid_uid, owner_name, balance)` / `topup_user(rfid_uid, amount)`**: Manages registered RFID cards and account balances.
- **`record_telemetry(gate_id, distance_cm, gate_state, event_type)`**: Updates `devices.last_seen` and inserts a row into the `telemetry` TimescaleDB hypertable.
- **`process_scan(gate_id, rfid_uid, distance_cm)`**:
  - Validates the gate and locks the user's balance row.
  - In `ENTRY` mode: records `(rfid_uid, gate_id)` in `active_trips`, logs `'ENTRY'` telemetry, and returns `{"authorized": True, "balance": "...", "reason": "OK"}`.
  - In `EXIT` mode: looks up `active_trips` and `routes.price`, checks balance, deducts toll, clears `active_trips`, logs `'EXIT_OK'` (or `'EXIT_DENIED'`), and returns the authorization JSON for the ESP32.
- **`get_telemetry(gate_id, limit)`**: Fetches recent events from `telemetry`.
- **`get_telemetry_stats(hours)`**: Aggregates hourly entries, successful exits, denied exits, and revenue using TimescaleDB `time_bucket('1 hour', time)`.

### `app/mqtt_worker.py` (MQTT Bridge)
- **`MqttWorker.start()` / `stop()`**: Connects asynchronously to `MQTT_HOST:MQTT_PORT` and runs `paho-mqtt`'s background network loop.
- **`_on_connect()`**: Subscribes to `toll/+/scan` (QoS 1) and `toll/+/telemetry` (QoS 0).
- **`_on_message()`**: Parses JSON payloads and dispatches to `_handle_scan()` or `_handle_telemetry()`.
- **`_handle_scan(gate_id, payload)`**: Calls `db.process_scan()` and publishes the decision to `toll/<gate_id>/response`.
- **`_handle_telemetry(gate_id, payload)`**: Calls `db.record_telemetry()`.
- **`publish_command(gate_id, command)`**: Publishes `{"mode": "..."}` or `{"action": "open"|"close"}` to `toll/<gate_id>/cmd`.

### `app/main.py` (REST API)
- `GET /api/health` — Liveness check.
- `GET /api/devices` — List gates, modes, and `last_seen`.
- `PUT /api/devices/{gate_id}/mode` — Switch gate mode (`ENTRY` / `EXIT`) in DB and via MQTT.
- `POST /api/devices/{gate_id}/command` — Send remote `open` or `close` command via MQTT.
- `GET /api/routes` & `PUT /api/routes` — View/edit route toll prices.
- `GET /api/users`, `POST /api/users`, `POST /api/users/{rfid_uid}/topup` — Manage RFID cards and balances.
- `GET /api/telemetry` & `GET /api/telemetry/stats` — Raw telemetry events and hourly TimescaleDB chart data.

---

## Running the Backend
```bash
cd /home/student/backend
source .venv/bin/activate
uvicorn app.main:app --host 0.0.0.0 --port 8000
```
Open `http://localhost:8000/docs` to view and test all endpoints.
