"""FastAPI REST API for the Smart Toll Gate admin panel & telemetry."""

from contextlib import asynccontextmanager
from decimal import Decimal
import logging
from pathlib import Path
from typing import Literal

from fastapi import FastAPI, HTTPException, Query
from fastapi.middleware.cors import CORSMiddleware
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

from app import db
from app.mqtt_worker import mqtt_worker

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
)


@asynccontextmanager
async def lifespan(app: FastAPI):
    mqtt_worker.start()
    yield
    mqtt_worker.stop()


app = FastAPI(title="Smart Toll Gate API", lifespan=lifespan)

# Allow local web dashboard to call the API during development
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_methods=["*"],
    allow_headers=["*"],
)


class ModeUpdate(BaseModel):
    mode: Literal["ENTRY", "EXIT"]


class GateCommand(BaseModel):
    action: Literal["open", "close"]


class RouteUpsert(BaseModel):
    entry_gate_id: int = Field(ge=1)
    exit_gate_id: int = Field(ge=1)
    price: Decimal = Field(ge=0)


class UserUpsert(BaseModel):
    rfid_uid: str = Field(min_length=2, max_length=20)
    owner_name: str = Field(min_length=1, max_length=100)
    balance: Decimal = Field(default=Decimal("0.00"), ge=0)


class BalanceTopup(BaseModel):
    amount: Decimal = Field(gt=0)


@app.get("/api/health")
def health():
    return {"status": "ok"}


@app.get("/api/devices")
def get_devices():
    return db.list_devices()


@app.put("/api/devices/{gate_id}/mode")
def update_device_mode(gate_id: int, body: ModeUpdate):
    device = db.set_device_mode(gate_id, body.mode)
    if device is None:
        raise HTTPException(status_code=404, detail="Device not found")
    mqtt_worker.publish_command(gate_id, {"mode": body.mode})
    return device


@app.post("/api/devices/{gate_id}/command")
def send_device_command(gate_id: int, body: GateCommand):
    mqtt_worker.publish_command(gate_id, {"action": body.action})
    return {"gate_id": gate_id, "action": body.action, "sent": True}


@app.get("/api/routes")
def get_routes():
    return db.list_routes()


@app.put("/api/routes")
def save_route(body: RouteUpsert):
    return db.upsert_route(body.entry_gate_id, body.exit_gate_id, body.price)


@app.get("/api/users")
def get_users():
    return db.list_users()


@app.post("/api/users")
def save_user(body: UserUpsert):
    return db.upsert_user(body.rfid_uid, body.owner_name, body.balance)


@app.post("/api/users/{rfid_uid}/topup")
def topup_user_balance(rfid_uid: str, body: BalanceTopup):
    user = db.topup_user(rfid_uid, body.amount)
    if user is None:
        raise HTTPException(status_code=404, detail="User not found")
    return user


@app.get("/api/telemetry")
def get_telemetry(
    gate_id: int | None = None,
    limit: int = Query(default=100, ge=1, le=1000),
):
    return db.get_telemetry(gate_id=gate_id, limit=limit)


@app.get("/api/telemetry/stats")
def get_telemetry_stats(hours: int = Query(default=24, ge=1, le=720)):
    return db.get_telemetry_stats(hours=hours)


# Serve the Admin & Telemetry Web UI at http://<host>:8000/
WEB_DIR = Path(__file__).resolve().parent.parent / "web"
if WEB_DIR.is_dir():
    app.mount("/", StaticFiles(directory=WEB_DIR, html=True), name="web")
