"""PostgreSQL / TimescaleDB data access and toll transaction logic."""

from decimal import Decimal
import os
import psycopg
from psycopg.rows import dict_row

DATABASE_URL = os.getenv(
    "DATABASE_URL",
    "postgresql://toll:tollpassword@localhost:5433/tollgate",
)


def get_conn() -> psycopg.Connection:
    """Open a new database connection returning rows as dicts."""
    return psycopg.connect(DATABASE_URL, row_factory=dict_row)


def list_devices() -> list[dict]:
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            "SELECT gate_id, name, mode, last_seen FROM devices ORDER BY gate_id"
        )
        return cur.fetchall()


def set_device_mode(gate_id: int, mode: str) -> dict | None:
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            UPDATE devices
            SET mode = %s
            WHERE gate_id = %s
            RETURNING gate_id, name, mode, last_seen
            """,
            (mode, gate_id),
        )
        return cur.fetchone()


def list_routes() -> list[dict]:
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            SELECT entry_gate_id, exit_gate_id, price
            FROM routes
            ORDER BY entry_gate_id, exit_gate_id
            """
        )
        return cur.fetchall()


def upsert_route(entry_gate_id: int, exit_gate_id: int, price: Decimal) -> dict:
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            INSERT INTO routes (entry_gate_id, exit_gate_id, price)
            VALUES (%s, %s, %s)
            ON CONFLICT (entry_gate_id, exit_gate_id)
            DO UPDATE SET price = EXCLUDED.price
            RETURNING entry_gate_id, exit_gate_id, price
            """,
            (entry_gate_id, exit_gate_id, price),
        )
        return cur.fetchone()


def list_users() -> list[dict]:
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            "SELECT rfid_uid, owner_name, balance FROM users ORDER BY rfid_uid"
        )
        return cur.fetchall()


def upsert_user(rfid_uid: str, owner_name: str, balance: Decimal) -> dict:
    uid = rfid_uid.strip().upper()
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            INSERT INTO users (rfid_uid, owner_name, balance)
            VALUES (%s, %s, %s)
            ON CONFLICT (rfid_uid)
            DO UPDATE SET owner_name = EXCLUDED.owner_name, balance = EXCLUDED.balance
            RETURNING rfid_uid, owner_name, balance
            """,
            (uid, owner_name, balance),
        )
        return cur.fetchone()


def topup_user(rfid_uid: str, amount: Decimal) -> dict | None:
    uid = rfid_uid.strip().upper()
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            UPDATE users
            SET balance = balance + %s
            WHERE rfid_uid = %s
            RETURNING rfid_uid, owner_name, balance
            """,
            (amount, uid),
        )
        return cur.fetchone()


def record_telemetry(
    gate_id: int,
    distance_cm: float | None,
    gate_state: str | None,
    event_type: str = "STATUS",
) -> None:
    """Update device last_seen and insert a telemetry point into the hypertable."""
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            "UPDATE devices SET last_seen = NOW() WHERE gate_id = %s",
            (gate_id,),
        )
        if cur.rowcount == 0:
            # Ignore unknown gate_ids so foreign-key constraint never crashes worker
            return
        cur.execute(
            """
            INSERT INTO telemetry (gate_id, event_type, distance_cm, gate_state)
            VALUES (%s, %s, %s, %s)
            """,
            (gate_id, event_type, distance_cm, gate_state),
        )


def process_scan(gate_id: int, rfid_uid: str, distance_cm: float | None) -> dict:
    """
    Process an RFID scan in a single atomic transaction.
    Returns a dict matching the ESP32 MQTT response contract:
      {"authorized": bool, "balance": "12.50", "reason": "..."}
    """
    uid = rfid_uid.strip().upper()

    with get_conn() as conn, conn.cursor() as cur:
        # 1. Verify gate exists and update last_seen
        cur.execute(
            """
            UPDATE devices
            SET last_seen = NOW()
            WHERE gate_id = %s
            RETURNING gate_id, mode
            """,
            (gate_id,),
        )
        device = cur.fetchone()
        if device is None:
            return {"authorized": False, "reason": "UNKNOWN_GATE"}

        # 2. Look up user and lock row so concurrent scans can't double-spend
        cur.execute(
            "SELECT rfid_uid, balance FROM users WHERE rfid_uid = %s FOR UPDATE",
            (uid,),
        )
        user = cur.fetchone()
        if user is None:
            cur.execute(
                """
                INSERT INTO telemetry (gate_id, event_type, rfid_uid, distance_cm)
                VALUES (%s, 'UNKNOWN_CARD', %s, %s)
                """,
                (gate_id, uid, distance_cm),
            )
            return {"authorized": False, "reason": "UNKNOWN_CARD"}

        balance: Decimal = user["balance"]

        # 3. ENTRY mode: record where the vehicle entered and grant access
        if device["mode"] == "ENTRY":
            cur.execute(
                """
                INSERT INTO active_trips (rfid_uid, entry_gate_id, entered_at)
                VALUES (%s, %s, NOW())
                ON CONFLICT (rfid_uid)
                DO UPDATE SET entry_gate_id = EXCLUDED.entry_gate_id, entered_at = NOW()
                """,
                (uid, gate_id),
            )
            cur.execute(
                """
                INSERT INTO telemetry (gate_id, event_type, rfid_uid, distance_cm)
                VALUES (%s, 'ENTRY', %s, %s)
                """,
                (gate_id, uid, distance_cm),
            )
            return {"authorized": True, "balance": f"{balance:.2f}", "reason": "OK"}

        # 4. EXIT mode: find active trip, look up route price, and charge user
        cur.execute(
            "SELECT entry_gate_id FROM active_trips WHERE rfid_uid = %s",
            (uid,),
        )
        trip = cur.fetchone()
        if trip is None:
            cur.execute(
                """
                INSERT INTO telemetry (gate_id, event_type, rfid_uid, distance_cm)
                VALUES (%s, 'NO_ENTRY_RECORD', %s, %s)
                """,
                (gate_id, uid, distance_cm),
            )
            return {
                "authorized": False,
                "balance": f"{balance:.2f}",
                "reason": "NO_ENTRY_RECORD",
            }

        cur.execute(
            """
            SELECT price FROM routes
            WHERE entry_gate_id = %s AND exit_gate_id = %s
            """,
            (trip["entry_gate_id"], gate_id),
        )
        route = cur.fetchone()
        if route is None:
            return {
                "authorized": False,
                "balance": f"{balance:.2f}",
                "reason": "NO_ROUTE_PRICE",
            }

        price: Decimal = route["price"]
        if balance < price:
            cur.execute(
                """
                INSERT INTO telemetry (gate_id, event_type, rfid_uid, distance_cm, amount)
                VALUES (%s, 'EXIT_DENIED', %s, %s, %s)
                """,
                (gate_id, uid, distance_cm, price),
            )
            return {
                "authorized": False,
                "balance": f"{balance:.2f}",
                "reason": "INSUFFICIENT_FUNDS",
            }

        new_balance = balance - price
        cur.execute(
            "UPDATE users SET balance = %s WHERE rfid_uid = %s",
            (new_balance, uid),
        )
        cur.execute("DELETE FROM active_trips WHERE rfid_uid = %s", (uid,))
        cur.execute(
            """
            INSERT INTO telemetry (gate_id, event_type, rfid_uid, distance_cm, amount)
            VALUES (%s, 'EXIT_OK', %s, %s, %s)
            """,
            (gate_id, uid, distance_cm, price),
        )
        return {"authorized": True, "balance": f"{new_balance:.2f}", "reason": "OK"}


def get_telemetry(gate_id: int | None = None, limit: int = 100) -> list[dict]:
    with get_conn() as conn, conn.cursor() as cur:
        if gate_id:
            cur.execute(
                """
                SELECT time, gate_id, event_type, rfid_uid, distance_cm, amount, gate_state
                FROM telemetry
                WHERE gate_id = %s
                ORDER BY time DESC
                LIMIT %s
                """,
                (gate_id, limit),
            )
        else:
            cur.execute(
                """
                SELECT time, gate_id, event_type, rfid_uid, distance_cm, amount, gate_state
                FROM telemetry
                ORDER BY time DESC
                LIMIT %s
                """,
                (limit,),
            )
        return cur.fetchall()


def get_telemetry_stats(hours: int = 24) -> list[dict]:
    """Hourly aggregates using TimescaleDB time_bucket() for dashboard charts."""
    with get_conn() as conn, conn.cursor() as cur:
        cur.execute(
            """
            SELECT
                time_bucket('1 hour', time) AS bucket,
                gate_id,
                COUNT(*) FILTER (WHERE event_type = 'ENTRY') AS entries,
                COUNT(*) FILTER (WHERE event_type = 'EXIT_OK') AS exits_ok,
                COUNT(*) FILTER (WHERE event_type = 'EXIT_DENIED') AS exits_denied,
                COALESCE(SUM(amount) FILTER (WHERE event_type = 'EXIT_OK'), 0) AS revenue
            FROM telemetry
            WHERE time >= NOW() - (%s || ' hours')::INTERVAL
            GROUP BY bucket, gate_id
            ORDER BY bucket ASC, gate_id
            """,
            (hours,),
        )
        return cur.fetchall()
