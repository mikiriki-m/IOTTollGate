# Admin & Telemetry Web UI Documentation (`web/`)

## High-Level Description

The `web/` directory provides a lightweight, single-page **Admin & Telemetry Dashboard** built with plain HTML, CSS, vanilla JavaScript, and **Chart.js** (via CDN). FastAPI mounts `web/` directly at `/` so no separate web server or frontend build step is needed.

### Features
1. **Gates & Operating Mode:** Displays all registered gates, their current `ENTRY`/`EXIT` mode, `last_seen` timestamp, a one-click mode toggle (persisted in TimescaleDB and pushed to the ESP32 over MQTT), and remote `Open` / `Close` buttons.
2. **Route Pricing:** Lists configured `entry_gate_id → exit_gate_id` toll prices with inline editing and a form to add or update routes.
3. **RFID Users & Balances:** Lists registered RFID cards with quick `+10` / `+50` balance top-up buttons and a form to register new cards.
4. **Telemetry Charts & Recent Log:** Renders hourly **Gate Events** (Entries, Exits OK, Denied), a **Current Revenue** card with KPI tiles (Total Revenue, Paid Exits, Avg Toll, Last Toll) and a live cumulative revenue area curve across individual paid exits, a live **Ultrasonic Distance Sensor** line chart per gate with a dashed `40 cm` vehicle-detection threshold line (filtering out `-1.0` init readings), plus a live table of the latest 25 telemetry events with optional 5-second auto-refresh.

---

## Files & Functions

### `web/index.html` & `web/styles.css`
- Responsive card-based layout with tables, inline forms, Chart.js canvases (`#eventsChart`, `#revenueChart`), and a toast notification banner.

### `web/app.js`
- **`api(path, options)`**: Thin `fetch()` wrapper handling JSON headers and error responses.
- **`loadDevices()` / `switchMode(gateId, mode)` / `sendCommand(gateId, action)`**: Populates the gates table and calls `PUT /api/devices/{id}/mode` and `POST /api/devices/{id}/command`.
- **`loadRoutes()` / `updateRoutePrice(entryGate, exitGate, inputId)`**: Populates the route table and calls `PUT /api/routes`.
- **`loadUsers()` / `topupUser(uid, amount)`**: Populates the RFID users table and calls `POST /api/users/{uid}/topup`.
- **`loadTelemetry()` / `renderDistanceChart(rows)`**: Fetches the latest 40 events from `GET /api/telemetry?limit=40`, renders the per-gate ultrasonic distance line chart (with a `40 cm` detection threshold line), and displays the latest 25 events in the log table.
- **`loadCharts()`**: Fetches 24-hour `time_bucket()` stats from `GET /api/telemetry/stats?hours=24` and renders the bar (events) and line (revenue) Chart.js graphs.
- **`refreshAll()` / `setupAutoRefresh()`**: Refreshes all dashboard sections in parallel and manages the 5-second auto-refresh timer.

---

## Accessing the Dashboard
Start the backend with `uvicorn app.main:app --host 0.0.0.0 --port 8000` and open:
- **Admin Dashboard:** `http://localhost:8000/`
- **Swagger API Docs:** `http://localhost:8000/docs`

### Testing Charts with Simulated Telemetry
To see live chart updates and telemetry logs without physical RFID scans, run `python simulate_telemetry.py` (with `.venv` activated) in another terminal, enable 5-second auto-refresh on the dashboard, and reset balances afterwards using `db/seed.sql`.
