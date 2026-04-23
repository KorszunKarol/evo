from __future__ import annotations

import json
import sqlite3
from pathlib import Path
from typing import Iterable

import numpy as np
import pandas as pd

REQUIRED_METRICS_COLUMNS = {
    "schema_version",
    "run_id",
    "sim_time",
    "total_population",
    "mean_energy",
    "total_feeding_energy",
    "reproduction_rate",
    "death_rate",
    "population_stability_index",
    "soil_mean_nitrogen",
    "rescue_count",
    "cull_count",
}

REQUIRED_SPECIES_COLUMNS = {
    "schema_version",
    "run_id",
    "sim_time",
    "species_id",
    "population",
    "mean_energy",
}


def ensure_out_dir(path: Path) -> None:
    path.mkdir(parents=True, exist_ok=True)


def _validate_columns(frame: pd.DataFrame, required: set[str], name: str) -> None:
    missing = sorted(required.difference(frame.columns))
    if missing:
        raise ValueError(f"{name} is missing required columns: {', '.join(missing)}")


def resolve_database_path(telemetry_dir: Path, run_id: str | None = None) -> Path:
    if telemetry_dir.is_file():
        return telemetry_dir

    candidates: list[Path] = []
    if run_id:
        candidates.append(telemetry_dir / run_id / "telemetry.sqlite")
    candidates.append(telemetry_dir / "telemetry.sqlite")
    candidates.extend(sorted(telemetry_dir.glob("*/telemetry.sqlite")))

    for candidate in candidates:
        if candidate.exists():
            return candidate
    raise FileNotFoundError(f"No telemetry.sqlite found under {telemetry_dir}")


def _load_event_payloads(conn: sqlite3.Connection, run_id: str) -> pd.DataFrame:
    events = pd.read_sql_query(
        "SELECT tick, sim_time, type, severity, entity_id, related_entity_id, genome_id, species_id, payload_json "
        "FROM events ORDER BY tick, id",
        conn,
    )
    if events.empty:
        return events

    payload_rows: list[dict] = []
    for _, row in events.iterrows():
        payload = {}
        try:
            decoded = json.loads(row["payload_json"] or "{}")
            if isinstance(decoded, dict):
                payload = decoded
        except json.JSONDecodeError:
            payload = {}
        payload_rows.append(
            {
                "run_id": run_id,
                "tick": row["tick"],
                "sim_time": row["sim_time"],
                "type": row["type"],
                "severity": row["severity"],
                "entity_id": row["entity_id"],
                "related_entity_id": row["related_entity_id"],
                "genome_id": row["genome_id"],
                "species_id": row["species_id"],
                **payload,
            }
        )
    return pd.DataFrame(payload_rows).sort_values("sim_time").reset_index(drop=True)


def load_metrics(telemetry_dir: Path, run_id: str | None = None) -> pd.DataFrame:
    db_path = resolve_database_path(telemetry_dir, run_id)
    conn = sqlite3.connect(db_path)
    try:
        run = conn.execute(
            "SELECT run_id, schema_version FROM runs LIMIT 1"
        ).fetchone()
        resolved_run_id = str(run[0]) if run is not None else (run_id or db_path.parent.name)
        schema_version = int(run[1]) if run is not None else 1

        ticks = pd.read_sql_query("SELECT * FROM ticks ORDER BY tick", conn)
        if ticks.empty:
            raise ValueError("No tick rows found in telemetry database.")

        feeding = pd.read_sql_query(
            """
            SELECT tick, SUM(CAST(json_extract(payload_json, '$.energy_transferred') AS REAL)) AS total_feeding_energy
            FROM events
            WHERE type = 'feeding_event'
            GROUP BY tick
            """,
            conn,
        )
        frame = ticks.merge(feeding, on="tick", how="left")
        frame["total_feeding_energy"] = frame["total_feeding_energy"].fillna(0.0)

        control = pd.read_sql_query(
            """
            SELECT tick,
                   SUM(CASE WHEN type = 'population_rescue' THEN 1 ELSE 0 END) AS rescue_delta,
                   SUM(CASE WHEN type = 'overpopulation_cull' THEN 1 ELSE 0 END) AS cull_delta
            FROM events
            WHERE type IN ('population_rescue', 'overpopulation_cull')
            GROUP BY tick
            """,
            conn,
        )
        frame = frame.merge(control, on="tick", how="left")
        frame["rescue_delta"] = pd.to_numeric(frame["rescue_delta"], errors="coerce").fillna(0).astype(int)
        frame["cull_delta"] = pd.to_numeric(frame["cull_delta"], errors="coerce").fillna(0).astype(int)

        event_counts = pd.read_sql_query(
            "SELECT tick, COUNT(*) AS event_delta FROM events GROUP BY tick",
            conn,
        )
        frame = frame.merge(event_counts, on="tick", how="left")
        frame["event_delta"] = frame["event_delta"].fillna(0)

        frame["schema_version"] = schema_version
        frame["run_id"] = resolved_run_id
        frame["total_population"] = frame["creature_count"]
        frame["reproduction_rate"] = frame["births_delta"] / frame["fixed_dt"].replace(0, np.nan)
        frame["death_rate"] = frame["deaths_delta"] / frame["fixed_dt"].replace(0, np.nan)
        frame[["reproduction_rate", "death_rate"]] = frame[["reproduction_rate", "death_rate"]].fillna(0.0)
        rolling = frame["total_population"].rolling(60, min_periods=2).std().fillna(0.0)
        frame["population_stability_index"] = 1.0 / (1.0 + rolling)
        frame["rescue_count"] = frame["rescue_delta"].cumsum()
        frame["cull_count"] = frame["cull_delta"].cumsum()
        frame["events_dropped"] = 0
        frame["events_written"] = frame["event_delta"].cumsum()
        frame["effective_sampling_rate"] = 1.0
    finally:
        conn.close()

    if frame.empty:
        raise ValueError("No metric rows found for the selected run_id.")

    _validate_columns(frame, REQUIRED_METRICS_COLUMNS, "telemetry.sqlite ticks")
    frame = frame.sort_values("sim_time").reset_index(drop=True)
    return frame


def load_species_rollups(telemetry_dir: Path, run_id: str | None = None) -> pd.DataFrame:
    db_path = resolve_database_path(telemetry_dir, run_id)
    conn = sqlite3.connect(db_path)
    try:
        run = conn.execute(
            "SELECT run_id, schema_version FROM runs LIMIT 1"
        ).fetchone()
        resolved_run_id = str(run[0]) if run is not None else (run_id or db_path.parent.name)
        schema_version = int(run[1]) if run is not None else 1
        frame = pd.read_sql_query(
            """
            SELECT s.tick,
                   t.sim_time,
                   s.species_id,
                   COUNT(*) AS population,
                   AVG(s.energy) AS mean_energy
            FROM entity_snapshots s
            JOIN ticks t ON t.tick = s.tick
            WHERE s.species_id != 0
            GROUP BY s.tick, t.sim_time, s.species_id
            ORDER BY t.sim_time, s.species_id
            """,
            conn,
        )
    finally:
        conn.close()

    if frame.empty:
        frame = pd.DataFrame(columns=sorted(REQUIRED_SPECIES_COLUMNS))
    else:
        frame["schema_version"] = schema_version
        frame["run_id"] = resolved_run_id

    _validate_columns(frame, REQUIRED_SPECIES_COLUMNS, "telemetry.sqlite entity_snapshots")
    frame = frame.sort_values(["sim_time", "species_id"]).reset_index(drop=True)
    return frame


def maybe_load_events(
    telemetry_dir: Path,
    run_id: str | None = None,
    allowed_types: Iterable[str] | None = None,
) -> pd.DataFrame:
    db_path = resolve_database_path(telemetry_dir, run_id)
    conn = sqlite3.connect(db_path)
    try:
        resolved_run_id = run_id or db_path.parent.name
        run = conn.execute("SELECT run_id FROM runs LIMIT 1").fetchone()
        if run is not None:
            resolved_run_id = str(run[0])
        frame = _load_event_payloads(conn, resolved_run_id)
    finally:
        conn.close()
    if frame.empty:
        return frame
    allowed = set(allowed_types or [])
    if allowed:
        frame = frame[frame["type"].isin(allowed)]
    return frame.sort_values("sim_time").reset_index(drop=True)


def rolling_points_for_window(sim_time: pd.Series, window_seconds: float) -> int:
    if len(sim_time) < 3:
        return 1
    deltas = np.diff(sim_time.to_numpy(dtype=float))
    deltas = deltas[deltas > 0]
    if deltas.size == 0:
        return 1
    dt = float(np.median(deltas))
    if dt <= 0:
        return 1
    return max(1, int(round(window_seconds / dt)))


def downsample_for_plot(frame: pd.DataFrame, x_col: str, max_points: int = 2500) -> pd.DataFrame:
    if len(frame) <= max_points:
        return frame
    indexes = np.linspace(0, len(frame) - 1, num=max_points, dtype=int)
    return frame.iloc[indexes].sort_values(x_col)


def save_summary_json(path: Path, payload: dict) -> None:
    with path.open("w", encoding="utf-8") as handle:
        json.dump(payload, handle, indent=2, sort_keys=True)
