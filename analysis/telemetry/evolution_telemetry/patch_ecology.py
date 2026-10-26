#!/usr/bin/env python3
from __future__ import annotations

import argparse
import hashlib
import json
import math
import sqlite3
import statistics
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any, Iterable

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json


PATCH_SYSTEMS = ("patch_resources", "patch_impact_resolve")

ACTION_SOURCE_BRAIN = 0
ACTION_SOURCE_FORAGING_REFLEX = 1
ACTION_SOURCE_SCAFFOLD_STEER = 2
ACTION_SOURCE_SCAFFOLD_FORCED_EAT = 3
ACTION_SOURCE_MOTOR_BLEND = 4
ACTION_SOURCE_WATER_SCAFFOLD = 5


def _table_exists(conn: sqlite3.Connection, table: str) -> bool:
    row = conn.execute(
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name=? LIMIT 1",
        (table,),
    ).fetchone()
    return row is not None


def _columns(conn: sqlite3.Connection, table: str) -> set[str]:
    if not _table_exists(conn, table):
        return set()
    return {str(row["name"]) for row in conn.execute(f"PRAGMA table_info({table})")}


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


def _as_int(value: Any, default: int = 0) -> int:
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _entropy(
    weights: Iterable[float], available_count: int | None = None
) -> dict[str, Any]:
    values: list[float] = []
    for weight in weights:
        value = _as_float(weight)
        if value > 0.0:
            values.append(value)
    active = len(values)
    total = sum(values)
    if active == 0 or total <= 0.0:
        return {"entropy": 0.0, "normalized": 0.0, "active_buckets": 0}
    entropy = -sum((v / total) * math.log(v / total) for v in values)
    denom = math.log(max(2, int(available_count or active)))
    return {
        "entropy": entropy,
        "normalized": min(1.0, entropy / denom),
        "active_buckets": active,
    }


def _categorical_entropy(
    counts: Counter[str], available_count: int | None = None
) -> dict[str, Any]:
    return _entropy(counts.values(), available_count or len(counts))


def _dominant_share(counts: Counter[int]) -> dict[str, Any]:
    total = sum(counts.values())
    if total <= 0:
        return {"patch_id": None, "count": 0, "share": 0.0, "total": 0}
    patch_id, count = counts.most_common(1)[0]
    return {
        "patch_id": patch_id,
        "count": count,
        "share": count / total,
        "total": total,
    }


def _bearing_error_norm(a: float, b: float) -> float:
    delta = (_as_float(a) - _as_float(b) + 1.0) % 2.0 - 1.0
    return abs(delta)


def _rate(numerator: int, denominator: int) -> float:
    return float(numerator) / float(denominator) if denominator > 0 else 0.0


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


def _corr(xs: list[float], ys: list[float]) -> float | None:
    pairs = [(x, y) for x, y in zip(xs, ys) if math.isfinite(x) and math.isfinite(y)]
    if len(pairs) < 3:
        return None
    x_vals = [p[0] for p in pairs]
    y_vals = [p[1] for p in pairs]
    x_mean = statistics.fmean(x_vals)
    y_mean = statistics.fmean(y_vals)
    cov = sum((x - x_mean) * (y - y_mean) for x, y in pairs)
    x_var = sum((x - x_mean) ** 2 for x in x_vals)
    y_var = sum((y - y_mean) ** 2 for y in y_vals)
    denom = math.sqrt(x_var * y_var)
    if denom <= 1e-12:
        return None
    return cov / denom


def _load_run(conn: sqlite3.Connection, db_path: Path) -> dict[str, Any]:
    if not _table_exists(conn, "runs"):
        return {"run_id": db_path.parent.name, "profile": "unknown"}
    row = conn.execute(
        "SELECT run_id, telemetry_profile, scenario_json FROM runs LIMIT 1"
    ).fetchone()
    if row is None:
        return {"run_id": db_path.parent.name, "profile": "unknown"}
    scenario = _safe_json(str(row["scenario_json"]))
    scenario_config = scenario.get("scenario", scenario)
    patch_config = scenario_config.get("patch_ecology", {})
    telemetry_config = scenario_config.get("telemetry", {})
    return {
        "run_id": str(row["run_id"]),
        "profile": str(row["telemetry_profile"]),
        "patch_ecology_enabled": bool(patch_config.get("enabled", False)),
        "feeding_event_sample_rate": _as_float(
            telemetry_config.get("feeding_event_sample_rate"), 0.0
        ),
        "brain_trace_sample_rate": _as_float(
            telemetry_config.get("brain_trace_sample_rate"), 0.0
        ),
    }


def _load_patch_snapshots(conn: sqlite3.Connection) -> list[sqlite3.Row]:
    if not _table_exists(conn, "patch_snapshots"):
        return []
    columns = _columns(conn, "patch_snapshots")
    select_parts = [
        ("run_id", "'legacy' AS run_id"),
        ("tick", "tick"),
        ("window_id", "0 AS window_id"),
        ("sim_time", "sim_time"),
        ("patch_id", "patch_id"),
        ("ix", "ix"),
        ("iz", "iz"),
        ("biome_id", "0 AS biome_id"),
        ("water_zone", "0 AS water_zone"),
        ("stage", "stage"),
        ("nutrient_fast", "nutrient_fast"),
        ("nutrient_slow", "nutrient_slow"),
        ("moisture", "moisture"),
        ("grazing_short", "grazing_short"),
        ("grazing_long", "grazing_long"),
        ("traffic", "traffic"),
        ("danger", "danger"),
        ("corpse_nutrients", "corpse_nutrients"),
        ("disturbance", "disturbance"),
        ("total_biomass", "total_biomass"),
        ("plant_count", "0 AS plant_count"),
        ("creature_density", "0.0 AS creature_density"),
        ("recent_visits", "0.0 AS recent_visits"),
        ("recent_food_gain", "recent_food_gain"),
        ("recent_births", "recent_births"),
        ("recent_deaths", "recent_deaths"),
        ("patch_carrying_capacity", "0.0 AS patch_carrying_capacity"),
        ("patch_version", "patch_version"),
    ]
    for i in range(8):
        select_parts.insert(20 + i, (f"biomass_g{i}", f"0.0 AS biomass_g{i}"))
    for i in range(8):
        select_parts.insert(28 + i, (f"seed_bank_g{i}", f"0.0 AS seed_bank_g{i}"))
    select_sql = ", ".join(
        name if name in columns else fallback for name, fallback in select_parts
    )
    return conn.execute(
        f"SELECT {select_sql} FROM patch_snapshots ORDER BY tick, patch_id"
    ).fetchall()


def _snapshot_metrics(rows: list[sqlite3.Row]) -> dict[str, Any]:
    if not rows:
        return {
            "rows": 0,
            "sampled_ticks": 0,
            "active_patch_count": 0,
            "sampled_patch_count": 0,
            "latest_tick": None,
            "latest_sim_time": None,
            "stage_entropy": _entropy([]),
            "stage_counts_latest": {},
            "biomass_entropy": _entropy([]),
            "resource_entropy": _entropy([]),
            "plant_biomass_final": 0.0,
            "plant_biomass_min": 0.0,
            "plant_crash_tick": None,
            "carrying_capacity_latest": 0.0,
            "turnover": {},
            "top_latest_patches": [],
        }

    latest_tick = max(int(row["tick"]) for row in rows)
    latest = [row for row in rows if int(row["tick"]) == latest_tick]
    all_patch_count = len({int(row["patch_id"]) for row in rows})
    active_patch_count = len(
        {
            int(row["patch_id"])
            for row in rows
            if _as_float(row["total_biomass"]) > 0.0
            or _as_float(row["grazing_short"]) > 0.0
            or _as_float(row["corpse_nutrients"]) > 0.0
            or _as_float(row["recent_births"]) > 0.0
            or _as_float(row["recent_deaths"]) > 0.0
        }
    )
    stage_counts = Counter(str(row["stage"]) for row in latest)
    resource_weights = [
        _as_float(row["nutrient_fast"])
        + _as_float(row["nutrient_slow"])
        + _as_float(row["corpse_nutrients"])
        for row in latest
    ]
    guild_totals_latest = [
        sum(_as_float(row[f"biomass_g{i}"]) for row in latest) for i in range(8)
    ]
    biomass_by_tick: dict[int, float] = defaultdict(float)
    capacity_by_tick: dict[int, float] = defaultdict(float)
    for row in rows:
        tick = int(row["tick"])
        biomass_by_tick[tick] += _as_float(row["total_biomass"])
        capacity_by_tick[tick] += _as_float(row["patch_carrying_capacity"])
    plant_biomass_final = biomass_by_tick.get(latest_tick, 0.0)
    plant_biomass_min = min(biomass_by_tick.values()) if biomass_by_tick else 0.0
    carrying_capacity_latest = capacity_by_tick.get(latest_tick, 0.0)
    crash_threshold = (
        0.30 * carrying_capacity_latest if carrying_capacity_latest > 0.0 else 0.0
    )
    plant_crash_tick = None
    if crash_threshold > 0.0:
        for tick in sorted(biomass_by_tick):
            if biomass_by_tick[tick] < crash_threshold:
                plant_crash_tick = tick
                break

    ticks = sorted({int(row["tick"]) for row in rows})
    split = max(1, len(ticks) // 3)
    early_ticks = set(ticks[:split])
    late_ticks = set(ticks[-split:])

    def activity(row: sqlite3.Row) -> float:
        return (
            _as_float(row["total_biomass"]) * 0.01
            + _as_float(row["grazing_short"])
            + _as_float(row["grazing_long"])
            + _as_float(row["corpse_nutrients"])
            + _as_float(row["recent_food_gain"]) * 0.01
            + _as_float(row["recent_births"])
            + _as_float(row["recent_deaths"])
        )

    early_activity: dict[int, float] = defaultdict(float)
    late_activity: dict[int, float] = defaultdict(float)
    first_stage: dict[int, str] = {}
    last_stage: dict[int, str] = {}
    first_version: dict[int, int] = {}
    last_version: dict[int, int] = {}
    for row in rows:
        patch_id = int(row["patch_id"])
        if patch_id not in first_stage:
            first_stage[patch_id] = str(row["stage"])
            first_version[patch_id] = int(row["patch_version"])
        last_stage[patch_id] = str(row["stage"])
        last_version[patch_id] = int(row["patch_version"])
        if int(row["tick"]) in early_ticks:
            early_activity[patch_id] += activity(row)
        if int(row["tick"]) in late_ticks:
            late_activity[patch_id] += activity(row)

    top_n = max(1, min(12, all_patch_count))
    early_top = {
        p
        for p, _ in sorted(
            early_activity.items(), key=lambda item: (-item[1], item[0])
        )[:top_n]
    }
    late_top = {
        p
        for p, _ in sorted(late_activity.items(), key=lambda item: (-item[1], item[0]))[
            :top_n
        ]
    }
    union = early_top | late_top
    turnover = 1.0 - (len(early_top & late_top) / len(union)) if union else 0.0
    stage_changed = sum(
        1
        for patch_id in first_stage
        if first_stage[patch_id] != last_stage.get(patch_id)
    )
    version_delta = [
        max(0, last_version.get(p, 0) - first_version.get(p, 0)) for p in first_version
    ]

    top_latest = sorted(latest, key=lambda row: (-activity(row), int(row["patch_id"])))[
        :12
    ]
    return {
        "rows": len(rows),
        "sampled_ticks": len(ticks),
        "latest_tick": latest_tick,
        "latest_sim_time": max(_as_float(row["sim_time"]) for row in latest),
        "active_patch_count": active_patch_count,
        "sampled_patch_count": all_patch_count,
        "stage_entropy": _categorical_entropy(stage_counts),
        "stage_counts_latest": dict(sorted(stage_counts.items())),
        "biomass_entropy": _entropy(
            [_as_float(row["total_biomass"]) for row in latest], all_patch_count
        ),
        "resource_entropy": _entropy(resource_weights, all_patch_count),
        "plant_guild_biomass_entropy": _entropy(guild_totals_latest, 8),
        "top_plant_guild_biomass_share": max(guild_totals_latest)
        / max(1e-9, sum(guild_totals_latest)),
        "plant_biomass_final": plant_biomass_final,
        "plant_biomass_min": plant_biomass_min,
        "plant_crash_tick": plant_crash_tick,
        "carrying_capacity_latest": carrying_capacity_latest,
        "plant_biomass_final_capacity_fraction": plant_biomass_final
        / max(1e-9, carrying_capacity_latest),
        "turnover": {
            "early_window_ticks": [min(early_ticks), max(early_ticks)]
            if early_ticks
            else [],
            "late_window_ticks": [min(late_ticks), max(late_ticks)]
            if late_ticks
            else [],
            "top_patch_jaccard_turnover": turnover,
            "stage_changed_patch_share": stage_changed / max(1, len(first_stage)),
            "mean_patch_version_delta": statistics.fmean(version_delta)
            if version_delta
            else 0.0,
        },
        "top_latest_patches": [
            {
                "patch_id": int(row["patch_id"]),
                "stage": str(row["stage"]),
                "biomass": _as_float(row["total_biomass"]),
                "grazing": _as_float(row["grazing_short"])
                + _as_float(row["grazing_long"]),
                "corpse_nutrients": _as_float(row["corpse_nutrients"]),
                "recent_food_gain": _as_float(row["recent_food_gain"]),
                "recent_births": _as_float(row["recent_births"]),
                "recent_deaths": _as_float(row["recent_deaths"]),
            }
            for row in top_latest
        ],
    }


def _lag_signals(rows: list[sqlite3.Row]) -> dict[str, Any]:
    by_patch: dict[int, list[sqlite3.Row]] = defaultdict(list)
    for row in rows:
        by_patch[int(row["patch_id"])].append(row)

    grazing: list[float] = []
    biomass_delta_next: list[float] = []
    corpse: list[float] = []
    nutrient_delta_next: list[float] = []
    deaths: list[float] = []
    nutrient_same: list[float] = []
    high_grazing_deltas: list[float] = []
    low_grazing_deltas: list[float] = []

    for patch_rows in by_patch.values():
        ordered = sorted(patch_rows, key=lambda row: int(row["tick"]))
        if len(ordered) < 2:
            continue
        local_grazing = [
            _as_float(r["grazing_short"]) + _as_float(r["grazing_long"])
            for r in ordered[:-1]
        ]
        threshold = _percentile(local_grazing, 75.0)
        for prev, nxt in zip(ordered, ordered[1:]):
            g = _as_float(prev["grazing_short"]) + _as_float(prev["grazing_long"])
            db = _as_float(nxt["total_biomass"]) - _as_float(prev["total_biomass"])
            dn = (_as_float(nxt["nutrient_fast"]) + _as_float(nxt["nutrient_slow"])) - (
                _as_float(prev["nutrient_fast"]) + _as_float(prev["nutrient_slow"])
            )
            grazing.append(g)
            biomass_delta_next.append(db)
            corpse.append(_as_float(prev["corpse_nutrients"]))
            nutrient_delta_next.append(dn)
            deaths.append(_as_float(prev["recent_deaths"]))
            nutrient_same.append(
                _as_float(prev["nutrient_fast"]) + _as_float(prev["nutrient_slow"])
            )
            if g >= threshold and g > 0.0:
                high_grazing_deltas.append(db)
            else:
                low_grazing_deltas.append(db)

    return {
        "grazing_regrowth_lag": {
            "sample_pairs": len(grazing),
            "grazing_to_next_biomass_delta_corr": _corr(grazing, biomass_delta_next),
            "mean_next_biomass_delta_after_high_grazing": statistics.fmean(
                high_grazing_deltas
            )
            if high_grazing_deltas
            else None,
            "mean_next_biomass_delta_other": statistics.fmean(low_grazing_deltas)
            if low_grazing_deltas
            else None,
        },
        "corpse_nutrient_association": {
            "sample_pairs": len(corpse),
            "corpse_to_next_nutrient_delta_corr": _corr(corpse, nutrient_delta_next),
            "recent_deaths_to_same_tick_nutrients_corr": _corr(deaths, nutrient_same),
        },
    }


def _event_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    patch_event_counts: Counter[str] = Counter()
    if _table_exists(conn, "patch_events"):
        for row in conn.execute(
            "SELECT event_type, COUNT(*) AS n FROM patch_events GROUP BY event_type"
        ):
            patch_event_counts[str(row["event_type"])] = int(row["n"])

    telemetry_event_counts: Counter[str] = Counter()
    feeding_patch_counts: Counter[int] = Counter()
    feeding_patch_energy: dict[int, float] = defaultdict(float)
    feeding_resource_energy: dict[int, float] = defaultdict(float)
    feeding_resource_net_energy: dict[int, float] = defaultdict(float)
    mature_resource_counts: Counter[int] = Counter()
    birth_patch_counts: Counter[int] = Counter()
    mature_birth_patch_counts: Counter[int] = Counter()
    founder_counts: Counter[int] = Counter()
    mature_founder_counts: Counter[int] = Counter()
    feeding_with_patch = 0
    birth_with_patch = 0
    birth_ticks_with_patch: list[int] = []
    latest_snapshot_tick = 0
    mature_offspring = 0
    mature_offspring_events = 0
    offspring_investment = 0.0
    total_food_energy = 0.0
    total_food_gain_per_meter: list[float] = []
    total_movement_cost_per_food: list[float] = []
    action_counts: Counter[str] = Counter()
    action_sample_count = 0
    if _table_exists(conn, "events"):
        for row in conn.execute("SELECT tick, type, payload_json FROM events"):
            event_type = str(row["type"])
            telemetry_event_counts[event_type] += 1
            payload = _safe_json(row["payload_json"])
            if event_type == "feeding_event":
                patch_id = _as_int(
                    payload.get("eco_patch_id", payload.get("plant_patch_id")), -1
                )
                if patch_id >= 0:
                    feeding_patch_counts[patch_id] += 1
                    energy = _as_float(payload.get("energy_transferred"))
                    feeding_patch_energy[patch_id] += energy
                    total_food_energy += energy
                    feeding_with_patch += 1
                resource_guild = _as_int(
                    payload.get("resource_guild", payload.get("plant_species_id")), -1
                )
                if resource_guild >= 0:
                    guild = resource_guild % 8
                    feeding_resource_energy[guild] += _as_float(
                        payload.get("energy_transferred")
                    )
                    feeding_resource_net_energy[guild] += (
                        _as_float(payload.get("energy_transferred"))
                        - _as_float(payload.get("toxin_damage"))
                        - _as_float(payload.get("thorn_damage"))
                        - _as_float(payload.get("handling_cost"))
                    )
            elif event_type == "entity_spawn":
                patch_id = _as_int(payload.get("birth_patch_id"), -1)
                if patch_id >= 0:
                    birth_patch_counts[patch_id] += 1
                    birth_with_patch += 1
                    tick_value = (
                        _as_int(row["tick"], -1) if "tick" in row.keys() else -1
                    )
                    if tick_value >= 0:
                        birth_ticks_with_patch.append(tick_value)
                founder = _as_int(payload.get("founder_lineage"), 0)
                if founder > 0:
                    founder_counts[founder] += 1
                offspring_investment += _as_float(
                    payload.get("offspring_investment_energy")
                )
            elif event_type == "offspring_matured":
                mature_offspring_events += 1
                guild = _as_int(
                    payload.get("birth_resource_guild", payload.get("resource_guild")),
                    -1,
                )
                if guild >= 0:
                    mature_resource_counts[guild % 8] += 1
                patch_id = _as_int(payload.get("birth_patch_id"), -1)
                if patch_id >= 0:
                    mature_birth_patch_counts[patch_id] += 1
                founder = _as_int(payload.get("founder_lineage"), 0)
                if founder > 0:
                    mature_founder_counts[founder] += 1
            elif event_type == "brain_output":
                saw_action_key = False
                for action in ("eat", "attack", "rest", "move"):
                    if action in payload:
                        saw_action_key = True
                    if _as_float(payload.get(action)) > 0.5:
                        action_counts[action] += 1
                if saw_action_key:
                    action_sample_count += 1
                if saw_action_key and not any(
                    _as_float(payload.get(action)) > 0.5
                    for action in ("eat", "attack", "rest", "move")
                ):
                    action_counts["other"] += 1

    if _table_exists(conn, "entity_snapshots"):
        latest_tick_row = conn.execute(
            "SELECT MAX(tick) AS tick FROM entity_snapshots WHERE kind='creature'"
        ).fetchone()
        latest_tick = None if latest_tick_row is None else latest_tick_row["tick"]
        if latest_tick is not None:
            latest_snapshot_tick = int(latest_tick)
            for row in conn.execute(
                "SELECT payload_json FROM entity_snapshots WHERE kind='creature' AND tick=?",
                (latest_tick,),
            ):
                payload = _safe_json(row["payload_json"])
                life = payload.get("patch_life_history", {})
                lineage = payload.get("lineage", {})
                if (
                    mature_offspring_events == 0
                    and isinstance(life, dict)
                    and bool(life.get("offspring_survived_to_maturity", False))
                ):
                    mature_offspring += 1
                    patch_id = _as_int(life.get("birth_patch_id"), -1)
                    if patch_id >= 0:
                        mature_birth_patch_counts[patch_id] += 1
                    founder = (
                        _as_int(lineage.get("founder_lineage"), 0)
                        if isinstance(lineage, dict)
                        else 0
                    )
                    if founder > 0:
                        mature_founder_counts[founder] += 1
                patch_window = payload.get("patch_window_metrics", {})
                if isinstance(patch_window, dict):
                    fgm = _as_float(
                        patch_window.get("food_gain_per_meter_300"), math.nan
                    )
                    mcpf = _as_float(
                        patch_window.get("movement_cost_per_food_300"), math.nan
                    )
                    if math.isfinite(fgm):
                        total_food_gain_per_meter.append(fgm)
                    if math.isfinite(mcpf):
                        total_movement_cost_per_food.append(mcpf)

    total_founders = sum(founder_counts.values())
    founder_weights = list(founder_counts.values())
    mature_founder_weights = list(mature_founder_counts.values())
    # The lifecycle credit age is scenario-configurable; 1800 ticks is the
    # default 30s maturity eligibility window at 60 Hz and avoids penalizing
    # births near the end of a long run that cannot yet mature.
    maturity_window_ticks = 1800
    eligible_births = sum(
        1
        for tick in birth_ticks_with_patch
        if tick <= latest_snapshot_tick - maturity_window_ticks
    )
    maturity_denominator = max(1, eligible_births)
    if mature_offspring_events > 0:
        mature_offspring = mature_offspring_events
    return {
        "patch_event_counts_by_kind": dict(sorted(patch_event_counts.items())),
        "telemetry_event_counts_by_type": dict(sorted(telemetry_event_counts.items())),
        "feeding_events_with_patch": feeding_with_patch,
        "birth_events_with_patch": birth_with_patch,
        "eligible_birth_events_for_maturity": eligible_births,
        "mature_offspring": mature_offspring,
        "offspring_maturity_rate": mature_offspring / maturity_denominator,
        "offspring_investment_energy": offspring_investment,
        "mature_offspring_per_parent_energy_spent": mature_offspring
        / max(1.0, offspring_investment),
        "total_food_energy": total_food_energy,
        "births_per_biomass_lost": 0.0,
        "mature_offspring_per_biomass_lost": 0.0,
        "food_gain_per_meter": statistics.fmean(total_food_gain_per_meter)
        if total_food_gain_per_meter
        else 0.0,
        "movement_cost_per_food": statistics.fmean(total_movement_cost_per_food)
        if total_movement_cost_per_food
        else 0.0,
        "action_policy_entropy": _entropy(
            action_counts.values(), max(1, len(action_counts))
        ),
        "action_policy_samples": action_sample_count,
        "dominant_action": action_counts.most_common(1)[0][0]
        if action_counts
        else None,
        "dominant_action_fraction": (
            action_counts.most_common(1)[0][1] / max(1, sum(action_counts.values()))
            if action_counts
            else 0.0
        ),
        "patch_use_entropy": _entropy(
            feeding_patch_energy.values(), len(feeding_patch_energy)
        ),
        "resource_use_entropy": _entropy(feeding_resource_energy.values(), 8),
        "net_energy_by_resource_guild": {
            str(k): v for k, v in sorted(feeding_resource_net_energy.items())
        },
        "mature_offspring_by_resource_guild": {
            str(k): v for k, v in sorted(mature_resource_counts.items())
        },
        "effective_founder_count": math.exp(_entropy(founder_weights)["entropy"])
        if founder_weights
        else 0.0,
        "effective_mature_founder_count": math.exp(
            _entropy(mature_founder_weights)["entropy"]
        )
        if mature_founder_weights
        else 0.0,
        "top_founder_share": max(founder_weights) / total_founders
        if total_founders > 0
        else 0.0,
        "top_mature_founder_share": (
            max(mature_founder_weights) / sum(mature_founder_weights)
            if mature_founder_weights
            else 0.0
        ),
        "dominant_feeding_patch": _dominant_share(feeding_patch_counts),
        "dominant_birth_patch": _dominant_share(birth_patch_counts),
        "dominant_mature_birth_patch": _dominant_share(mature_birth_patch_counts),
        "top_feeding_patches": [
            {"patch_id": patch_id, "count": count}
            for patch_id, count in feeding_patch_counts.most_common(12)
        ],
        "top_birth_patches": [
            {"patch_id": patch_id, "count": count}
            for patch_id, count in birth_patch_counts.most_common(12)
        ],
        "top_mature_birth_patches": [
            {"patch_id": patch_id, "count": count}
            for patch_id, count in mature_birth_patch_counts.most_common(12)
        ],
    }


def _behavior_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    metrics: dict[str, Any] = {
        "brain_output_samples": 0,
        "patch_gradient_samples": 0,
        "patch_gradient_alignment_rate": 0.0,
        "patch_gradient_anti_alignment_rate": 0.0,
        "patch_gradient_mean_bearing_error": None,
        "patch_gradient_early_samples": 0,
        "patch_gradient_early_alignment_rate": 0.0,
        "patch_gradient_early_anti_alignment_rate": 0.0,
        "patch_gradient_early_mean_bearing_error": None,
        "food_payoff_samples": 0,
        "food_payoff_alignment_rate": 0.0,
        "food_payoff_anti_alignment_rate": 0.0,
        "hunger_low_samples": 0,
        "hunger_high_samples": 0,
        # Final eat is the action after helper/reflex/scaffold paths. It is useful for
        # conversion accounting but all-sample final eat is confounded by food opportunity:
        # well-fed creatures are often near food and may opportunistically eat.
        "eat_rate_low_hunger": 0.0,
        "eat_rate_high_hunger": 0.0,
        "hunger_eat_modulation": 0.0,
        # Raw eat is the direct brain output before helper/reflex/scaffold paths. This is
        # the cleanest telemetry contract for whether hunger became a meaningful brain
        # control signal.
        "raw_eat_rate_low_hunger": 0.0,
        "raw_eat_rate_high_hunger": 0.0,
        "raw_hunger_eat_modulation": 0.0,
        # Final eat evaluated only when food is available separates motivation from
        # opportunity. The threshold is intentionally reported so downstream dashboards know
        # which availability slice was used.
        "food_available_threshold": 0.5,
        "food_available_hunger_low_samples": 0,
        "food_available_hunger_high_samples": 0,
        "food_available_eat_rate_low_hunger": 0.0,
        "food_available_eat_rate_high_hunger": 0.0,
        "food_available_final_hunger_eat_modulation": 0.0,
        "food_available_raw_eat_rate_low_hunger": 0.0,
        "food_available_raw_eat_rate_high_hunger": 0.0,
        "food_available_raw_hunger_eat_modulation": 0.0,
        "final_eat_samples": 0,
        "raw_eat_samples": 0,
        "brain_attributed_eat_samples": 0,
        "nonbrain_attributed_eat_samples": 0,
        "successful_feed_samples": 0,
        "brain_attributed_successful_feed_samples": 0,
        "nonbrain_attributed_successful_feed_samples": 0,
        "brain_attributed_feed_fraction": 0.0,
        "brain_attributed_eat_fraction": 0.0,
        "movement_command_samples": 0,
        "brain_attributed_move_samples": 0,
        "nonbrain_attributed_move_samples": 0,
        "brain_attributed_move_fraction": 0.0,
        "helper_only_eat_samples": 0,
        "foraging_forced_eat_samples": 0,
        "helper_only_eat_share": 0.0,
        "eat_intent_samples": 0,
        "eat_to_feed_within_10_ticks": 0,
        "eat_to_feed_conversion_10": 0.0,
        "offspring_births": 0,
        "offspring_first_feeds": 0,
        "offspring_brain_attributed_first_feeds": 0,
        "offspring_death_before_first_feed": 0,
        "offspring_first_feed_event_samples": 0,
        "offspring_first_feed_rate": 0.0,
        "offspring_brain_attributed_first_feed_rate": 0.0,
        "offspring_death_before_first_feed_rate": 0.0,
        "mature_offspring": 0,
        "predation_deaths": 0,
        "carnivore_feeds": 0,
        "mature_offspring_under_predation": 0,
    }
    if not _table_exists(conn, "events"):
        return metrics

    feed_ticks_by_entity: dict[int, list[int]] = defaultdict(list)
    eat_intent_ticks_by_entity: dict[int, list[int]] = defaultdict(list)
    offspring_birth_ticks: dict[int, int] = {}
    offspring_first_feed_entities: set[int] = set()
    offspring_brain_first_feed_entities: set[int] = set()
    offspring_death_before_feed_entities: set[int] = set()
    gradient_errors: list[float] = []
    patch_gradient_aligned = 0
    patch_gradient_anti = 0
    early_gradient_errors: list[float] = []
    early_patch_gradient_aligned = 0
    early_patch_gradient_anti = 0
    food_payoff_aligned = 0
    food_payoff_anti = 0
    low_eat = 0
    high_eat = 0
    low_raw_eat = 0
    high_raw_eat = 0
    food_available_low_eat = 0
    food_available_high_eat = 0
    food_available_low_raw_eat = 0
    food_available_high_raw_eat = 0

    for row in conn.execute(
        "SELECT tick, entity_id, type, payload_json FROM events ORDER BY tick"
    ):
        tick = _as_int(row["tick"], 0)
        entity_id = _as_int(row["entity_id"], 0)
        event_type = str(row["type"])
        payload = _safe_json(row["payload_json"])

        if event_type == "feeding_event":
            actor_id = _as_int(payload.get("actor_id"), entity_id)
            if actor_id > 0:
                feed_ticks_by_entity[actor_id].append(tick)
            if _as_float(payload.get("energy_transferred"), 0.0) > 0.0:
                metrics["successful_feed_samples"] += 1
                eat_source = _as_int(
                    payload.get("eat_source", ACTION_SOURCE_BRAIN),
                    ACTION_SOURCE_BRAIN,
                )
                if eat_source == ACTION_SOURCE_BRAIN:
                    metrics["brain_attributed_successful_feed_samples"] += 1
                else:
                    metrics["nonbrain_attributed_successful_feed_samples"] += 1
            if bool(payload.get("is_carnivore", False)):
                metrics["carnivore_feeds"] += 1
        elif event_type == "entity_spawn":
            generation = _as_int(payload.get("generation"), 0)
            child_id = _as_int(payload.get("entity_id"), entity_id)
            if generation > 0 and child_id > 0:
                offspring_birth_ticks[child_id] = tick
        elif event_type == "offspring_first_feed":
            child_id = _as_int(payload.get("entity_id"), entity_id)
            if child_id > 0:
                metrics["offspring_first_feed_event_samples"] += 1
                if bool(payload.get("death_before_feed", False)):
                    offspring_death_before_feed_entities.add(child_id)
                else:
                    offspring_first_feed_entities.add(child_id)
                    if _as_int(payload.get("eat_source"), ACTION_SOURCE_BRAIN) == ACTION_SOURCE_BRAIN:
                        offspring_brain_first_feed_entities.add(child_id)
        elif event_type == "offspring_matured":
            metrics["mature_offspring"] += 1
        elif event_type == "entity_death":
            if str(payload.get("cause", "")).lower() == "predation":
                metrics["predation_deaths"] += 1
        elif event_type == "brain_output":
            metrics["brain_output_samples"] += 1
            final_eat = bool(payload.get("final_eat", payload.get("eat", False)))
            raw_eat = bool(payload.get("raw_eat", False))
            forced_eat = bool(payload.get("foraging_forced_eat", False))
            eat_source = _as_int(
                payload.get(
                    "eat_source",
                    ACTION_SOURCE_SCAFFOLD_FORCED_EAT
                    if forced_eat
                    else ACTION_SOURCE_BRAIN
                    if raw_eat or not final_eat
                    else ACTION_SOURCE_FORAGING_REFLEX,
                ),
                ACTION_SOURCE_BRAIN,
            )
            move_source = _as_int(
                payload.get("move_source", ACTION_SOURCE_BRAIN),
                ACTION_SOURCE_BRAIN,
            )
            final_impulse_x = _as_float(
                payload.get("final_impulse_x", payload.get("impulse_x")), 0.0
            )
            final_impulse_z = _as_float(
                payload.get("final_impulse_z", payload.get("impulse_z")), 0.0
            )
            desired_speed = _as_float(payload.get("desired_speed"), 0.0)
            has_move_command = (
                abs(final_impulse_x) > 1e-6
                or abs(final_impulse_z) > 1e-6
                or desired_speed > 1e-6
            )
            helper_only_eat = final_eat and eat_source in {
                ACTION_SOURCE_FORAGING_REFLEX,
                ACTION_SOURCE_SCAFFOLD_FORCED_EAT,
            }
            reachable_food_confidence = _as_float(
                payload.get("reachable_food_confidence"), 0.0
            )
            food_available = (
                reachable_food_confidence >= metrics["food_available_threshold"]
            )
            metrics["final_eat_samples"] += int(final_eat)
            metrics["raw_eat_samples"] += int(raw_eat)
            if final_eat:
                metrics["brain_attributed_eat_samples"] += int(
                    eat_source == ACTION_SOURCE_BRAIN
                )
                metrics["nonbrain_attributed_eat_samples"] += int(
                    eat_source != ACTION_SOURCE_BRAIN
                )
            if has_move_command:
                metrics["movement_command_samples"] += 1
                metrics["brain_attributed_move_samples"] += int(
                    move_source == ACTION_SOURCE_BRAIN
                )
                metrics["nonbrain_attributed_move_samples"] += int(
                    move_source != ACTION_SOURCE_BRAIN
                )
            metrics["helper_only_eat_samples"] += int(helper_only_eat)
            metrics["foraging_forced_eat_samples"] += int(forced_eat)
            hunger = _as_float(payload.get("hunger"), math.nan)
            if math.isfinite(hunger):
                if hunger <= 0.30:
                    metrics["hunger_low_samples"] += 1
                    low_eat += int(final_eat)
                    low_raw_eat += int(raw_eat)
                    if food_available:
                        metrics["food_available_hunger_low_samples"] += 1
                        food_available_low_eat += int(final_eat)
                        food_available_low_raw_eat += int(raw_eat)
                elif hunger >= 0.70:
                    metrics["hunger_high_samples"] += 1
                    high_eat += int(final_eat)
                    high_raw_eat += int(raw_eat)
                    if food_available:
                        metrics["food_available_hunger_high_samples"] += 1
                        food_available_high_eat += int(final_eat)
                        food_available_high_raw_eat += int(raw_eat)
            if final_eat and entity_id > 0:
                eat_intent_ticks_by_entity[entity_id].append(tick)

            gradient_strength = _as_float(payload.get("patch_food_gradient_strength"))
            if gradient_strength > 0.05:
                metrics["patch_gradient_samples"] += 1
                early_sample = tick <= 300
                if early_sample:
                    metrics["patch_gradient_early_samples"] += 1
                if "patch_food_gradient_bearing_error" in payload:
                    error = _as_float(
                        payload.get("patch_food_gradient_bearing_error"), math.nan
                    )
                else:
                    error = _bearing_error_norm(
                        _as_float(payload.get("movement_bearing_rel")),
                        _as_float(payload.get("patch_food_gradient_bearing_rel")),
                    )
                if math.isfinite(error):
                    gradient_errors.append(error)
                    if early_sample:
                        early_gradient_errors.append(error)
                aligned = bool(payload.get("patch_food_gradient_aligned", False))
                anti = bool(payload.get("patch_food_gradient_anti_aligned", False))
                patch_gradient_aligned += int(aligned)
                patch_gradient_anti += int(anti)
                if early_sample:
                    early_patch_gradient_aligned += int(aligned)
                    early_patch_gradient_anti += int(anti)

            if _as_float(payload.get("positive_food_confidence")) > 0.05:
                metrics["food_payoff_samples"] += 1
                food_payoff_aligned += int(
                    bool(payload.get("food_payoff_aligned", False))
                )
                food_payoff_anti += int(
                    bool(payload.get("food_payoff_anti_aligned", False))
                )

    for ticks in feed_ticks_by_entity.values():
        ticks.sort()

    eat_samples = 0
    eat_success = 0
    for entity_id, eat_ticks in eat_intent_ticks_by_entity.items():
        feeds = feed_ticks_by_entity.get(entity_id, [])
        feed_cursor = 0
        for eat_tick in eat_ticks:
            eat_samples += 1
            while feed_cursor < len(feeds) and feeds[feed_cursor] < eat_tick:
                feed_cursor += 1
            if feed_cursor < len(feeds) and feeds[feed_cursor] - eat_tick <= 10:
                eat_success += 1

    offspring_first_feeds = len(offspring_first_feed_entities)
    offspring_brain_first_feeds = len(offspring_brain_first_feed_entities)
    if metrics["offspring_first_feed_event_samples"] == 0:
        for entity_id, birth_tick in offspring_birth_ticks.items():
            if any(
                feed_tick > birth_tick
                for feed_tick in feed_ticks_by_entity.get(entity_id, [])
            ):
                offspring_first_feeds += 1

    metrics["patch_gradient_alignment_rate"] = _rate(
        patch_gradient_aligned, metrics["patch_gradient_samples"]
    )
    metrics["patch_gradient_anti_alignment_rate"] = _rate(
        patch_gradient_anti, metrics["patch_gradient_samples"]
    )
    metrics["patch_gradient_mean_bearing_error"] = (
        statistics.fmean(gradient_errors) if gradient_errors else None
    )
    metrics["patch_gradient_early_alignment_rate"] = _rate(
        early_patch_gradient_aligned,
        metrics["patch_gradient_early_samples"],
    )
    metrics["patch_gradient_early_anti_alignment_rate"] = _rate(
        early_patch_gradient_anti,
        metrics["patch_gradient_early_samples"],
    )
    metrics["patch_gradient_early_mean_bearing_error"] = (
        statistics.fmean(early_gradient_errors) if early_gradient_errors else None
    )
    metrics["food_payoff_alignment_rate"] = _rate(
        food_payoff_aligned, metrics["food_payoff_samples"]
    )
    metrics["food_payoff_anti_alignment_rate"] = _rate(
        food_payoff_anti, metrics["food_payoff_samples"]
    )
    metrics["eat_rate_low_hunger"] = _rate(low_eat, metrics["hunger_low_samples"])
    metrics["eat_rate_high_hunger"] = _rate(high_eat, metrics["hunger_high_samples"])
    metrics["hunger_eat_modulation"] = (
        metrics["eat_rate_high_hunger"] - metrics["eat_rate_low_hunger"]
    )
    metrics["raw_eat_rate_low_hunger"] = _rate(
        low_raw_eat, metrics["hunger_low_samples"]
    )
    metrics["raw_eat_rate_high_hunger"] = _rate(
        high_raw_eat, metrics["hunger_high_samples"]
    )
    metrics["raw_hunger_eat_modulation"] = (
        metrics["raw_eat_rate_high_hunger"] - metrics["raw_eat_rate_low_hunger"]
    )
    metrics["food_available_eat_rate_low_hunger"] = _rate(
        food_available_low_eat,
        metrics["food_available_hunger_low_samples"],
    )
    metrics["food_available_eat_rate_high_hunger"] = _rate(
        food_available_high_eat,
        metrics["food_available_hunger_high_samples"],
    )
    metrics["food_available_final_hunger_eat_modulation"] = (
        metrics["food_available_eat_rate_high_hunger"]
        - metrics["food_available_eat_rate_low_hunger"]
    )
    metrics["food_available_raw_eat_rate_low_hunger"] = _rate(
        food_available_low_raw_eat,
        metrics["food_available_hunger_low_samples"],
    )
    metrics["food_available_raw_eat_rate_high_hunger"] = _rate(
        food_available_high_raw_eat,
        metrics["food_available_hunger_high_samples"],
    )
    metrics["food_available_raw_hunger_eat_modulation"] = (
        metrics["food_available_raw_eat_rate_high_hunger"]
        - metrics["food_available_raw_eat_rate_low_hunger"]
    )
    metrics["helper_only_eat_share"] = _rate(
        metrics["helper_only_eat_samples"], metrics["final_eat_samples"]
    )
    metrics["brain_attributed_eat_fraction"] = _rate(
        metrics["brain_attributed_eat_samples"], metrics["final_eat_samples"]
    )
    metrics["brain_attributed_feed_fraction"] = _rate(
        metrics["brain_attributed_successful_feed_samples"],
        metrics["successful_feed_samples"],
    )
    metrics["brain_attributed_move_fraction"] = _rate(
        metrics["brain_attributed_move_samples"], metrics["movement_command_samples"]
    )
    metrics["eat_intent_samples"] = eat_samples
    metrics["eat_to_feed_within_10_ticks"] = eat_success
    metrics["eat_to_feed_conversion_10"] = _rate(eat_success, eat_samples)
    metrics["offspring_births"] = len(offspring_birth_ticks)
    metrics["offspring_first_feeds"] = offspring_first_feeds
    metrics["offspring_brain_attributed_first_feeds"] = offspring_brain_first_feeds
    metrics["offspring_death_before_first_feed"] = len(offspring_death_before_feed_entities)
    metrics["offspring_first_feed_rate"] = _rate(
        offspring_first_feeds, len(offspring_birth_ticks)
    )
    metrics["offspring_brain_attributed_first_feed_rate"] = _rate(
        offspring_brain_first_feeds, len(offspring_birth_ticks)
    )
    metrics["offspring_death_before_first_feed_rate"] = _rate(
        len(offspring_death_before_feed_entities), len(offspring_birth_ticks)
    )
    if metrics["predation_deaths"] > 0 or metrics["carnivore_feeds"] > 0:
        metrics["mature_offspring_under_predation"] = metrics["mature_offspring"]
    return metrics


def _trait_resource_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    metrics: dict[str, Any] = {
        "rows": 0,
        "diet_trait_to_birth_patch_food_corr": None,
        "patch_memory_to_birth_patch_food_corr": None,
        "mean_generation": 0.0,
        "generation_entropy": _entropy([]),
        "lineages_with_mature_descendants": 0,
    }
    if not _table_exists(conn, "entity_snapshots"):
        return metrics
    latest = conn.execute(
        "SELECT MAX(tick) AS tick FROM entity_snapshots WHERE kind='creature'"
    ).fetchone()
    if latest is None or latest["tick"] is None:
        return metrics
    diet_like: list[float] = []
    patch_memory_like: list[float] = []
    birth_food: list[float] = []
    generations: Counter[int] = Counter()
    mature_lineages: set[int] = set()
    for row in conn.execute(
        "SELECT payload_json FROM entity_snapshots WHERE kind='creature' AND tick=?",
        (int(latest["tick"]),),
    ):
        payload = _safe_json(row["payload_json"])
        metrics["rows"] += 1
        life = payload.get("patch_life_history", {})
        lineage = payload.get("lineage", {})
        traits = payload.get("ecology_traits", payload.get("traits", {}))
        patch_strategy = payload.get("patch_strategy_traits", {})
        if isinstance(lineage, dict):
            gen = _as_int(lineage.get("generation"), 0)
            generations[gen] += 1
        if isinstance(life, dict):
            food = _as_float(life.get("birth_patch_food_density"), math.nan)
            if math.isfinite(food):
                if isinstance(traits, dict):
                    diet_like.append(
                        _as_float(traits.get("gut_efficiency"))
                        + _as_float(traits.get("detox_capacity"))
                        + _as_float(traits.get("bite_force"))
                    )
                    birth_food.append(food)
                if isinstance(patch_strategy, dict):
                    patch_memory_like.append(
                        _as_float(patch_strategy.get("grazing_memory_avoidance"))
                        + _as_float(patch_strategy.get("corpse_nutrient_attraction"))
                        + _as_float(patch_strategy.get("memory_gradient_following"))
                    )
                if bool(
                    life.get("offspring_survived_to_maturity", False)
                ) and isinstance(lineage, dict):
                    lid = _as_int(
                        lineage.get("lineage_id", lineage.get("founder_lineage")), 0
                    )
                    if lid > 0:
                        mature_lineages.add(lid)
    metrics["diet_trait_to_birth_patch_food_corr"] = _corr(diet_like, birth_food)
    metrics["patch_memory_to_birth_patch_food_corr"] = _corr(
        patch_memory_like, birth_food[: len(patch_memory_like)]
    )
    metrics["mean_generation"] = sum(
        gen * count for gen, count in generations.items()
    ) / max(1, sum(generations.values()))
    metrics["generation_entropy"] = _entropy(
        generations.values(), max(1, len(generations))
    )
    metrics["lineages_with_mature_descendants"] = len(mature_lineages)
    return metrics


def _memory_saturation_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    out = {"rows": 0, "max_active_cell_fraction": 0.0, "max_p95_over_mean": 0.0}
    if not _table_exists(conn, "memory_grid_summaries"):
        return out
    columns = _columns(conn, "memory_grid_summaries")
    if "active_cell_fraction" not in columns:
        return out
    p95_col = "p95_over_mean" if "p95_over_mean" in columns else None
    expr = f"MAX({p95_col}) AS max_p95" if p95_col else "0.0 AS max_p95"
    row = conn.execute(
        f"SELECT COUNT(*) AS rows, MAX(active_cell_fraction) AS max_active, {expr} FROM memory_grid_summaries"
    ).fetchone()
    if row is not None:
        out["rows"] = int(row["rows"] or 0)
        out["max_active_cell_fraction"] = _as_float(row["max_active"])
        out["max_p95_over_mean"] = _as_float(row["max_p95"])
    return out


def _timing_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    if not _table_exists(conn, "system_timings"):
        return {
            name: {"samples": 0, "p95_ms": 0.0, "mean_ms": 0.0, "max_ms": 0.0}
            for name in PATCH_SYSTEMS
        }

    timings: dict[str, list[float]] = {name: [] for name in PATCH_SYSTEMS}
    placeholders = ",".join("?" for _ in PATCH_SYSTEMS)
    for row in conn.execute(
        f"SELECT system_name, duration_ms FROM system_timings WHERE system_name IN ({placeholders})",
        PATCH_SYSTEMS,
    ):
        timings[str(row["system_name"])].append(_as_float(row["duration_ms"]))

    return {
        name: {
            "samples": len(values),
            "p95_ms": _percentile(values, 95.0),
            "mean_ms": statistics.fmean(values) if values else 0.0,
            "max_ms": max(values) if values else 0.0,
        }
        for name, values in timings.items()
    }


def _life_support_metrics(conn: sqlite3.Connection) -> dict[str, Any]:
    metrics: dict[str, Any] = {
        "tick_rows": 0,
        "final_tick": 0,
        "final_creatures": 0,
        "final_plants": 0,
        "min_plants": 0,
        "max_plants": 0,
        "zero_plant_ticks": 0,
        "zero_plant_tick_share": 0.0,
        "first_zero_plant_tick": None,
        "last_nonzero_plant_tick": None,
        "last_feeding_event_tick": None,
        "births_after_last_feeding_event": 0,
        "overpopulation_cull_events": 0,
        "overpopulation_culled_total": 0,
    }
    if not _table_exists(conn, "ticks"):
        return metrics

    row = conn.execute(
        """
        SELECT COUNT(*) AS rows,
               MAX(tick) AS final_tick,
               MIN(plant_count) AS min_plants,
               MAX(plant_count) AS max_plants,
               SUM(CASE WHEN plant_count = 0 THEN 1 ELSE 0 END) AS zero_plant_ticks
        FROM ticks
        """
    ).fetchone()
    if row is None or int(row["rows"] or 0) == 0:
        return metrics

    tick_rows = int(row["rows"])
    final_tick = int(row["final_tick"])
    metrics.update(
        {
            "tick_rows": tick_rows,
            "final_tick": final_tick,
            "min_plants": int(row["min_plants"] or 0),
            "max_plants": int(row["max_plants"] or 0),
            "zero_plant_ticks": int(row["zero_plant_ticks"] or 0),
            "zero_plant_tick_share": int(row["zero_plant_ticks"] or 0)
            / max(1, tick_rows),
        }
    )

    final = conn.execute(
        "SELECT creature_count, plant_count FROM ticks WHERE tick=?",
        (final_tick,),
    ).fetchone()
    if final is not None:
        metrics["final_creatures"] = int(final["creature_count"])
        metrics["final_plants"] = int(final["plant_count"])

    first_zero = conn.execute(
        "SELECT MIN(tick) AS tick FROM ticks WHERE plant_count = 0"
    ).fetchone()
    last_nonzero = conn.execute(
        "SELECT MAX(tick) AS tick FROM ticks WHERE plant_count > 0"
    ).fetchone()
    metrics["first_zero_plant_tick"] = (
        None if first_zero is None else first_zero["tick"]
    )
    metrics["last_nonzero_plant_tick"] = (
        None if last_nonzero is None else last_nonzero["tick"]
    )

    if _table_exists(conn, "events"):
        last_feed = conn.execute(
            "SELECT MAX(tick) AS tick FROM events WHERE type='feeding_event'"
        ).fetchone()
        last_feed_tick = None if last_feed is None else last_feed["tick"]
        metrics["last_feeding_event_tick"] = last_feed_tick
        if last_feed_tick is not None:
            births = conn.execute(
                "SELECT COUNT(*) AS n FROM events WHERE type='entity_spawn' AND tick > ?",
                (int(last_feed_tick),),
            ).fetchone()
            metrics["births_after_last_feeding_event"] = (
                0 if births is None else int(births["n"])
            )

        culls = conn.execute(
            """
            SELECT COUNT(*) AS n,
                   SUM(CAST(json_extract(payload_json, '$.culled') AS INTEGER)) AS culled
            FROM events
            WHERE type='overpopulation_cull'
            """
        ).fetchone()
        if culls is not None:
            metrics["overpopulation_cull_events"] = int(culls["n"] or 0)
            metrics["overpopulation_culled_total"] = int(culls["culled"] or 0)

    return metrics


def _degeneracy_alarms(
    run: dict[str, Any],
    snapshot: dict[str, Any],
    events: dict[str, Any],
    behavior: dict[str, Any],
    timings: dict[str, Any],
    life: dict[str, Any],
    memory: dict[str, Any],
) -> list[dict[str, str]]:
    alarms: list[dict[str, str]] = []
    profile = str(run.get("profile", "")).lower()
    behavior_capture_complete = profile == "forensic" or (
        _as_float(run.get("feeding_event_sample_rate")) >= 0.95
        and _as_float(run.get("brain_trace_sample_rate")) >= 0.95
    )
    if snapshot["rows"] == 0:
        alarms.append(
            {
                "code": "no_patch_snapshots",
                "severity": "critical",
                "message": "patch_snapshots has no rows",
            }
        )
    if (
        events.get("action_policy_samples", 0) >= 50
        and events.get("dominant_action_fraction", 0.0) > 0.85
        and events.get("action_policy_entropy", {}).get("normalized", 1.0) < 0.25
    ):
        alarms.append(
            {
                "code": "one_action_policy_collapse",
                "severity": "critical",
                "message": "brain/action samples are dominated by one action",
            }
        )
    if snapshot["active_patch_count"] <= 1:
        alarms.append(
            {
                "code": "single_active_patch",
                "severity": "warning",
                "message": "one or fewer active patches observed",
            }
        )
    if (
        snapshot["stage_entropy"]["normalized"] < 0.15
        and snapshot["sampled_patch_count"] > 2
    ):
        alarms.append(
            {
                "code": "low_stage_entropy",
                "severity": "warning",
                "message": "latest sampled patches occupy very few stages",
            }
        )
    if (
        snapshot["biomass_entropy"]["normalized"] < 0.25
        and snapshot["sampled_patch_count"] > 2
    ):
        alarms.append(
            {
                "code": "low_biomass_entropy",
                "severity": "warning",
                "message": "latest biomass is concentrated in very few patches",
            }
        )
    if (
        events["dominant_feeding_patch"]["share"] > 0.80
        and events["dominant_feeding_patch"]["total"] >= 20
    ):
        alarms.append(
            {
                "code": "feeding_patch_monopoly",
                "severity": "critical",
                "message": "feeding events are dominated by one patch",
            }
        )
    if (
        events["dominant_feeding_patch"]["share"] > 0.60
        and events["dominant_feeding_patch"]["total"] >= 20
        and events["patch_use_entropy"]["normalized"] < 0.35
    ):
        alarms.append(
            {
                "code": "camping_one_resource",
                "severity": "critical",
                "message": "top feeding patch share and low patch entropy indicate patch camping",
            }
        )
    if (
        events["dominant_birth_patch"]["share"] > 0.80
        and events["dominant_birth_patch"]["total"] >= 10
    ):
        alarms.append(
            {
                "code": "birth_patch_monopoly",
                "severity": "critical",
                "message": "birth events are dominated by one patch",
            }
        )
    if (
        events["dominant_birth_patch"]["share"] > 0.35
        and events["dominant_birth_patch"]["total"] >= 10
        and events["patch_use_entropy"]["normalized"] < 0.35
    ):
        alarms.append(
            {
                "code": "top_birth_patch_camping",
                "severity": "critical",
                "message": "birth sites are concentrated in one patch while patch-use entropy is low",
            }
        )
    if events["top_mature_founder_share"] > 0.70 and events["mature_offspring"] >= 10:
        alarms.append(
            {
                "code": "founder_monoculture",
                "severity": "critical",
                "message": "mature offspring are dominated by one founder",
            }
        )
    if (
        snapshot.get("top_plant_guild_biomass_share", 0.0) > 0.85
        and events["resource_use_entropy"]["normalized"] < 0.20
    ):
        alarms.append(
            {
                "code": "runaway_plant_monoculture",
                "severity": "critical",
                "message": "one plant guild dominates biomass while resource-use entropy is low",
            }
        )
    if (
        events["patch_use_entropy"]["normalized"] < 0.25
        and events["feeding_events_with_patch"] >= 20
    ):
        alarms.append(
            {
                "code": "low_patch_use_entropy",
                "severity": "warning",
                "message": "feeding energy is concentrated in very few patches",
            }
        )
    if (
        events["resource_use_entropy"]["normalized"] < 0.20
        and events["feeding_events_with_patch"] >= 20
    ):
        alarms.append(
            {
                "code": "low_resource_use_entropy",
                "severity": "warning",
                "message": "feeding energy is concentrated in very few resource guilds",
            }
        )
    if not events["patch_event_counts_by_kind"]:
        alarms.append(
            {
                "code": "no_patch_events",
                "severity": "warning",
                "message": "patch_events has no impact rows",
            }
        )
    total_patch_events = sum(events["patch_event_counts_by_kind"].values())
    grazing_corr = snapshot.get("grazing_to_next_biomass_delta_corr")
    if total_patch_events > 100 and events["patch_use_entropy"]["normalized"] < 0.20:
        alarms.append(
            {
                "code": "event_count_fallacy",
                "severity": "critical",
                "message": "many patch events occurred but patch-use signal remains collapsed",
            }
        )
    if (
        life.get("final_tick", 0) >= 3600
        and events["birth_events_with_patch"] >= 10
        and events["offspring_maturity_rate"] < 0.20
    ):
        alarms.append(
            {
                "code": "reproduction_without_mature_offspring",
                "severity": "critical",
                "message": "births occurred but offspring maturity rate is below 20%",
            }
        )
    if life.get("final_tick", 0) >= 3600 and (
        (
            snapshot.get("plant_biomass_final_capacity_fraction", 1.0) < 0.30
            and snapshot.get("carrying_capacity_latest", 0.0) > 0.0
        )
        or life.get("final_plants", 1) < max(20, 0.25 * life.get("max_plants", 0))
    ):
        alarms.append(
            {
                "code": "plant_crash_exploit",
                "severity": "critical",
                "message": "final sampled patch biomass is below 30% of carrying capacity",
            }
        )
    if (
        events.get("movement_cost_per_food", 0.0) > 10.0
        and events.get("mature_offspring", 0) == 0
        and events.get("eligible_birth_events_for_maturity", 0) >= 5
        and events.get("feeding_events_with_patch", 0) >= 20
    ):
        alarms.append(
            {
                "code": "movement_without_payoff",
                "severity": "critical",
                "message": "movement cost per food is high without mature offspring",
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("brain_output_samples", 0) >= 50
        and behavior.get("patch_gradient_samples", 0) < 20
    ):
        alarms.append(
            {
                "code": "patch_gradient_signal_missing",
                "severity": "critical",
                "message": "brain outputs do not contain enough patch food-gradient samples",
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("patch_gradient_samples", 0) >= 50
        and behavior.get("patch_gradient_alignment_rate", 0.0)
        <= behavior.get("patch_gradient_anti_alignment_rate", 0.0)
    ):
        early_aligned = behavior.get(
            "patch_gradient_early_samples", 0
        ) >= 50 and behavior.get(
            "patch_gradient_early_alignment_rate", 0.0
        ) > behavior.get("patch_gradient_early_anti_alignment_rate", 0.0)
        alarms.append(
            {
                "code": "patch_gradient_movement_unaligned",
                "severity": "warning" if early_aligned else "critical",
                "message": (
                    "early movement aligns with the patch food-gradient, but whole-run alignment later drifts"
                    if early_aligned
                    else "movement aligns with the patch food-gradient no more often than it moves against it"
                ),
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("hunger_low_samples", 0) >= 20
        and behavior.get("hunger_high_samples", 0) >= 20
        and behavior.get("raw_hunger_eat_modulation", 0.0) < 0.05
    ):
        alarms.append(
            {
                "code": "hunger_eat_unmodulated",
                "severity": "critical",
                "message": "raw brain eat intent does not increase for high-hunger samples",
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("food_available_hunger_low_samples", 0) >= 20
        and behavior.get("food_available_hunger_high_samples", 0) >= 20
        and behavior.get("food_available_final_hunger_eat_modulation", 0.0) < 0.05
    ):
        alarms.append(
            {
                "code": "food_available_hunger_eat_unmodulated",
                "severity": "warning",
                "message": "when food is available, final eat intent does not increase for high-hunger samples; inspect raw modulation and helper conversion",
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("eat_intent_samples", 0) >= 50
        and behavior.get("eat_to_feed_conversion_10", 0.0) < 0.15
    ):
        alarms.append(
            {
                "code": "eat_intent_without_feeding_conversion",
                "severity": "critical",
                "message": "eat intent rarely converts into feeding within 10 ticks",
            }
        )
    if (
        behavior_capture_complete
        and behavior.get("offspring_births", 0) >= 5
        and behavior.get("offspring_first_feed_rate", 0.0) < 0.30
    ):
        alarms.append(
            {
                "code": "offspring_first_feed_collapse",
                "severity": "critical",
                "message": "too few offspring ever produce a sampled feeding event",
            }
        )
    if (
        behavior_capture_complete
        and (
            behavior.get("predation_deaths", 0) > 0
            or behavior.get("carnivore_feeds", 0) > 0
        )
        and events.get("eligible_birth_events_for_maturity", 0) >= 5
        and behavior.get("mature_offspring_under_predation", 0) == 0
    ):
        alarms.append(
            {
                "code": "no_mature_offspring_under_predation",
                "severity": "critical",
                "message": "predation is active but no offspring matured in eligible birth cohorts",
            }
        )
    if (
        life["max_plants"] > 0
        and life["final_plants"] == 0
        and life["final_creatures"] > 0
    ):
        alarms.append(
            {
                "code": "plant_entity_collapse",
                "severity": "critical",
                "message": "live plant entities collapsed to zero while creatures survived",
            }
        )
    if life["zero_plant_tick_share"] > 0.20 and life["max_plants"] > 0:
        alarms.append(
            {
                "code": "persistent_zero_plants",
                "severity": "critical",
                "message": "plant_count was zero for more than 20% of sampled ticks",
            }
        )
    if (
        life["births_after_last_feeding_event"] >= 25
        and life["last_feeding_event_tick"] is not None
    ):
        alarms.append(
            {
                "code": "births_after_feeding_ceased",
                "severity": "critical",
                "message": "births continued after the last sampled feeding event",
            }
        )
    if life["overpopulation_cull_events"] > 0:
        alarms.append(
            {
                "code": "overpopulation_cull_active",
                "severity": "warning",
                "message": "population plateau depends on overpopulation culls",
            }
        )
    if memory.get("rows", 0) > 0 and memory.get("max_active_cell_fraction", 0.0) > 0.98:
        alarms.append(
            {
                "code": "memory_saturation",
                "severity": "warning",
                "message": "ecological memory active-cell fraction saturated above 98%",
            }
        )
    for system_name in PATCH_SYSTEMS:
        if timings.get(system_name, {}).get("samples", 0) == 0:
            alarms.append(
                {
                    "code": f"missing_timing_{system_name}",
                    "severity": "info",
                    "message": f"no timing rows for {system_name}",
                }
            )
    return alarms


def canonical_run_hash(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    digest = hashlib.sha256()
    counts: dict[str, int] = {}
    try:
        for table, query in (
            (
                "ticks",
                "SELECT tick, creature_count, plant_count FROM ticks ORDER BY tick",
            ),
            (
                "patch_snapshots",
                "SELECT tick, patch_id, stage, total_biomass, grazing_short, grazing_long, corpse_nutrients, patch_version FROM patch_snapshots ORDER BY tick, patch_id",
            ),
            (
                "patch_events",
                "SELECT tick, patch_id, event_type, source_stable_id, target_stable_id, amount, energy_delta, damage_delta, post_stage FROM patch_events ORDER BY tick, patch_id, event_type, source_stable_id, target_stable_id",
            ),
        ):
            if not _table_exists(conn, table):
                counts[table] = 0
                continue
            rows = conn.execute(query).fetchall()
            counts[table] = len(rows)
            for row in rows:
                digest.update(table.encode("utf-8"))
                digest.update(
                    json.dumps(
                        tuple(row), sort_keys=True, separators=(",", ":")
                    ).encode("utf-8")
                )
    finally:
        conn.close()
    return {"hash": digest.hexdigest(), "counts": counts}


def _write_anomaly_rows(db_path: Path, payload: dict[str, Any]) -> None:
    alarms = payload.get("degeneracy_alarms", [])
    if not alarms:
        return
    conn = sqlite3.connect(db_path)
    try:
        if not _table_exists(conn, "anomalies"):
            return
        tick = int(payload.get("life_support", {}).get("final_tick") or 0)
        conn.execute("DELETE FROM anomalies WHERE code LIKE 'patch_report_%'")
        for alarm in alarms:
            code = "patch_report_" + str(alarm.get("code", "unknown"))
            conn.execute(
                "INSERT INTO anomalies(tick, severity, code, message, payload_json) VALUES (?, ?, ?, ?, ?)",
                (
                    tick,
                    str(alarm.get("severity", "warning")),
                    code,
                    str(alarm.get("message", "")),
                    json.dumps(alarm, sort_keys=True),
                ),
            )
        conn.commit()
    finally:
        conn.close()


def analyze(db_path: Path, *, write_anomalies: bool = False) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        run = _load_run(conn, db_path)
        snapshot_rows = _load_patch_snapshots(conn)
        snapshots = _snapshot_metrics(snapshot_rows)
        lag = _lag_signals(snapshot_rows)
        events = _event_metrics(conn)
        behavior = _behavior_metrics(conn)
        trait_resource = _trait_resource_metrics(conn)
        memory = _memory_saturation_metrics(conn)
        timings = _timing_metrics(conn)
        life = _life_support_metrics(conn)
    finally:
        conn.close()

    biomass_lost = max(
        0.0,
        snapshots.get("carrying_capacity_latest", 0.0)
        - snapshots.get("plant_biomass_final", 0.0),
    )
    events["births_per_biomass_lost"] = events["birth_events_with_patch"] / max(
        1e-9, biomass_lost
    )
    events["mature_offspring_per_biomass_lost"] = events["mature_offspring"] / max(
        1e-9, biomass_lost
    )

    payload = {
        "run": {
            **run,
            "database": str(db_path),
            "database_size_mb": db_path.stat().st_size / (1024.0 * 1024.0),
        },
        "patch_snapshots": snapshots,
        "patch_events": events,
        "behavior_gates": behavior,
        "trait_resource_covariance": trait_resource,
        "memory_saturation": memory,
        "lag_signals": lag,
        "system_timings": timings,
        "life_support": life,
        "canonical_hash": canonical_run_hash(db_path),
    }
    payload["degeneracy_alarms"] = _degeneracy_alarms(
        run, snapshots, events, behavior, timings, life, memory
    )
    if not run.get("patch_ecology_enabled", False):
        payload["degeneracy_alarms"] = [
            alarm
            for alarm in payload["degeneracy_alarms"]
            if alarm["code"]
            not in {
                "no_patch_snapshots",
                "single_active_patch",
                "no_patch_events",
                "missing_timing_patch_resources",
                "missing_timing_patch_impact_resolve",
                "feeding_patch_monopoly",
                "birth_patch_monopoly",
                "plant_entity_collapse",
                "persistent_zero_plants",
                "births_after_feeding_ceased",
                "overpopulation_cull_active",
                "patch_gradient_signal_missing",
                "patch_gradient_movement_unaligned",
            }
        ]
        payload["degeneracy_alarms"].append(
            {
                "code": "patch_ecology_disabled_control",
                "severity": "info",
                "message": "patch ecology is disabled for this negative-control run",
            }
        )
    payload["passed"] = not any(
        alarm["severity"] == "critical" for alarm in payload["degeneracy_alarms"]
    )
    if write_anomalies:
        _write_anomaly_rows(db_path, payload)
    return payload


def _fmt_optional(value: Any, digits: int = 3) -> str:
    if value is None:
        return "n/a"
    if isinstance(value, float):
        return f"{value:.{digits}f}"
    return str(value)


def _write_markdown(path: Path, payload: dict[str, Any]) -> None:
    run = payload["run"]
    snapshots = payload["patch_snapshots"]
    events = payload["patch_events"]
    behavior = payload.get("behavior_gates", {})
    lag = payload["lag_signals"]
    timings = payload["system_timings"]
    life = payload["life_support"]
    trait_resource = payload.get("trait_resource_covariance", {})
    memory = payload.get("memory_saturation", {})
    lines = [
        f"# Patch Ecology Report: {run['run_id']}",
        "",
        f"- Profile: `{run['profile']}`",
        f"- DB: `{run['database']}`",
        f"- Active patches: `{snapshots['active_patch_count']}` / sampled `{snapshots.get('sampled_patch_count', 0)}`",
        f"- Stage entropy: `{snapshots['stage_entropy']['normalized']:.3f}` normalized",
        f"- Biomass entropy: `{snapshots['biomass_entropy']['normalized']:.3f}` normalized",
        f"- Resource entropy: `{snapshots['resource_entropy']['normalized']:.3f}` normalized",
        f"- Patch-use entropy: `{events['patch_use_entropy']['normalized']:.3f}` normalized",
        f"- Resource-use entropy: `{events['resource_use_entropy']['normalized']:.3f}` normalized",
        f"- Plant guild biomass share (top): `{snapshots.get('top_plant_guild_biomass_share', 0.0):.3f}`",
        f"- Top-patch turnover: `{snapshots.get('turnover', {}).get('top_patch_jaccard_turnover', 0.0):.3f}`",
        f"- Dominant feeding patch share: `{events['dominant_feeding_patch']['share']:.3f}`",
        f"- Dominant birth patch share: `{events['dominant_birth_patch']['share']:.3f}`",
        f"- Mature offspring: `{events['mature_offspring']}`",
        f"- Eligible births for maturity: `{events.get('eligible_birth_events_for_maturity', 0)}`",
        f"- Offspring maturity rate: `{events['offspring_maturity_rate']:.3f}`",
        f"- Births per biomass lost: `{events.get('births_per_biomass_lost', 0.0):.3f}`",
        f"- Mature offspring per biomass lost: `{events.get('mature_offspring_per_biomass_lost', 0.0):.3f}`",
        f"- Food gain per movement cost: `{events.get('food_gain_per_meter', 0.0):.3f}`",
        f"- Movement cost per food: `{events.get('movement_cost_per_food', 0.0):.3f}`",
        f"- Patch-gradient alignment / anti-alignment: `{behavior.get('patch_gradient_alignment_rate', 0.0):.3f}` / `{behavior.get('patch_gradient_anti_alignment_rate', 0.0):.3f}`",
        f"- Early patch-gradient alignment / anti-alignment: `{behavior.get('patch_gradient_early_alignment_rate', 0.0):.3f}` / `{behavior.get('patch_gradient_early_anti_alignment_rate', 0.0):.3f}`",
        f"- Final hunger eat modulation (all samples): `{behavior.get('hunger_eat_modulation', 0.0):.3f}`",
        f"- Raw hunger eat modulation: `{behavior.get('raw_hunger_eat_modulation', 0.0):.3f}`",
        f"- Food-available final hunger eat modulation: `{behavior.get('food_available_final_hunger_eat_modulation', 0.0):.3f}`",
        f"- Brain-attributed feed fraction: `{behavior.get('brain_attributed_feed_fraction', 0.0):.3f}`",
        f"- Brain-attributed eat fraction: `{behavior.get('brain_attributed_eat_fraction', 0.0):.3f}`",
        f"- Brain-attributed move fraction: `{behavior.get('brain_attributed_move_fraction', 0.0):.3f}`",
        f"- Helper-only eat share: `{behavior.get('helper_only_eat_share', 0.0):.3f}`",
        f"- Eat-to-feed conversion <=10 ticks: `{behavior.get('eat_to_feed_conversion_10', 0.0):.3f}`",
        f"- Offspring first-feed rate: `{behavior.get('offspring_first_feed_rate', 0.0):.3f}`",
        f"- Offspring brain-attributed first-feed rate: `{behavior.get('offspring_brain_attributed_first_feed_rate', 0.0):.3f}`",
        f"- Offspring death-before-first-feed rate: `{behavior.get('offspring_death_before_first_feed_rate', 0.0):.3f}`",
        f"- Mature offspring under predation: `{behavior.get('mature_offspring_under_predation', 0)}`",
        f"- Effective founder count: `{events['effective_founder_count']:.3f}`",
        f"- Top mature founder share: `{events['top_mature_founder_share']:.3f}`",
        f"- Mature offspring per birth: `{events['mature_offspring'] / max(1, events['birth_events_with_patch']):.3f}`",
        f"- Diet trait to birth-patch-food corr: `{_fmt_optional(trait_resource.get('diet_trait_to_birth_patch_food_corr'))}`",
        f"- Patch-memory trait to birth-patch-food corr: `{_fmt_optional(trait_resource.get('patch_memory_to_birth_patch_food_corr'))}`",
        f"- Mean generation: `{trait_resource.get('mean_generation', 0.0):.3f}`",
        f"- Generation entropy: `{trait_resource.get('generation_entropy', {}).get('normalized', 0.0):.3f}`",
        f"- Lineages with mature descendants: `{trait_resource.get('lineages_with_mature_descendants', 0)}`",
        f"- Memory max active-cell fraction: `{memory.get('max_active_cell_fraction', 0.0):.3f}`",
        f"- Plant biomass final/min: `{snapshots.get('plant_biomass_final', 0.0):.3f}` / `{snapshots.get('plant_biomass_min', 0.0):.3f}`",
        f"- Plant crash tick: `{_fmt_optional(snapshots.get('plant_crash_tick'), 0)}`",
        f"- Final plants / creatures: `{life['final_plants']}` / `{life['final_creatures']}`",
        f"- Zero-plant tick share: `{life['zero_plant_tick_share']:.3f}`",
        f"- Last feeding event tick: `{_fmt_optional(life['last_feeding_event_tick'], 0)}`",
        f"- Births after last feeding event: `{life['births_after_last_feeding_event']}`",
        f"- Overpopulation culls: `{life['overpopulation_cull_events']}` events / `{life['overpopulation_culled_total']}` entities",
        "",
        "## Behavior Gates",
        "",
        "| Gate | Samples | Value |",
        "|---|---:|---:|",
        f"| Patch food-gradient alignment | {behavior.get('patch_gradient_samples', 0)} | {behavior.get('patch_gradient_alignment_rate', 0.0):.3f} |",
        f"| Patch food-gradient anti-alignment | {behavior.get('patch_gradient_samples', 0)} | {behavior.get('patch_gradient_anti_alignment_rate', 0.0):.3f} |",
        f"| Patch food-gradient mean bearing error | {behavior.get('patch_gradient_samples', 0)} | {_fmt_optional(behavior.get('patch_gradient_mean_bearing_error'))} |",
        f"| Early patch food-gradient alignment | {behavior.get('patch_gradient_early_samples', 0)} | {behavior.get('patch_gradient_early_alignment_rate', 0.0):.3f} |",
        f"| Early patch food-gradient anti-alignment | {behavior.get('patch_gradient_early_samples', 0)} | {behavior.get('patch_gradient_early_anti_alignment_rate', 0.0):.3f} |",
        f"| Early patch food-gradient mean bearing error | {behavior.get('patch_gradient_early_samples', 0)} | {_fmt_optional(behavior.get('patch_gradient_early_mean_bearing_error'))} |",
        f"| Final high-hunger eat rate (all samples) | {behavior.get('hunger_high_samples', 0)} | {behavior.get('eat_rate_high_hunger', 0.0):.3f} |",
        f"| Final low-hunger eat rate (all samples) | {behavior.get('hunger_low_samples', 0)} | {behavior.get('eat_rate_low_hunger', 0.0):.3f} |",
        f"| Raw high-hunger eat rate | {behavior.get('hunger_high_samples', 0)} | {behavior.get('raw_eat_rate_high_hunger', 0.0):.3f} |",
        f"| Raw low-hunger eat rate | {behavior.get('hunger_low_samples', 0)} | {behavior.get('raw_eat_rate_low_hunger', 0.0):.3f} |",
        f"| Food-available final high-hunger eat rate | {behavior.get('food_available_hunger_high_samples', 0)} | {behavior.get('food_available_eat_rate_high_hunger', 0.0):.3f} |",
        f"| Food-available final low-hunger eat rate | {behavior.get('food_available_hunger_low_samples', 0)} | {behavior.get('food_available_eat_rate_low_hunger', 0.0):.3f} |",
        f"| Brain-attributed feed fraction | {behavior.get('successful_feed_samples', 0)} | {behavior.get('brain_attributed_feed_fraction', 0.0):.3f} |",
        f"| Brain-attributed eat fraction | {behavior.get('final_eat_samples', 0)} | {behavior.get('brain_attributed_eat_fraction', 0.0):.3f} |",
        f"| Brain-attributed move fraction | {behavior.get('movement_command_samples', 0)} | {behavior.get('brain_attributed_move_fraction', 0.0):.3f} |",
        f"| Helper-only eat share | {behavior.get('final_eat_samples', 0)} | {behavior.get('helper_only_eat_share', 0.0):.3f} |",
        f"| Eat intent to feed <=10 ticks | {behavior.get('eat_intent_samples', 0)} | {behavior.get('eat_to_feed_conversion_10', 0.0):.3f} |",
        f"| Offspring first feed | {behavior.get('offspring_births', 0)} | {behavior.get('offspring_first_feed_rate', 0.0):.3f} |",
        f"| Offspring brain-attributed first feed | {behavior.get('offspring_births', 0)} | {behavior.get('offspring_brain_attributed_first_feed_rate', 0.0):.3f} |",
        f"| Offspring death before first feed | {behavior.get('offspring_births', 0)} | {behavior.get('offspring_death_before_first_feed_rate', 0.0):.3f} |",
        f"| Mature offspring under predation | {behavior.get('predation_deaths', 0)} predation deaths / {behavior.get('carnivore_feeds', 0)} carnivore feeds | {behavior.get('mature_offspring_under_predation', 0)} |",
        "",
        "## Timing",
        "",
        "| System | Samples | p95 ms | Mean ms | Max ms |",
        "|---|---:|---:|---:|---:|",
    ]
    for name in PATCH_SYSTEMS:
        item = timings.get(name, {})
        lines.append(
            f"| {name} | {item.get('samples', 0)} | {item.get('p95_ms', 0.0):.4f} | "
            f"{item.get('mean_ms', 0.0):.4f} | {item.get('max_ms', 0.0):.4f} |"
        )

    lines.extend(
        [
            "",
            "## Event Counts",
            "",
            "| Kind | Count |",
            "|---|---:|",
        ]
    )
    for kind, count in events["patch_event_counts_by_kind"].items():
        lines.append(f"| {kind} | {count} |")

    lines.extend(
        [
            "",
            "## Lag Signals",
            "",
            f"- Grazing to next biomass delta correlation: `{_fmt_optional(lag['grazing_regrowth_lag']['grazing_to_next_biomass_delta_corr'])}`",
            f"- Corpse nutrients to next nutrient delta correlation: `{_fmt_optional(lag['corpse_nutrient_association']['corpse_to_next_nutrient_delta_corr'])}`",
            "",
            "## Degeneracy Alarms",
            "",
        ]
    )
    if payload["degeneracy_alarms"]:
        for alarm in payload["degeneracy_alarms"]:
            lines.append(
                f"- `{alarm['severity']}` `{alarm['code']}`: {alarm['message']}"
            )
    else:
        lines.append("- none")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Analyze patch ecology telemetry from evolution_telemetry.sqlite."
    )
    parser.add_argument(
        "--telemetry-dir",
        type=Path,
        required=True,
        help="Telemetry directory or telemetry.sqlite path.",
    )
    parser.add_argument("--run-id", type=str, default=None)
    parser.add_argument("--out-json", type=Path, required=True)
    parser.add_argument("--out-md", type=Path, default=None)
    parser.add_argument(
        "--no-write-anomalies",
        action="store_true",
        help="Do not persist report alarms into SQLite anomalies.",
    )
    args = parser.parse_args()

    db_path = resolve_database_path(args.telemetry_dir, args.run_id)
    payload = analyze(db_path, write_anomalies=not args.no_write_anomalies)
    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    save_summary_json(args.out_json, payload)
    if args.out_md is not None:
        args.out_md.parent.mkdir(parents=True, exist_ok=True)
        _write_markdown(args.out_md, payload)
    print(f"[patch-ecology-report] wrote {args.out_json}")
    return 0 if payload["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
