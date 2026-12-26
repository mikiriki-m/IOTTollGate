-- Demo Reset / Seed Script for the Toll Gate System (tollgate DB)
-- Usage (from backend/ directory):
--   docker exec -i toll_timescaledb psql -U toll -d tollgate < db/seed.sql

BEGIN;

-- Clear any leftover active trips from previous tests
DELETE FROM active_trips;

-- Ensure gates exist
INSERT INTO devices (gate_id, name, mode) VALUES
    (1, 'North Gate', 'ENTRY'),
    (2, 'South Gate', 'EXIT')
ON CONFLICT (gate_id) DO UPDATE
SET name = EXCLUDED.name,
    mode = EXCLUDED.mode;

-- Ensure route prices exist (1 -> 1 allows single-gate ENTRY -> EXIT demos)
INSERT INTO routes (entry_gate_id, exit_gate_id, price) VALUES
    (1, 2, 10.00),
    (2, 1, 10.00),
    (1, 1,  5.00)
ON CONFLICT (entry_gate_id, exit_gate_id) DO UPDATE
SET price = EXCLUDED.price;

-- Seed / reset fictional RFID test users
INSERT INTO users (rfid_uid, owner_name, balance) VALUES
    ('374AC663', 'Alice Kovac', 25.00),  -- Sufficient balance (happy path)
    ('6A8AC6A5', 'Bob Novak',    2.00)   -- Insufficient balance (< 5.00 route price)
ON CONFLICT (rfid_uid) DO UPDATE
SET owner_name = EXCLUDED.owner_name,
    balance    = EXCLUDED.balance;

COMMIT;

-- Verify seeded state
SELECT * FROM devices ORDER BY gate_id;
SELECT * FROM routes ORDER BY entry_gate_id, exit_gate_id;
SELECT * FROM users ORDER BY rfid_uid;
