#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import math
import sqlite3
from pathlib import Path
from typing import Any

import numpy as np

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json


def _entropy(weights: list[float], available_count: int | None = None) -> tuple[float, float, int]:
    values = np.asarray([w for w in weights if np.isfinite(w) and w > 0.0], dtype=float)
    active = int(values.size)
    if active == 0:
        return 0.0, 0.0, 0
    p = values / float(np.sum(values))
    entropy = float(-np.sum(p * np.log(p)))
    denom = math.log(max(2, int(available_count or active)))
    return entropy, float(min(1.0, entropy / denom)), active


def _cluster_label(traits: dict[str, Any]) -> str:
    axes = [
        ("reach", 1.25, "reach"),
        ("bite_force", 1.0, "bite"),
        ("detox_capacity", 0.7, "detox"),
        ("armor", 0.25, "armor"),
        ("water_mobility", 0.7, "water"),
        ("gut_efficiency", 1.0, "gut"),
    ]
    active: list[str] = []
    for key, threshold, label in axes:
        try:
            if float(traits.get(key, 0.0)) >= threshold:
                active.append(label)
        except (TypeError, ValueError):
            pass
    return "+".join(active) if active else "generalist_low"


def _load_json(payload: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(payload or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def _mean(values: list[float]) -> float:
    return float(np.mean(np.asarray(values, dtype=float))) if values else 0.0


def analyze(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        run = conn.execute("SELECT run_id, telemetry_profile, scenario_json FROM runs LIMIT 1").fetchone()
        latest_tick = conn.execute("SELECT MAX(tick) FROM entity_snapshots").fetchone()[0]
        feeding_rows = conn.execute(
            """
            SELECT payload_json
            FROM events
            WHERE type='feeding_event'
              AND CAST(json_extract(payload_json, '$.is_carnivore') AS INTEGER)=0
            """
        ).fetchall()
        plant_rows = conn.execute(
            """
            SELECT species_id, energy, payload_json
            FROM entity_snapshots
            WHERE kind='plant' AND tick=?
            """,
            (latest_tick,),
        ).fetchall()
        creature_rows = conn.execute(
            """
            SELECT entity_id, energy, payload_json
            FROM entity_snapshots
            WHERE kind='creature' AND tick=?
            """,
            (latest_tick,),
        ).fetchall()
        tick_summary = conn.execute(
            """
            SELECT COUNT(*) AS ticks,
                   AVG(wall_ms) AS avg_wall_ms,
                   MAX(wall_ms) AS max_wall_ms,
                   AVG(creature_count) AS avg_creatures,
                   AVG(plant_count) AS avg_plants,
                   MAX(births_total) AS births_total,
                   MAX(deaths_total) AS deaths_total
            FROM ticks
            """
        ).fetchone()
    finally:
        conn.close()

    resource_energy: dict[int, float] = {}
    resource_events: dict[int, int] = {}
    access: list[float] = []
    competition: list[float] = []
    toxin_damage = 0.0
    thorn_damage = 0.0
    for row in feeding_rows:
        payload = _load_json(row["payload_json"])
        try:
            species = int(payload.get("plant_species_id", 0))
            energy = max(0.0, float(payload.get("energy_transferred", 0.0)))
            access.append(float(payload.get("feeding_access", 0.0)))
            competition.append(float(payload.get("local_competition_pressure", 0.0)))
            toxin_damage += max(0.0, float(payload.get("toxin_damage", 0.0)))
            thorn_damage += max(0.0, float(payload.get("thorn_damage", 0.0)))
        except (TypeError, ValueError):
            continue
        resource_energy[species] = resource_energy.get(species, 0.0) + energy
        resource_events[species] = resource_events.get(species, 0) + 1

    available_species = sorted({int(row["species_id"]) for row in plant_rows})
    resource_entropy, resource_entropy_norm, active_resources = _entropy(
        list(resource_energy.values()),
        available_count=max(1, len(available_species)),
    )
    total_energy = sum(resource_energy.values())

    plant_summary: dict[int, dict[str, Any]] = {}
    for row in plant_rows:
        species = int(row["species_id"])
        entry = plant_summary.setdefault(species, {"count": 0, "biomass": 0.0, "traits": {}})
        entry["count"] += 1
        entry["biomass"] += float(row["energy"])
        payload = _load_json(row["payload_json"])
        traits = payload.get("traits")
        if isinstance(traits, dict) and not entry["traits"]:
            entry["traits"] = traits

    clusters: dict[str, dict[str, Any]] = {}
    trait_keys = ["reach", "bite_force", "detox_capacity", "armor", "water_mobility", "gut_efficiency"]
    signature_keys = ["grass_energy", "toxic_energy", "hard_plant_energy", "shoreline_energy", "aquatic_energy"]
    for row in creature_rows:
        payload = _load_json(row["payload_json"])
        traits = payload.get("ecology_traits")
        signature = payload.get("ecology_signature")
        if not isinstance(traits, dict):
            continue
        label = _cluster_label(traits)
        cluster = clusters.setdefault(
            label,
            {
                "count": 0,
                "mean_energy_values": [],
                "traits": {key: [] for key in trait_keys},
                "resources": {key: 0.0 for key in signature_keys},
                "toxin_damage_taken": 0.0,
                "thorn_damage_taken": 0.0,
                "mean_competition_values": [],
                "mean_access_values": [],
            },
        )
        cluster["count"] += 1
        cluster["mean_energy_values"].append(float(row["energy"]))
        for key in trait_keys:
            try:
                cluster["traits"][key].append(float(traits.get(key, 0.0)))
            except (TypeError, ValueError):
                pass
        if isinstance(signature, dict):
            for key in signature_keys:
                try:
                    cluster["resources"][key] += max(0.0, float(signature.get(key, 0.0)))
                except (TypeError, ValueError):
                    pass
            for key in ["toxin_damage_taken", "thorn_damage_taken"]:
                try:
                    cluster[key] += max(0.0, float(signature.get(key, 0.0)))
                except (TypeError, ValueError):
                    pass
            try:
                cluster["mean_competition_values"].append(float(signature.get("mean_competition", 0.0)))
                cluster["mean_access_values"].append(float(signature.get("mean_access", 0.0)))
            except (TypeError, ValueError):
                pass

    cluster_rows: list[dict[str, Any]] = []
    for label, cluster in clusters.items():
        resources = cluster["resources"]
        dominant_resource = max(resources, key=lambda key: resources[key]) if resources else "none"
        cluster_rows.append(
            {
                "cluster": label,
                "count": cluster["count"],
                "mean_energy": _mean(cluster["mean_energy_values"]),
                "mean_traits": {key: _mean(values) for key, values in cluster["traits"].items()},
                "resources": resources,
                "dominant_resource": dominant_resource,
                "toxin_damage_taken": cluster["toxin_damage_taken"],
                "thorn_damage_taken": cluster["thorn_damage_taken"],
                "mean_competition": _mean(cluster["mean_competition_values"]),
                "mean_access": _mean(cluster["mean_access_values"]),
            }
        )
    cluster_rows.sort(key=lambda item: (-int(item["count"]), str(item["cluster"])))
    _, trait_entropy_norm, active_trait_clusters = _entropy([float(row["count"]) for row in cluster_rows])

    return {
        "run": {
            "run_id": str(run["run_id"]) if run else db_path.parent.name,
            "profile": str(run["telemetry_profile"]) if run else "unknown",
            "database": str(db_path),
            "database_size_mb": db_path.stat().st_size / (1024.0 * 1024.0),
            "latest_snapshot_tick": int(latest_tick or 0),
            "ticks": int(tick_summary["ticks"] or 0),
            "avg_wall_ms": float(tick_summary["avg_wall_ms"] or 0.0),
            "max_wall_ms": float(tick_summary["max_wall_ms"] or 0.0),
            "avg_creatures": float(tick_summary["avg_creatures"] or 0.0),
            "avg_plants": float(tick_summary["avg_plants"] or 0.0),
            "births_total": int(tick_summary["births_total"] or 0),
            "deaths_total": int(tick_summary["deaths_total"] or 0),
        },
        "resource_usage": {
            "feeding_events": len(feeding_rows),
            "total_energy": total_energy,
            "active_resource_buckets": active_resources,
            "available_resource_buckets": len(available_species),
            "entropy": resource_entropy,
            "normalized_entropy": resource_entropy_norm,
            "mean_access": _mean(access),
            "mean_competition": _mean(competition),
            "p95_competition": float(np.percentile(np.asarray(competition), 95)) if competition else 0.0,
            "toxin_damage_per_energy": toxin_damage / max(total_energy, 1e-9),
            "thorn_damage_per_energy": thorn_damage / max(total_energy, 1e-9),
            "by_species": {
                str(species): {
                    "events": resource_events.get(species, 0),
                    "energy": resource_energy.get(species, 0.0),
                }
                for species in sorted(set(resource_events) | set(resource_energy))
            },
        },
        "plants": {str(species): payload for species, payload in sorted(plant_summary.items())},
        "trait_clusters": {
            "active_clusters": active_trait_clusters,
            "normalized_entropy": trait_entropy_norm,
            "clusters": cluster_rows,
        },
    }


def _write_markdown(path: Path, payload: dict[str, Any]) -> None:
    run = payload["run"]
    resources = payload["resource_usage"]
    lines = [
        f"# Ecology Atlas: {run['run_id']}",
        "",
        f"- Profile: `{run['profile']}`",
        f"- Ticks: `{run['ticks']}`",
        f"- DB size: `{run['database_size_mb']:.2f} MB`",
        f"- Resource entropy: `{resources['normalized_entropy']:.3f}` normalized",
        f"- Active resource buckets: `{resources['active_resource_buckets']}` / `{resources['available_resource_buckets']}`",
        f"- Mean competition: `{resources['mean_competition']:.3f}`; p95 `{resources['p95_competition']:.3f}`",
        "",
        "## Resource Use",
        "",
        "| Species | Events | Energy |",
        "|---:|---:|---:|",
    ]
    for species, item in payload["resource_usage"]["by_species"].items():
        lines.append(f"| {species} | {item['events']} | {item['energy']:.3f} |")

    lines.extend(["", "## Trait Clusters", "", "| Cluster | Count | Dominant Resource | Mean Access | Mean Competition |", "|---|---:|---|---:|---:|"])
    for cluster in payload["trait_clusters"]["clusters"][:12]:
        lines.append(
            f"| {cluster['cluster']} | {cluster['count']} | {cluster['dominant_resource']} | "
            f"{cluster['mean_access']:.3f} | {cluster['mean_competition']:.3f} |"
        )
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Build a passive ecology atlas from evolution_telemetry.sqlite.")
    parser.add_argument("--telemetry-dir", type=Path, required=True)
    parser.add_argument("--run-id", type=str, default=None)
    parser.add_argument("--out-json", type=Path, required=True)
    parser.add_argument("--out-md", type=Path, default=None)
    args = parser.parse_args()

    db_path = resolve_database_path(args.telemetry_dir, args.run_id)
    payload = analyze(db_path)
    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    save_summary_json(args.out_json, payload)
    if args.out_md is not None:
        args.out_md.parent.mkdir(parents=True, exist_ok=True)
        _write_markdown(args.out_md, payload)
    print(f"[ecology-atlas] wrote {args.out_json}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
