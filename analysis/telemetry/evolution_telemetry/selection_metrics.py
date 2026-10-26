from __future__ import annotations

import json
import math
import sqlite3
from collections import Counter
from pathlib import Path
from statistics import mean
from typing import Any


def load_payload(raw: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(raw or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def covariance(xs: list[float], ys: list[float]) -> float:
    pairs = [(x, y) for x, y in zip(xs, ys, strict=False) if math.isfinite(x) and math.isfinite(y)]
    if len(pairs) < 2:
        return 0.0
    mx = mean(x for x, _ in pairs)
    my = mean(y for _, y in pairs)
    return sum((x - mx) * (y - my) for x, y in pairs) / float(len(pairs))


def entropy(weights: list[float], available_count: int | None = None) -> tuple[float, float, int]:
    clean = [float(v) for v in weights if math.isfinite(float(v)) and float(v) > 0.0]
    if not clean:
        return 0.0, 0.0, 0
    total = sum(clean)
    value = -sum((v / total) * math.log(v / total) for v in clean)
    normalized = value / math.log(max(2, int(available_count or len(clean))))
    return value, min(1.0, normalized), len(clean)


def percentile(values: list[float], p: float, default: float = 0.0) -> float:
    if not values:
        return default
    ordered = sorted(values)
    idx = min(len(ordered) - 1, max(0, int(math.floor(p * (len(ordered) - 1)))))
    return ordered[idx]


def trait_cluster(traits: dict[str, Any]) -> str:
    def bit(name: str, threshold: float) -> str:
        try:
            return "1" if float(traits.get(name, 0.0)) >= threshold else "0"
        except (TypeError, ValueError):
            return "0"

    return "".join([
        bit("reach", 1.25),
        bit("bite_force", 1.0),
        bit("detox_capacity", 0.7),
        bit("armor", 0.25),
        bit("water_mobility", 0.7),
        bit("gut_efficiency", 1.0),
    ])


def alignment_trait(bucket: int, traits: dict[str, Any]) -> float:
    def value(name: str) -> float:
        try:
            return max(0.0, float(traits.get(name, 0.0)))
        except (TypeError, ValueError):
            return 0.0

    if bucket in {2, 3}:
        return value("water_mobility")
    if bucket == 4:
        return value("reach")
    if bucket == 5:
        return 0.5 * (value("bite_force") + value("reach"))
    if bucket == 6:
        return value("detox_capacity")
    if bucket == 7:
        return value("armor")
    return 0.5 * (value("gut_efficiency") + value("niche_width"))


def analyze_selection_run(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        tick_rows = conn.execute(
            """
            SELECT tick, creature_count, births_total, deaths_total, mean_energy
            FROM ticks
            ORDER BY tick
            """
        ).fetchall()
        feeding_rows = conn.execute(
            """
            SELECT payload_json
            FROM events
            WHERE type='feeding_event'
              AND CAST(json_extract(payload_json, '$.is_carnivore') AS INTEGER)=0
            """
        ).fetchall()
        available_resources = int(conn.execute(
            "SELECT COUNT(DISTINCT species_id) FROM entity_snapshots WHERE kind='plant'"
        ).fetchone()[0] or 0)
        latest_tick = conn.execute(
            "SELECT MAX(tick) FROM entity_snapshots WHERE kind='creature'"
        ).fetchone()[0]
        snapshots = conn.execute(
            """
            SELECT tick, entity_id, energy, age, payload_json
            FROM entity_snapshots
            WHERE kind='creature'
            """
        ).fetchall()
    finally:
        conn.close()

    latest_tick = int(latest_tick or 0)
    latest_founders: Counter[int] = Counter()
    latest_clusters: Counter[str] = Counter()
    latest_resource_buckets: Counter[int] = Counter()
    recent_resource_buckets: Counter[int] = Counter()
    mature_lineages: set[int] = set()
    mature_founders: Counter[int] = Counter()
    multipliers: list[float] = []
    scores: list[float] = []
    alignment_traits: list[float] = []
    returns: list[float] = []
    active_lineage_ids: set[int] = set()
    lineage_first_last: dict[int, tuple[int, int]] = {}

    for row in snapshots:
        payload = load_payload(row["payload_json"])
        selection = payload.get("selection") if isinstance(payload.get("selection"), dict) else {}
        lineage = payload.get("lineage") if isinstance(payload.get("lineage"), dict) else {}
        traits = payload.get("ecology_traits") if isinstance(payload.get("ecology_traits"), dict) else {}
        has_dominant_bucket = "dominant_resource_bucket" in selection
        bucket = int(selection.get("dominant_resource_bucket", 0) or 0)
        net_return = float(selection.get("energy_return", 0.0) or 0.0)
        score = float(selection.get("ecological_score", 0.0) or 0.0)
        multiplier = float(selection.get("selection_multiplier", 1.0) or 1.0)
        founder = int(lineage.get("founder_lineage", lineage.get("lineage_id", 0)) or 0)
        lineage_id = int(lineage.get("lineage_id", 0) or 0)
        tick = int(row["tick"])
        age = float(row["age"] or 0.0)

        scores.append(score)
        multipliers.append(multiplier)
        alignment_traits.append(alignment_trait(bucket, traits))
        returns.append(net_return)
        if lineage_id:
            active_lineage_ids.add(lineage_id)
            first, last = lineage_first_last.get(lineage_id, (tick, tick))
            lineage_first_last[lineage_id] = (min(first, tick), max(last, tick))
        successful_feeds = int(selection.get("successful_feeds", 0) or 0)
        latest_selection_experienced = age >= 8.0 and successful_feeds >= 2
        if tick == latest_tick:
            if founder:
                latest_founders[founder] += 1
            if has_dominant_bucket and latest_selection_experienced:
                latest_resource_buckets[bucket] += 1
            if isinstance(traits, dict):
                latest_clusters[trait_cluster(traits)] += 1
        if tick >= latest_tick - 1000 and has_dominant_bucket and latest_selection_experienced:
            recent_resource_buckets[bucket] += 1
        if lineage_id and age >= 8.0:
            mature_lineages.add(lineage_id)
            if founder:
                mature_founders[founder] += 1

    resource_energy: Counter[int] = Counter()
    for row in feeding_rows:
        payload = load_payload(row["payload_json"])
        try:
            species = int(payload.get("plant_species_id", 0) or 0)
            energy = max(0.0, float(payload.get("energy_transferred", 0.0) or 0.0))
        except (TypeError, ValueError):
            continue
        resource_energy[species] += energy

    _, resource_entropy_norm, active_resource_buckets = entropy(
        list(resource_energy.values()),
        available_count=max(available_resources, len(resource_energy), 1),
    )
    _, trait_entropy_norm, active_trait_clusters = entropy(
        list(latest_clusters.values()),
        available_count=max(len(latest_clusters), 1),
    )
    _, latest_resource_niche_entropy_norm, latest_resource_niche_count = entropy(
        list(latest_resource_buckets.values()),
        available_count=max(8, len(latest_resource_buckets), 1),
    )
    _, recent_resource_niche_entropy_norm, recent_resource_niche_count = entropy(
        list(recent_resource_buckets.values()),
        available_count=max(8, len(recent_resource_buckets), 1),
    )
    _, mature_founder_entropy_norm, mature_founder_count = entropy(
        list(mature_founders.values()),
        available_count=max(len(mature_founders), 1),
    )

    latest_population = sum(latest_founders.values())
    dominant_founder_share = (
        max(latest_founders.values()) / float(latest_population)
        if latest_population > 0 and latest_founders
        else 0.0
    )
    births_total = int(tick_rows[-1]["births_total"]) if tick_rows else 0
    deaths_total = int(tick_rows[-1]["deaths_total"]) if tick_rows else 0
    lineage_lifetimes = [last - first for first, last in lineage_first_last.values()]
    return {
        "database": str(db_path),
        "ticks": len(tick_rows),
        "latest_tick": latest_tick,
        "latest_population": latest_population,
        "births_total": births_total,
        "deaths_total": deaths_total,
        "active_lineages": len(active_lineage_ids),
        "mature_lineages": len(mature_lineages),
        "mature_founder_count": mature_founder_count,
        "mature_founder_entropy_normalized": mature_founder_entropy_norm,
        "lineage_persistence_mean_ticks": mean(lineage_lifetimes) if lineage_lifetimes else 0.0,
        "dominant_founder_share": dominant_founder_share,
        "active_resource_buckets": active_resource_buckets,
        "resource_entropy_normalized": resource_entropy_norm,
        "active_trait_clusters": active_trait_clusters,
        "trait_cluster_entropy_normalized": trait_entropy_norm,
        "latest_resource_niche_count": latest_resource_niche_count,
        "latest_resource_niche_entropy_normalized": latest_resource_niche_entropy_norm,
        "recent_resource_niche_count": recent_resource_niche_count,
        "recent_resource_niche_entropy_normalized": recent_resource_niche_entropy_norm,
        "trait_environment_covariance": covariance(alignment_traits, returns),
        "mean_alignment_trait": mean(alignment_traits) if alignment_traits else 0.0,
        "mean_ecological_score": mean(scores) if scores else 0.0,
        "score_std_proxy": math.sqrt(max(0.0, covariance(scores, scores))),
        "selection_multiplier_mean": mean(multipliers) if multipliers else 1.0,
        "selection_multiplier_p05": percentile(multipliers, 0.05, 1.0),
        "selection_multiplier_p50": percentile(multipliers, 0.50, 1.0),
        "selection_multiplier_p95": percentile(multipliers, 0.95, 1.0),
    }


def compare_selection_runs(
    shadow: dict[str, Any],
    active: dict[str, Any],
    *,
    min_covariance_lift: float,
    max_active_founder_share: float,
    min_resource_entropy: float,
    min_active_resources: int,
    min_trait_clusters: int,
    min_multiplier_mean: float,
    max_multiplier_mean: float,
    min_multiplier_p05: float,
    max_multiplier_p95: float,
    min_population_ratio: float = 0.0,
    min_lineage_persistence_ratio: float = 0.0,
    max_resource_entropy_loss: float | None = None,
    max_trait_cluster_loss: int | None = None,
    min_mature_lineage_lift: int = 0,
    min_resource_niche_entropy_lift: float = -1.0,
    allow_no_covariance_lift: bool = False,
) -> dict[str, Any]:
    covariance_lift = (
        float(active["trait_environment_covariance"]) -
        float(shadow["trait_environment_covariance"])
    )
    resource_entropy_delta = (
        float(active["resource_entropy_normalized"]) -
        float(shadow["resource_entropy_normalized"])
    )
    trait_cluster_delta = int(active["active_trait_clusters"]) - int(shadow["active_trait_clusters"])
    population_ratio = (
        float(active["latest_population"]) / max(1.0, float(shadow["latest_population"]))
    )
    lineage_persistence_ratio = (
        float(active["lineage_persistence_mean_ticks"]) /
        max(1.0, float(shadow["lineage_persistence_mean_ticks"]))
    )
    mature_lineage_delta = int(active["mature_lineages"]) - int(shadow["mature_lineages"])
    mature_founder_entropy_delta = (
        float(active["mature_founder_entropy_normalized"]) -
        float(shadow["mature_founder_entropy_normalized"])
    )
    resource_niche_entropy_delta = (
        float(active["recent_resource_niche_entropy_normalized"]) -
        float(shadow["recent_resource_niche_entropy_normalized"])
    )
    checks = [
        {
            "name": "active_multiplier_mean_bounded",
            "passed": min_multiplier_mean <= float(active["selection_multiplier_mean"]) <= max_multiplier_mean,
            "details": f"mean={active['selection_multiplier_mean']:.6g} expected=[{min_multiplier_mean},{max_multiplier_mean}]",
        },
        {
            "name": "active_multiplier_p95_bounded",
            "passed": float(active["selection_multiplier_p95"]) <= max_multiplier_p95,
            "details": f"p95={active['selection_multiplier_p95']:.6g} expected<={max_multiplier_p95}",
        },
        {
            "name": "active_multiplier_p05_bounded",
            "passed": float(active["selection_multiplier_p05"]) >= min_multiplier_p05,
            "details": f"p05={active['selection_multiplier_p05']:.6g} expected>={min_multiplier_p05}",
        },
        {
            "name": "dominant_founder_share_bounded",
            "passed": float(active["dominant_founder_share"]) <= max_active_founder_share,
            "details": f"share={active['dominant_founder_share']:.6g} expected<={max_active_founder_share}",
        },
        {
            "name": "resource_entropy_floor",
            "passed": float(active["resource_entropy_normalized"]) >= min_resource_entropy,
            "details": f"entropy={active['resource_entropy_normalized']:.6g} expected>={min_resource_entropy}",
        },
        {
            "name": "active_resource_bucket_floor",
            "passed": int(active["active_resource_buckets"]) >= min_active_resources,
            "details": f"active_buckets={active['active_resource_buckets']} expected>={min_active_resources}",
        },
        {
            "name": "trait_cluster_floor",
            "passed": int(active["active_trait_clusters"]) >= min_trait_clusters,
            "details": f"active_clusters={active['active_trait_clusters']} expected>={min_trait_clusters}",
        },
        {
            "name": "trait_environment_covariance_lift",
            "passed": covariance_lift >= min_covariance_lift,
            "details": f"active={active['trait_environment_covariance']:.6g} shadow={shadow['trait_environment_covariance']:.6g} lift={covariance_lift:.6g} expected>={min_covariance_lift}",
        },
        {
            "name": "population_ratio_floor",
            "passed": population_ratio >= min_population_ratio,
            "details": f"ratio={population_ratio:.6g} expected>={min_population_ratio}",
        },
        {
            "name": "lineage_persistence_ratio_floor",
            "passed": lineage_persistence_ratio >= min_lineage_persistence_ratio,
            "details": f"ratio={lineage_persistence_ratio:.6g} expected>={min_lineage_persistence_ratio}",
        },
        {
            "name": "mature_lineage_lift_floor",
            "passed": mature_lineage_delta >= min_mature_lineage_lift,
            "details": f"delta={mature_lineage_delta} expected>={min_mature_lineage_lift}",
        },
        {
            "name": "resource_niche_entropy_lift_floor",
            "passed": resource_niche_entropy_delta >= min_resource_niche_entropy_lift,
            "details": f"delta={resource_niche_entropy_delta:.6g} expected>={min_resource_niche_entropy_lift}",
        },
    ]
    if max_resource_entropy_loss is not None:
        checks.append({
            "name": "resource_entropy_shadow_tolerance",
            "passed": resource_entropy_delta >= -max_resource_entropy_loss,
            "details": f"delta={resource_entropy_delta:.6g} expected>=-{max_resource_entropy_loss}",
        })
    if max_trait_cluster_loss is not None:
        checks.append({
            "name": "trait_cluster_shadow_tolerance",
            "passed": trait_cluster_delta >= -max_trait_cluster_loss,
            "details": f"delta={trait_cluster_delta} expected>=-{max_trait_cluster_loss}",
        })
    if allow_no_covariance_lift:
        for check in checks:
            if check["name"] == "trait_environment_covariance_lift":
                check["passed"] = True
    return {
        "passed": all(bool(check["passed"]) for check in checks),
        "checks": checks,
        "covariance_lift": covariance_lift,
        "resource_entropy_delta": resource_entropy_delta,
        "trait_cluster_delta": trait_cluster_delta,
        "population_ratio": population_ratio,
        "lineage_persistence_ratio": lineage_persistence_ratio,
        "mature_lineage_delta": mature_lineage_delta,
        "mature_founder_entropy_delta": mature_founder_entropy_delta,
        "resource_niche_entropy_delta": resource_niche_entropy_delta,
        "shadow": shadow,
        "active": active,
    }
