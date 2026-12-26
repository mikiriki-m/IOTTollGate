"""Simple MQTT telemetry & scan simulator for monitoring the Admin Dashboard.

Publishes realistic telemetry heartbeats and RFID scan events to Mosquitto
so you can watch the live event log and charts at http://localhost:8000/.

Usage (from /home/student/backend):
    source .venv/bin/activate
    python simulate_telemetry.py
"""

import argparse
import json
import os
import random
import time
import paho.mqtt.client as mqtt

MQTT_HOST = os.getenv("MQTT_HOST", "localhost")
MQTT_PORT = int(os.getenv("MQTT_PORT", "1883"))


def publish_json(client: mqtt.Client, topic: str, payload: dict, qos: int = 0) -> None:
    """Publish a JSON payload and print it so the user can follow along."""
    msg = json.dumps(payload)
    client.publish(topic, msg, qos=qos)
    print(f"-> {topic:20s} {msg}")


def run_simulation(interval: float) -> None:
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    client.connect(MQTT_HOST, MQTT_PORT, keepalive=60)
    client.loop_start()
    print(f"Connected to {MQTT_HOST}:{MQTT_PORT}. Sending telemetry every {interval}s (Ctrl+C to stop)...")

    step = 0
    try:
        while True:
            step += 1

            # 1. Periodic telemetry heartbeat from Gate 1 (ENTRY) and Gate 2 (EXIT)
            publish_json(client, "toll/1/telemetry", {
                "distance_cm": round(random.uniform(45.0, 120.0), 1),
                "gate_state": "CLOSED",
                "mode": "ENTRY",
            })
            publish_json(client, "toll/2/telemetry", {
                "distance_cm": round(random.uniform(45.0, 120.0), 1),
                "gate_state": "CLOSED",
                "mode": "EXIT",
            })

            # 2. Cycle through realistic scan scenarios so all chart metrics update
            action = step % 4
            if action == 1:
                # Valid user enters Gate 1 (North Gate)
                dist = round(random.uniform(10.0, 30.0), 1)
                publish_json(client, "toll/1/scan", {"rfid_uid": "374AC663", "distance_cm": dist}, qos=1)
                publish_json(client, "toll/1/telemetry", {"distance_cm": dist, "gate_state": "OPEN", "mode": "ENTRY"})
            elif action == 2:
                # Valid user exits Gate 2 (South Gate) -> records revenue on the chart
                dist = round(random.uniform(10.0, 30.0), 1)
                publish_json(client, "toll/2/scan", {"rfid_uid": "374AC663", "distance_cm": dist}, qos=1)
                publish_json(client, "toll/2/telemetry", {"distance_cm": dist, "gate_state": "OPEN", "mode": "EXIT"})
            elif action == 3:
                # Low-balance user scans at Gate 1 then Gate 2 (triggers denied / insufficient funds)
                dist = round(random.uniform(10.0, 30.0), 1)
                publish_json(client, "toll/1/scan", {"rfid_uid": "6A8AC6A5", "distance_cm": dist}, qos=1)
                publish_json(client, "toll/2/scan", {"rfid_uid": "6A8AC6A5", "distance_cm": dist}, qos=1)
            else:
                # Unknown RFID card -> triggers denied event
                dist = round(random.uniform(10.0, 30.0), 1)
                publish_json(client, "toll/1/scan", {"rfid_uid": "DEADBEEF", "distance_cm": dist}, qos=1)

            time.sleep(interval)
    except KeyboardInterrupt:
        print("\nStopped telemetry simulation.")
    finally:
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Simulate MQTT toll gate telemetry and RFID scans.")
    parser.add_argument("--interval", type=float, default=4.0, help="Seconds between cycles (default: 4.0)")
    args = parser.parse_args()
    run_simulation(args.interval)
