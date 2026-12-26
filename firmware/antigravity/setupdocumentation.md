# Presentation & Fresh Machine Setup Guide

Step-by-step instructions to clone the project from Git, bring up the MQTT broker and database, configure networking, and flash the ESP32-S3 on a new machine or presentation network.

---

## 1. Recommended Presentation Network Setup

Classroom or university Wi-Fi often has **client isolation** (blocking devices on the same Wi-Fi from talking to each other) or captive portals.

- **Use a 2.4 GHz phone hotspot** (ESP32-S3 only supports **2.4 GHz**, not 5 GHz).
- Connect **both** the presentation laptop and the ESP32-S3 to that hotspot.

---

## 2. Clone & Start Infrastructure (Docker)

1. Clone your project repository (and backend/Docker repository if separate):
   ```bash
   git clone <your-repo-url>
   ```
2. Start the MQTT broker (`toll_mosquitto` on port `1883`), TimescaleDB (`toll_timescaledb` on port `5433`), and your backend service:
   ```bash
   docker compose up -d
   ```
3. Verify the containers are running:
   ```bash
   docker ps
   ```

---

## 3. Configure Networking (Bridged Adapter Recommended)

### Case A — VirtualBox Bridged Adapter *(Recommended — no Windows firewall/admin access needed)*
Using **Bridged Adapter** lets the Linux VM get its own IP directly on the Wi-Fi / hotspot network, completely bypassing the Windows host firewall:
1. In **VirtualBox → VM Settings → Network → Adapter 1**:
   - Change **Attached to** from `NAT` to **Bridged Adapter**.
   - Select your active **Wi-Fi adapter** in the **Name** dropdown and click **OK**.
2. Restart the VM (or toggle the VM's wired network **Off → On**) so it obtains a new IP from the router/hotspot.
3. Inside the VM, verify you have a LAN IP (not `10.0.2.15`):
   ```bash
   hostname -I
   ```
4. If the Linux VM has `ufw` enabled, make sure port `1883` is allowed:
   ```bash
   sudo ufw status
   # If active and 1883 is not listed:
   sudo ufw allow 1883/tcp
   ```
*(Tip: Some phone hotspots or campus networks restrict bridged Wi-Fi MAC addresses. Test Bridged Adapter with your phone hotspot once before presentation day to be 100% sure the VM gets an IP!)*

### Case B — Running Docker Natively (Windows Docker Desktop / macOS / Native Linux)
- You **do not** need VirtualBox port forwarding.
- On **Windows**, allow incoming MQTT traffic through Windows Defender Firewall (requires admin rights):
  1. Open **Windows Defender Firewall with Advanced Security** → **Inbound Rules** → **New Rule...**
  2. Choose **Port** → **TCP** → Specific local ports: **`1883`**.
  3. Select **Allow the connection** → check **Private** → name it `MQTT 1883` → **Finish**.

### Case C — VirtualBox NAT + Port Forwarding *(Requires Windows admin rights)*
1. Add the **Windows Defender Firewall** Inbound Rule for TCP port **`1883`** (same steps as Case B).
2. In **VirtualBox → VM Settings → Network → Adapter 1 (NAT) → Advanced → Port Forwarding**, add:
   - **Protocol:** `TCP`
   - **Host IP:** *(leave blank)*
   - **Host Port:** `1883`
   - **Guest IP:** `10.0.2.15` *(or leave blank)*
   - **Guest Port:** `1883`

---

## 4. Seed / Reset the Database

On a **brand-new machine**, `docker compose up -d` in `backend/` automatically runs `db/init.sql` on first startup, which already creates the tables, gates, routes, and your two test users (`374AC663` and `6A8AC6A5`).

To **reset** balances (`25.00` and `2.00`) and clear `active_trips` before a demo (from the `backend/` directory):

```bash
docker exec -i toll_timescaledb psql -U toll -d tollgate < db/seed.sql
```

---

## 5. Find the Broker Machine's IP Address

- **Windows (host running Docker Desktop or VirtualBox NAT):**
  Run `ipconfig` in Command Prompt and note the **Wireless LAN adapter Wi-Fi → IPv4 Address** (e.g., `192.168.1.9` or `192.168.43.120`).
- **Native Linux / Bridged VM:**
  Run `hostname -I` and note the `192.168.x.x` address.

---

## 6. Configure & Flash the ESP32-S3

1. Update `MQTT_BROKER_URI` in `main/main.c` to match the IP from Step 5:
   ```c
   #define MQTT_BROKER_URI "mqtt://<BROKER_IP>:1883"
   ```
2. Update the Wi-Fi SSID and password in ESP-IDF configuration:
   ```bash
   idf.py menuconfig
   ```
   Set `CONFIG_WIFI_MANAGER_SSID` and `CONFIG_WIFI_MANAGER_PASSWORD` to your presentation Wi-Fi / phone hotspot credentials, then save and exit.
3. **Erase flash (NVS) and flash the firmware:**
   > **Important:** `wifi_manager` loads Wi-Fi credentials from **NVS first** and only reads `menuconfig` defaults when NVS is empty. Whenever you switch to a new Wi-Fi network, run `erase-flash` first so the ESP32 does not keep trying to connect to the old network.

   **Linux:**
   ```bash
   idf.py -p /dev/ttyACM0 erase-flash flash monitor
   ```
   **Windows (replace `COM3` with your ESP32's COM port):**
   ```powershell
   idf.py -p COM3 erase-flash flash monitor
   ```

---

## 7. Quick Pre-Presentation Verification

1. Confirm the ESP-IDF monitor logs:
   ```text
   I (...) WIFI_MANAGER: Got IP: ...
   I (...) MAIN: Toll gate 1 ready (mode=ENTRY)
   I (...) MAIN: MQTT connected to mqtt://<BROKER_IP>:1883
   ```
2. In another terminal, monitor live MQTT messages:
   ```bash
   docker exec -it toll_mosquitto mosquitto_sub -h localhost -t 'toll/#' -v
   ```
3. Hold your hand within `40 cm` of the HC-SR04 sensor and tap tag `374AC663` to confirm end-to-end scan → authorization → barrier open.
4. Re-run the reset script (from `backend/`) right before presenting so balances are clean:
   ```bash
   docker exec -i toll_timescaledb psql -U toll -d tollgate < db/seed.sql
   ```
5. Follow the demo scenarios in [testcasesdocumentation.md](testcasesdocumentation.md).
