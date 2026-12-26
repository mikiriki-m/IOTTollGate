# MQTT Contract & Database Documentation

## High-Level Description

The backend infrastructure runs two services via Docker Compose:
1. **Mosquitto (`:1883`)** — lightweight MQTT broker that routes JSON messages between ESP32 toll gates and the backend service.
2. **TimescaleDB / PostgreSQL (`:5433`)** — stores both relational state (gates, users, route prices, active trips) and time-series telemetry (hypertable) in a single database.

---

## MQTT Topics & Payloads

All topics are scoped by numeric `gate_id` (e.g., `1`, `2`).

### 1. `toll/<gate_id>/scan` (ESP32 → Server)
Published when a vehicle is within 40 cm and scans an RFID card.
```json
{"rfid_uid": "374AC663", "distance_cm": 18.5}
```

### 2. `toll/<gate_id>/response` (Server → ESP32)
Published by the backend after processing a scan (either recording an entry or billing an exit).
```json
{"authorized": true, "balance": "15.00", "reason": "OK"}
```
Denied (insufficient funds):
```json
{"authorized": false, "balance": "2.00", "reason": "INSUFFICIENT_FUNDS"}
```
Denied (other error, e.g. unknown card):
```json
{"authorized": false, "reason": "UNKNOWN_CARD"}
```

### 3. `toll/<gate_id>/telemetry` (ESP32 → Server)
Published on gate events (vehicle detected, gate opened/closed) and periodically for dashboard charts.
```json
{"distance_cm": 18.5, "gate_state": "CLOSED", "mode": "ENTRY"}
```

### 4. `toll/<gate_id>/cmd` (Server → ESP32)
Published by the admin panel to configure or remotely control a gate.
```json
{"mode": "EXIT"}
```
or:
```json
{"action": "open"}
```
(`action` supports `"open"` or `"close"`; `mode` supports `"ENTRY"` or `"EXIT"`.)

---

## Database Schema (`db/init.sql`)

| Table | Type | Purpose |
| :--- | :--- | :--- |
| `devices` | Relational | Registered gates (`gate_id`, `name`, `mode`: `ENTRY`/`EXIT`, `last_seen`) |
| `users` | Relational | Registered RFID cards (`rfid_uid`, `owner_name`, `balance`) |
| `routes` | Relational | Toll price for each `(entry_gate_id, exit_gate_id)` pair |
| `active_trips` | Relational | Tracks vehicles currently between an entry gate and an exit gate |
| `telemetry` | **TimescaleDB Hypertable** | Time-series events (`time`, `gate_id`, `event_type`, `rfid_uid`, `distance_cm`, `amount`, `gate_state`) |

## Starting the Services & Accessing the Web Dashboard

### 1. Start Docker Services (Mosquitto + TimescaleDB)
```bash
cd /home/student/backend
docker compose up -d
```

### 2. Start the FastAPI Backend & MQTT Worker
Activate the virtual environment and start the web server on port `8000`:
```bash
cd /home/student/backend
source .venv/bin/activate
uvicorn app.main:app --host 0.0.0.0 --port 8000
```
*(On a fresh machine where `.venv` doesn't exist yet, create it once first: `python3 -m venv .venv && source .venv/bin/activate && pip install -r app/requirements.txt`.)*

### 3. Open the Admin & Metrics Website
Once `uvicorn` is running, open in your browser:
- **Admin & Telemetry Dashboard:** `http://localhost:8000/`
  *(From another device on the same network—or from the Windows host with VirtualBox port forwarding `8000 -> 8000` or Bridged Adapter—use `http://<VM_IP>:8000/` or `http://localhost:8000/` on the host.)*
- **Interactive API Docs (Swagger):** `http://localhost:8000/docs`

### What You Can See & Control on the Website
- **Telemetry Metrics & Charts:** Hourly **Gate Events** (Entries, Exits OK, Denied) and **Hourly Revenue** graphs powered by TimescaleDB `time_bucket()`, plus a live table of the latest 25 events (with 5-second auto-refresh).
- **Gates & MQTT Controls:** Live `last_seen` timestamps, one-click `ENTRY` / `EXIT` mode toggle, and remote `Open` / `Close` buttons (pushed to the ESP32 over `toll/<gate_id>/cmd`).
- **RFID Users & Balances:** View all registered RFID tags, register new cards, and top up balances (`+10` / `+50`).
- **Route Pricing:** View and edit toll prices between entry and exit gates.

### 4. Optional: Generate Simulated Telemetry (`simulate_telemetry.py`)
To populate the dashboard charts and live event log without scanning physical tags, run [simulate_telemetry.py](../simulate_telemetry.py) in a separate terminal while `docker compose` and `uvicorn` are running:
```bash
cd /home/student/backend
source .venv/bin/activate
python simulate_telemetry.py
```

**What it publishes (every 4 s by default, adjustable with `--interval <seconds>`):**
- Heartbeat telemetry on `toll/1/telemetry` and `toll/2/telemetry`
- Valid Entry (`Gate 1`) and Exit (`Gate 2`) scans for `374AC663` (updates **Entries**, **Exits OK**, and **Hourly Revenue** charts)
- Low-balance (`6A8AC6A5`) and unknown card (`DEADBEEF`) scans (updates **Denied** events)

Open `http://localhost:8000/` with auto-refresh enabled to monitor the live updates, press `Ctrl+C` to stop, and reset balances afterwards with:
```bash
docker exec -i toll_timescaledb psql -U toll -d tollgate < db/seed.sql
```
