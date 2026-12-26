"""MQTT worker bridging ESP32 toll gates with TimescaleDB."""

import json
import logging
import os
import paho.mqtt.client as mqtt

from app import db

logger = logging.getLogger("mqtt_worker")

MQTT_HOST = os.getenv("MQTT_HOST", "localhost")
MQTT_PORT = int(os.getenv("MQTT_PORT", "1883"))


class MqttWorker:
    def __init__(self) -> None:
        self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        self.client.on_connect = self._on_connect
        self.client.on_message = self._on_message
        self.client.on_disconnect = self._on_disconnect

    def _on_connect(self, client, userdata, flags, reason_code, properties) -> None:
        if reason_code == 0:
            logger.info("Connected to MQTT broker %s:%s", MQTT_HOST, MQTT_PORT)
            client.subscribe("toll/+/scan", qos=1)
            client.subscribe("toll/+/telemetry", qos=0)
        else:
            logger.error("MQTT connection failed (reason_code=%s)", reason_code)

    def _on_disconnect(self, client, userdata, flags, reason_code, properties) -> None:
        logger.warning("Disconnected from MQTT broker (reason_code=%s)", reason_code)

    def _on_message(self, client, userdata, msg: mqtt.MQTTMessage) -> None:
        # Expected topic format: toll/<gate_id>/<channel>
        parts = msg.topic.split("/")
        if len(parts) != 3 or parts[0] != "toll":
            return

        try:
            gate_id = int(parts[1])
        except ValueError:
            logger.warning("Ignoring non-numeric gate_id in topic %s", msg.topic)
            return

        channel = parts[2]
        try:
            payload = json.loads(msg.payload.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            logger.warning("Invalid JSON on %s", msg.topic)
            return

        if channel == "scan":
            self._handle_scan(gate_id, payload)
        elif channel == "telemetry":
            self._handle_telemetry(gate_id, payload)

    def _handle_scan(self, gate_id: int, payload: dict) -> None:
        rfid_uid = payload.get("rfid_uid")
        distance_cm = payload.get("distance_cm")
        if not isinstance(rfid_uid, str) or not rfid_uid.strip():
            logger.warning("Scan missing rfid_uid on %s", gate_id)
            return

        try:
            result = db.process_scan(gate_id, rfid_uid, distance_cm)
        except Exception:
            logger.exception("Database error while processing scan for %s", gate_id)
            result = {"authorized": False, "reason": "SERVER_ERROR"}

        resp_topic = f"toll/{gate_id}/response"
        self.client.publish(resp_topic, json.dumps(result), qos=1)
        logger.info("Scan %s (%s) -> %s", gate_id, rfid_uid, result)

    def _handle_telemetry(self, gate_id: int, payload: dict) -> None:
        distance_cm = payload.get("distance_cm")
        gate_state = payload.get("gate_state")
        try:
            db.record_telemetry(gate_id, distance_cm, gate_state)
        except Exception:
            logger.exception("Database error while saving telemetry for %s", gate_id)

    def start(self) -> None:
        """Connect asynchronously so FastAPI starts even if Mosquitto is still booting."""
        self.client.connect_async(MQTT_HOST, MQTT_PORT, keepalive=60)
        self.client.loop_start()

    def stop(self) -> None:
        self.client.loop_stop()
        self.client.disconnect()

    def publish_command(self, gate_id: int, command: dict) -> None:
        """Send a mode or open/close command to toll/<gate_id>/cmd."""
        topic = f"toll/{gate_id}/cmd"
        self.client.publish(topic, json.dumps(command), qos=1)
        logger.info("Published cmd to %s: %s", topic, command)


mqtt_worker = MqttWorker()
