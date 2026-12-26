-- Enable TimescaleDB extension
CREATE EXTENSION IF NOT EXISTS timescaledb;

-- Toll gates (each ESP32 device)
CREATE TABLE IF NOT EXISTS devices (
    gate_id   INTEGER PRIMARY KEY,
    name      TEXT NOT NULL,
    mode      TEXT NOT NULL CHECK (mode IN ('ENTRY', 'EXIT')),
    last_seen TIMESTAMPTZ
);

-- Registered RFID cards and account balances
CREATE TABLE IF NOT EXISTS users (
    rfid_uid   TEXT PRIMARY KEY,
    owner_name TEXT NOT NULL,
    balance    NUMERIC(10, 2) NOT NULL DEFAULT 0.00
);

-- Configurable toll prices between entry and exit gates
CREATE TABLE IF NOT EXISTS routes (
    entry_gate_id INTEGER NOT NULL REFERENCES devices(gate_id) ON DELETE CASCADE,
    exit_gate_id  INTEGER NOT NULL REFERENCES devices(gate_id) ON DELETE CASCADE,
    price         NUMERIC(10, 2) NOT NULL CHECK (price >= 0),
    PRIMARY KEY (entry_gate_id, exit_gate_id)
);

-- Vehicles currently on the highway (entered through an ENTRY gate, not yet exited)
CREATE TABLE IF NOT EXISTS active_trips (
    rfid_uid      TEXT PRIMARY KEY REFERENCES users(rfid_uid) ON DELETE CASCADE,
    entry_gate_id INTEGER NOT NULL REFERENCES devices(gate_id) ON DELETE CASCADE,
    entered_at    TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

-- Time-series telemetry & gate events (TimescaleDB hypertable)
CREATE TABLE IF NOT EXISTS telemetry (
    time        TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    gate_id     INTEGER NOT NULL REFERENCES devices(gate_id) ON DELETE CASCADE,
    event_type  TEXT NOT NULL,
    rfid_uid    TEXT,
    distance_cm REAL,
    amount      NUMERIC(10, 2),
    gate_state  TEXT
);

SELECT create_hypertable('telemetry', 'time', if_not_exists => TRUE);

-- Seed sample gates, route prices, and test RFID cards
INSERT INTO devices (gate_id, name, mode) VALUES
    (1, 'North Gate', 'ENTRY'),
    (2, 'South Gate', 'EXIT')
ON CONFLICT (gate_id) DO NOTHING;

INSERT INTO routes (entry_gate_id, exit_gate_id, price) VALUES
    (1, 2, 10.00),
    (2, 1, 10.00),
    (1, 1, 5.00)
ON CONFLICT (entry_gate_id, exit_gate_id) DO NOTHING;

INSERT INTO users (rfid_uid, owner_name, balance) VALUES
    ('374AC663', 'Alice Kovac', 25.00),
    ('6A8AC6A5', 'Bob Novak',    2.00)
ON CONFLICT (rfid_uid) DO NOTHING;
