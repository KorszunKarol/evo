#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import sqlite3
from pathlib import Path
from typing import Any


def _scalar(conn: sqlite3.Connection, sql: str, params: tuple[Any, ...] = ()) -> Any:
    row = conn.execute(sql, params).fetchone()
    return None if row is None else row[0]


def _rows(conn: sqlite3.Connection, sql: str, params: tuple[Any, ...] = ()) -> list[dict[str, Any]]:
    cursor = conn.execute(sql, params)
    columns = [description[0] for description in cursor.description]
    return [dict(zip(columns, row)) for row in cursor.fetchall()]


def _table_counts(conn: sqlite3.Connection) -> dict[str, int]:
    names = [
        "ticks",
        "system_timings",
        "events",
        "entity_snapshots",
        "brain_traces",
        "reproduction_funnel",
        "anomalies",
    ]
    return {name: int(_scalar(conn, f"SELECT COUNT(*) FROM {name}") or 0) for name in names}


def build_summary(db_path: Path, top_n: int) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    try:
        conn.row_factory = sqlite3.Row
        run = conn.execute(
            "SELECT run_id, schema_version, telemetry_profile, started_unix_s, scenario_json FROM runs LIMIT 1"
        ).fetchone()
        tick_count = int(_scalar(conn, "SELECT COUNT(*) FROM ticks") or 0)
        first_tick = _scalar(conn, "SELECT MIN(tick) FROM ticks")
        last_tick = _scalar(conn, "SELECT MAX(tick) FROM ticks")

        population = conn.execute(
            """
            SELECT
                MIN(creature_count) AS min_creatures,
                MAX(creature_count) AS max_creatures,
                AVG(creature_count) AS mean_creatures,
                MIN(plant_count) AS min_plants,
                MAX(plant_count) AS max_plants,
                AVG(plant_count) AS mean_plants,
                AVG(mean_energy) AS mean_energy
            FROM ticks
            """
        ).fetchone()

        timings = _rows(
            conn,
            """
            SELECT
                system_name,
                COUNT(*) AS samples,
                AVG(duration_ms) AS avg_ms,
                MAX(duration_ms) AS max_ms,
                SUM(duration_ms) AS total_ms
            FROM system_timings
            GROUP BY system_name
            ORDER BY total_ms DESC
            LIMIT ?
            """,
            (top_n,),
        )

        event_types = _rows(
            conn,
            """
            SELECT type, severity, COUNT(*) AS count
            FROM events
            GROUP BY type, severity
            ORDER BY count DESC, type
            LIMIT ?
            """,
            (top_n,),
        )

        anomalies = _rows(
            conn,
            """
            SELECT tick, severity, code, message, payload_json
            FROM anomalies
            ORDER BY tick DESC
            LIMIT ?
            """,
            (top_n,),
        )

        slow_ticks = _rows(
            conn,
            """
            SELECT tick, sim_time, wall_ms, creature_count, plant_count, anomaly_flags
            FROM ticks
            ORDER BY wall_ms DESC
            LIMIT ?
            """,
            (top_n,),
        )

        payload: dict[str, Any] = {
            "database": str(db_path),
            "database_bytes": db_path.stat().st_size,
            "run": dict(run) if run is not None else None,
            "tick_count": tick_count,
            "tick_range": [first_tick, last_tick],
            "table_counts": _table_counts(conn),
            "population": dict(population) if population is not None else {},
            "top_systems_by_total_ms": timings,
            "event_types": event_types,
            "recent_anomalies": anomalies,
            "slowest_ticks": slow_ticks,
        }

        if payload["run"] and payload["run"].get("scenario_json"):
            try:
                payload["run"]["scenario"] = json.loads(payload["run"].pop("scenario_json"))
            except json.JSONDecodeError:
                pass

        return payload
    finally:
        conn.close()


def main() -> int:
    parser = argparse.ArgumentParser(description="Summarize an evolution SQLite telemetry run.")
    parser.add_argument("database", type=Path, help="Path to telemetry.sqlite")
    parser.add_argument("--top", type=int, default=10, help="Rows to show for ranked sections")
    parser.add_argument("--pretty", action="store_true", help="Pretty-print JSON")
    args = parser.parse_args()

    if not args.database.exists():
        raise SystemExit(f"Missing telemetry database: {args.database}")

    summary = build_summary(args.database, max(1, args.top))
    if args.pretty:
        print(json.dumps(summary, indent=2, sort_keys=True))
    else:
        print(json.dumps(summary, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
