# IoT Smart Toll Gate System (MQTT + ESP32-S3 + TimescaleDB)

An end-to-end IoT automated toll gate system combining an **ESP32-S3** edge node, **Eclipse Mosquitto (MQTT)**, **TimescaleDB (PostgreSQL 16)**, a **FastAPI** backend, and a live **Admin & Telemetry Web Dashboard**.

---

## Repository Structure

```text
.
├── firmware/                  # ESP32-S3 ESP-IDF project (sensors, RFID, LCD, stepper, buzzer, MQTT)
│   ├── main/                  # Main application & MQTT client
│   ├── components/            # Modular hardware drivers (wifi_manager, scanner, sensor, ecran, motor, buzzer)
│   └── antigravity/           # Hardware, MQTT, presentation setup, and test case docs
└── backend/                   # Server, MQTT worker, Docker stack & Web UI
    ├── docker-compose.yml     # Mosquitto (:1883) + TimescaleDB (:5433)
    ├── mosquitto/             # Broker configuration
    ├── db/                    # init.sql (auto-runs on first boot) & seed.sql (demo reset)
    ├── app/                   # FastAPI REST API + paho-mqtt worker + TimescaleDB queries
    ├── web/                   # Admin & Telemetry Dashboard (Chart.js)
    ├── simulate_telemetry.py  # Optional MQTT telemetry & scan simulator
    └── antigravity/           # Backend, API, and Web UI docs
```

---

## Quick Start

### 1. Start MQTT Broker & TimescaleDB
```bash
cd backend
docker compose up -d
```
On first boot, TimescaleDB automatically runs `backend/db/init.sql` to create all tables, routes, gates, and seeded test users (`374AC663` and `6A8AC6A5`).

### 2. Start the FastAPI Backend & Admin Dashboard
```bash
cd backend
python3 -m venv .venv
source .venv/bin/activate
pip install -r app/requirements.txt
uvicorn app.main:app --host 0.0.0.0 --port 8000
```
Open in your browser:
- **Admin & Telemetry Dashboard:** `http://localhost:8000/`
- **Interactive API Docs (Swagger):** `http://localhost:8000/docs`

### 3. Configure & Flash the ESP32-S3
1. Update `MQTT_BROKER_URI` in `firmware/main/main.c` to your broker machine's LAN IP (`mqtt://<BROKER_IP>:1883`).
2. Configure Wi-Fi credentials via `idf.py menuconfig` (`CONFIG_WIFI_MANAGER_SSID` / `CONFIG_WIFI_MANAGER_PASSWORD`).
3. Erase NVS and flash (required whenever switching Wi-Fi networks):
   ```bash
   cd firmware
   idf.py -p /dev/ttyACM0 erase-flash flash monitor
   ```

---

## Documentation
- **Presentation & Fresh Machine Setup:** [firmware/antigravity/setupdocumentation.md](firmware/antigravity/setupdocumentation.md)
- **Test Cases Matrix:** [firmware/antigravity/testcasesdocumentation.md](firmware/antigravity/testcasesdocumentation.md)
- **MQTT Protocol & Backend Guide:** [backend/antigravity/backenddocumentation.md](backend/antigravity/backenddocumentation.md)
- **Admin & Telemetry Web UI:** [backend/antigravity/webdocumentation.md](backend/antigravity/webdocumentation.md)
