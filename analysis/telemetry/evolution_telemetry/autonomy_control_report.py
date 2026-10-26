#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import math
import sqlite3
from collections import Counter
from pathlib import Path
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json


def _safe_json(payload: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(payload or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def _as_float(value: Any, default: float = 0.0) -> float:
    try:
        out = float(value)
    except (TypeError, ValueError):
        return default
    return out if math.isfinite(out) else default


def _percentile(values: list[float], pct: float) -> float:
    clean = sorted(v for v in values if math.isfinite(v))
    if not clean:
        return 0.0
    if len(clean) == 1:
        return clean[0]
    rank = (len(clean) - 1) * (pct / 100.0)
    lo = math.floor(rank)
    hi = math.ceil(rank)
    if lo == hi:
        return clean[int(rank)]
    return clean[lo] + (clean[hi] - clean[lo]) * (rank - lo)


def _load_brain_outputs(conn: sqlite3.Connection) -> list[sqlite3.Row]:
    return conn.execute(
        """
        SELECT tick, entity_id, payload_json
        FROM events
        WHERE type='brain_output'
        ORDER BY tick, entity_id
        """
    ).fetchall()


def _load_event_counts(conn: sqlite3.Connection) -> Counter[str]:
    counts: Counter[str] = Counter()
    for row in conn.execute("SELECT type, COUNT(*) AS n FROM events GROUP BY type"):
        counts[str(row["type"])] = int(row["n"])
    return counts


def analyze(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        rows = _load_brain_outputs(conn)
        errors: list[float] = []
        strengths: list[float] = []
        reachable_strengths: list[float] = []
        confident = 0
        reachable_confident = 0
        reachable_eat = 0
        aligned = 0
        anti_aligned = 0
        eat_by_bucket: Counter[str] = Counter()
        total_by_bucket: Counter[str] = Counter()
        for row in rows:
            payload = _safe_json(row["payload_json"])
            confidence = _as_float(payload.get("positive_food_confidence"))
            strength = _as_float(payload.get("food_payoff_strength"))
            reachable_confidence = _as_float(payload.get("reachable_food_confidence"))
            reachable_strength = _as_float(payload.get("reachable_food_strength"))
            eat_intent = bool(payload.get("eat", payload.get("final_eat", False)))
            if confidence > 0.05:
                confident += 1
                errors.append(_as_float(payload.get("food_payoff_bearing_error"), 1.0))
                strengths.append(strength)
                if bool(payload.get("food_payoff_aligned")):
                    aligned += 1
                if bool(payload.get("food_payoff_anti_aligned")):
                    anti_aligned += 1
            if reachable_confidence > 0.05:
                reachable_confident += 1
                reachable_strengths.append(reachable_strength)
                if eat_intent:
                    reachable_eat += 1
            energy_frac = _as_float(payload.get("energy_frac"))
            if energy_frac < 0.25:
                bucket = "low"
            elif energy_frac < 0.60:
                bucket = "mid"
            else:
                bucket = "high"
            total_by_bucket[bucket] += 1
            if eat_intent:
                eat_by_bucket[bucket] += 1

        event_counts = _load_event_counts(conn)
    finally:
        conn.close()

    total_brain = len(rows)
    return {
        "database": str(db_path),
        "brain_output_rows": total_brain,
        "confident_food_payoff_rows": confident,
        "food_payoff_coverage": confident / total_brain if total_brain else 0.0,
        "bearing_error": {
            "mean": sum(errors) / len(errors) if errors else 0.0,
            "p50": _percentile(errors, 50),
            "p90": _percentile(errors, 90),
        },
        "alignment": {
            "aligned_rows": aligned,
            "anti_aligned_rows": anti_aligned,
            "aligned_fraction": aligned / confident if confident else 0.0,
            "anti_aligned_fraction": anti_aligned / confident if confident else 0.0,
        },
        "food_payoff_strength": {
            "mean": sum(strengths) / len(strengths) if strengths else 0.0,
            "p50": _percentile(strengths, 50),
            "p90": _percentile(strengths, 90),
        },
        "reachable_food": {
            "confident_rows": reachable_confident,
            "coverage": reachable_confident / total_brain if total_brain else 0.0,
            "eat_rows": reachable_eat,
            "eat_fraction": reachable_eat / reachable_confident if reachable_confident else 0.0,
            "strength_mean": sum(reachable_strengths) / len(reachable_strengths)
            if reachable_strengths
            else 0.0,
            "strength_p90": _percentile(reachable_strengths, 90),
        },
        "eat_intent_by_energy_bucket": {
            bucket: {
                "rows": total_by_bucket[bucket],
                "eat_rows": eat_by_bucket[bucket],
                "eat_fraction": eat_by_bucket[bucket] / total_by_bucket[bucket]
                if total_by_bucket[bucket]
                else 0.0,
            }
            for bucket in ("low", "mid", "high")
        },
        "event_counts": dict(event_counts),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Report autonomous sensor-action control metrics.")
    parser.add_argument("--telemetry-dir", type=Path, required=True)
    parser.add_argument("--run-id", default=None)
    parser.add_argument("--out-json", type=Path, default=None)
    args = parser.parse_args()

    db_path = resolve_database_path(args.telemetry_dir, args.run_id)
    summary = analyze(db_path)
    print(json.dumps(summary, indent=2, sort_keys=True))
    if args.out_json is not None:
        save_summary_json(args.out_json, summary)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
