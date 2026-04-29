#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import math
import sqlite3
from dataclasses import asdict, dataclass
from pathlib import Path
import sys

import numpy as np
import pandas as pd

if __package__ is None or __package__ == "":
    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import load_metrics, load_species_rollups, maybe_load_events, resolve_database_path


@dataclass
class CheckResult:
    name: str
    passed: bool
    details: str


def _is_numeric_series_finite(series: pd.Series) -> bool:
    values = pd.to_numeric(series, errors="coerce")
    return bool(np.isfinite(values.to_numpy(dtype=float)).all())


def _append(results: list[CheckResult], name: str, passed: bool, details: str) -> None:
    results.append(CheckResult(name=name, passed=passed, details=details))


def _compute_species_entropy(species_rollups: pd.DataFrame) -> tuple[float, int]:
    if species_rollups.empty:
        return 0.0, 0

    entropies: list[float] = []
    for _, group in species_rollups.groupby("sim_time"):
        pops = pd.to_numeric(group["population"], errors="coerce").fillna(0.0).to_numpy(dtype=float)
        total = float(np.sum(pops))
        if total <= 0.0:
            entropies.append(0.0)
            continue
        p = pops / total
        p = p[p > 0.0]
        if p.size == 0:
            entropies.append(0.0)
            continue
        entropies.append(float(-np.sum(p * np.log(p))))
    if not entropies:
        return 0.0, 0
    return float(np.mean(entropies)), len(entropies)


def _entropy_from_weights(weights: np.ndarray, available_count: int | None = None) -> tuple[float, float, int]:
    clean = np.asarray(weights, dtype=float)
    clean = clean[np.isfinite(clean) & (clean > 0.0)]
    active = int(clean.size)
    if active == 0:
        return 0.0, 0.0, 0
    probabilities = clean / float(np.sum(clean))
    entropy = float(-np.sum(probabilities * np.log(probabilities)))
    denom_count = int(available_count or active)
    normalized = entropy / math.log(max(2, denom_count))
    return entropy, float(min(1.0, normalized)), active


def _trait_cluster_label(traits: dict) -> str:
    def bit(name: str, threshold: float) -> str:
        try:
            return "1" if float(traits.get(name, 0.0)) >= threshold else "0"
        except (TypeError, ValueError):
            return "0"

    return "".join(
        [
            bit("reach", 1.25),
            bit("bite_force", 1.0),
            bit("detox_capacity", 0.7),
            bit("armor", 0.25),
            bit("water_mobility", 0.7),
            bit("gut_efficiency", 1.0),
        ]
    )


def _compute_biodiversity_proxies(args: argparse.Namespace) -> dict:
    db_path = resolve_database_path(args.telemetry_dir, args.preset)
    db_size_mb = db_path.stat().st_size / (1024.0 * 1024.0)

    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        feeding = pd.read_sql_query(
            """
            SELECT payload_json
            FROM events
            WHERE type = 'feeding_event'
              AND CAST(json_extract(payload_json, '$.is_carnivore') AS INTEGER) = 0
            """,
            conn,
        )
        available_resource_count = int(
            conn.execute(
                "SELECT COUNT(DISTINCT species_id) FROM entity_snapshots WHERE kind = 'plant'"
            ).fetchone()[0]
            or 0
        )
        latest_tick_row = conn.execute(
            "SELECT MAX(tick) FROM entity_snapshots WHERE kind = 'creature'"
        ).fetchone()
        latest_tick = int(latest_tick_row[0]) if latest_tick_row is not None and latest_tick_row[0] is not None else -1
        snapshots = pd.read_sql_query(
            "SELECT payload_json FROM entity_snapshots WHERE kind = 'creature' AND tick = ?",
            conn,
            params=(latest_tick,),
        )
    finally:
        conn.close()

    resource_energy: dict[int, float] = {}
    competition_values: list[float] = []
    toxin_damage = 0.0
    thorn_damage = 0.0
    feeding_events_total = 0
    if not feeding.empty:
        for payload_text in feeding["payload_json"]:
            try:
                payload = json.loads(payload_text or "{}")
            except json.JSONDecodeError:
                continue
            if not isinstance(payload, dict):
                continue
            feeding_events_total += 1
            try:
                species_id = int(payload.get("plant_species_id", 0))
                energy = max(0.0, float(payload.get("energy_transferred", 0.0)))
                competition_values.append(max(0.0, float(payload.get("local_competition_pressure", 0.0))))
                toxin_damage += max(0.0, float(payload.get("toxin_damage", 0.0)))
                thorn_damage += max(0.0, float(payload.get("thorn_damage", 0.0)))
            except (TypeError, ValueError):
                continue
            resource_energy[species_id] = resource_energy.get(species_id, 0.0) + energy

    resource_entropy, resource_entropy_normalized, active_resource_buckets = _entropy_from_weights(
        np.asarray(list(resource_energy.values()), dtype=float),
        available_count=max(available_resource_count, len(resource_energy), 1),
    )
    total_resource_energy = float(sum(resource_energy.values()))
    competition_array = np.asarray(competition_values, dtype=float)
    competition_mean = float(np.mean(competition_array)) if competition_array.size else 0.0
    competition_p95 = float(np.percentile(competition_array, 95)) if competition_array.size else 0.0

    cluster_counts: dict[str, int] = {}
    trait_snapshot_count = 0
    if not snapshots.empty:
        for payload_text in snapshots["payload_json"]:
            try:
                payload = json.loads(payload_text or "{}")
            except json.JSONDecodeError:
                continue
            traits = payload.get("ecology_traits") if isinstance(payload, dict) else None
            if not isinstance(traits, dict):
                continue
            trait_snapshot_count += 1
            label = _trait_cluster_label(traits)
            cluster_counts[label] = cluster_counts.get(label, 0) + 1

    _, trait_cluster_entropy_normalized, active_trait_clusters = _entropy_from_weights(
        np.asarray(list(cluster_counts.values()), dtype=float),
        available_count=max(len(cluster_counts), 1),
    )

    return {
        "telemetry_db_size_mb": db_size_mb,
        "feeding_events_total": feeding_events_total,
        "total_resource_energy": total_resource_energy,
        "resource_usage_entropy": resource_entropy,
        "resource_usage_entropy_normalized": resource_entropy_normalized,
        "active_resource_buckets": active_resource_buckets,
        "available_resource_buckets": available_resource_count,
        "competition_pressure_mean": competition_mean,
        "competition_pressure_p95": competition_p95,
        "toxin_damage_per_energy": toxin_damage / max(total_resource_energy, 1e-9),
        "thorn_damage_per_energy": thorn_damage / max(total_resource_energy, 1e-9),
        "trait_snapshot_count": trait_snapshot_count,
        "active_ecological_trait_clusters": active_trait_clusters,
        "ecological_trait_cluster_entropy_normalized": trait_cluster_entropy_normalized,
    }


def _load_proxy_thresholds(path: Path | None) -> dict:
    if path is None:
        return {}
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
        if isinstance(payload, dict):
            return payload
    except Exception:
        pass
    return {}


def _compute_quality_proxies(args: argparse.Namespace,
                             frame: pd.DataFrame,
                             drop_rate: float) -> tuple[dict, list[dict]]:
    thresholds = _load_proxy_thresholds(args.proxy_thresholds)

    near_extinction_cutoff = max(5.0, float(args.min_pop) * 0.1)
    near_extinction_fraction = float((frame["total_population"] <= near_extinction_cutoff).mean())
    population_mean = float(max(1e-6, frame["total_population"].mean()))
    population_std = float(frame["total_population"].std(ddof=0))
    population_volatility = population_std / population_mean

    species_entropy_mean = 0.0
    species_entropy_points = 0
    try:
        species_rollups = load_species_rollups(args.telemetry_dir, run_id=args.preset)
        if not species_rollups.empty and {"sim_time", "population"}.issubset(species_rollups.columns):
            species_entropy_mean, species_entropy_points = _compute_species_entropy(species_rollups)
    except Exception:
        species_entropy_mean = 0.0
        species_entropy_points = 0

    movement_events_total = 0
    movement_signal_rate = 0.0
    try:
        movement_events = maybe_load_events(args.telemetry_dir, run_id=args.preset, allowed_types={"actuation_applied"})
    except Exception:
        movement_events = pd.DataFrame()
    if not movement_events.empty:
        movement_distances: list[float] = []
        for _, record in movement_events.iterrows():
            try:
                fx = float(record.get("force_x", 0.0))
                fz = float(record.get("force_z", 0.0))
            except (TypeError, ValueError):
                continue
            movement_distances.append(float(np.hypot(fx, fz)))
        movement_events_total = len(movement_distances)
        if movement_events_total > 0:
            movement_signal_rate = float(np.mean(np.asarray(movement_distances) > 1e-4))

    proxies = {
        "near_extinction_fraction": near_extinction_fraction,
        "near_extinction_cutoff": near_extinction_cutoff,
        "population_volatility": population_volatility,
        "species_entropy_mean": species_entropy_mean,
        "species_entropy_points": species_entropy_points,
        "event_drop_rate": float(drop_rate),
        "movement_events_total": movement_events_total,
        "movement_signal_rate": movement_signal_rate,
    }
    try:
        proxies.update(_compute_biodiversity_proxies(args))
    except Exception as exc:
        proxies.update(
            {
                "biodiversity_proxy_error": str(exc),
                "telemetry_db_size_mb": 0.0,
                "feeding_events_total": 0,
                "total_resource_energy": 0.0,
                "resource_usage_entropy": 0.0,
                "resource_usage_entropy_normalized": 0.0,
                "active_resource_buckets": 0,
                "available_resource_buckets": 0,
                "competition_pressure_mean": 0.0,
                "competition_pressure_p95": 0.0,
                "toxin_damage_per_energy": 0.0,
                "thorn_damage_per_energy": 0.0,
                "trait_snapshot_count": 0,
                "active_ecological_trait_clusters": 0,
                "ecological_trait_cluster_entropy_normalized": 0.0,
            }
        )

    checks: list[dict] = []
    near_extinction_max = float(thresholds.get("near_extinction_fraction_max", 1.0))
    checks.append({
        "name": "near_extinction_fraction_max",
        "passed": near_extinction_fraction <= near_extinction_max,
        "details": f"value={near_extinction_fraction:.3f}, limit={near_extinction_max:.3f}",
    })

    volatility_max = float(thresholds.get("population_volatility_max", 10.0))
    checks.append({
        "name": "population_volatility_max",
        "passed": population_volatility <= volatility_max,
        "details": f"value={population_volatility:.3f}, limit={volatility_max:.3f}",
    })

    entropy_min = float(thresholds.get("species_entropy_mean_min", -1.0))
    checks.append({
        "name": "species_entropy_mean_min",
        "passed": species_entropy_mean >= entropy_min,
        "details": f"value={species_entropy_mean:.3f}, limit>={entropy_min:.3f}",
    })

    drop_rate_max = float(thresholds.get("event_drop_rate_max", float(args.max_drop_rate)))
    checks.append({
        "name": "event_drop_rate_max",
        "passed": float(drop_rate) <= drop_rate_max,
        "details": f"value={float(drop_rate):.3f}, limit={drop_rate_max:.3f}",
    })

    min_events_for_motion = int(thresholds.get("min_movement_events_for_gate", 50))
    min_signal_rate = float(thresholds.get("movement_signal_rate_min", 0.0))
    if movement_events_total >= min_events_for_motion:
        checks.append({
            "name": "movement_signal_rate_min",
            "passed": movement_signal_rate >= min_signal_rate,
            "details": f"value={movement_signal_rate:.3f}, limit>={min_signal_rate:.3f}, samples={movement_events_total}",
        })
    else:
        checks.append({
            "name": "movement_signal_rate_min",
            "passed": True,
            "details": f"skipped (samples={movement_events_total}, required={min_events_for_motion})",
        })

    min_resource_events = int(thresholds.get("min_resource_events_for_gate", 20))
    feeding_events_total = int(proxies.get("feeding_events_total", 0))
    if feeding_events_total >= min_resource_events:
        resource_bucket_min = int(thresholds.get("active_resource_buckets_min", 0))
        checks.append({
            "name": "active_resource_buckets_min",
            "passed": int(proxies.get("active_resource_buckets", 0)) >= resource_bucket_min,
            "details": (
                f"value={int(proxies.get('active_resource_buckets', 0))}, "
                f"limit>={resource_bucket_min}, samples={feeding_events_total}"
            ),
        })

        resource_entropy_min = float(thresholds.get("resource_usage_entropy_normalized_min", -1.0))
        checks.append({
            "name": "resource_usage_entropy_normalized_min",
            "passed": float(proxies.get("resource_usage_entropy_normalized", 0.0)) >= resource_entropy_min,
            "details": (
                f"value={float(proxies.get('resource_usage_entropy_normalized', 0.0)):.3f}, "
                f"limit>={resource_entropy_min:.3f}, samples={feeding_events_total}"
            ),
        })
    else:
        checks.append({
            "name": "resource_usage_gates",
            "passed": True,
            "details": f"skipped (feeding_events={feeding_events_total}, required={min_resource_events})",
        })

    min_trait_snapshots = int(thresholds.get("min_trait_snapshots_for_gate", 5))
    trait_snapshot_count = int(proxies.get("trait_snapshot_count", 0))
    if trait_snapshot_count >= min_trait_snapshots:
        trait_cluster_min = int(thresholds.get("active_ecological_trait_clusters_min", 0))
        checks.append({
            "name": "active_ecological_trait_clusters_min",
            "passed": int(proxies.get("active_ecological_trait_clusters", 0)) >= trait_cluster_min,
            "details": (
                f"value={int(proxies.get('active_ecological_trait_clusters', 0))}, "
                f"limit>={trait_cluster_min}, samples={trait_snapshot_count}"
            ),
        })
    else:
        checks.append({
            "name": "ecological_trait_cluster_gate",
            "passed": True,
            "details": f"skipped (snapshots={trait_snapshot_count}, required={min_trait_snapshots})",
        })

    db_size_max = thresholds.get("telemetry_db_size_mb_max")
    if db_size_max is not None:
        db_size_max_float = float(db_size_max)
        checks.append({
            "name": "telemetry_db_size_mb_max",
            "passed": float(proxies.get("telemetry_db_size_mb", 0.0)) <= db_size_max_float,
            "details": (
                f"value={float(proxies.get('telemetry_db_size_mb', 0.0)):.2f}MB, "
                f"limit<={db_size_max_float:.2f}MB"
            ),
        })

    return proxies, checks


def main() -> int:
    parser = argparse.ArgumentParser(description="Validate simulation telemetry invariants.")
    parser.add_argument("--telemetry-dir", type=Path, required=True)
    parser.add_argument("--preset", type=str, required=True)
    parser.add_argument("--out-json", type=Path, required=True)
    parser.add_argument("--min-pop", type=float, required=True)
    parser.add_argument("--max-pop", type=float, required=True)
    parser.add_argument("--min-pop-compliance", type=float, default=0.85)
    parser.add_argument("--max-drop-rate", type=float, default=0.95)
    parser.add_argument("--max-soil-mean-nitrogen", type=float, default=100.0)
    parser.add_argument("--proxy-thresholds", type=Path, default=None)
    parser.add_argument("--proxy-json", type=Path, default=None)
    parser.add_argument("--fail-on-proxy-regression", action="store_true")
    args = parser.parse_args()

    results: list[CheckResult] = []

    try:
        frame = load_metrics(args.telemetry_dir, run_id=args.preset)
    except Exception as exc:
        _append(results, "telemetry_database_loads", False, str(exc))
        payload = {
            "preset": args.preset,
            "passed": False,
            "checks": [asdict(r) for r in results],
            "summary": {"reason": "missing_or_invalid_telemetry_database"},
        }
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(payload, indent=2), encoding="utf-8")
        print(f"[invariants] {args.preset}: FAIL (telemetry database load failed)")
        return 2
    _append(results, "telemetry_database_loads", True, f"rows={len(frame)}")

    required_cols = [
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
        "events_dropped",
        "events_written",
        "effective_sampling_rate",
    ]
    missing = [c for c in required_cols if c not in frame.columns]
    _append(results, "required_columns_present", len(missing) == 0, "missing=" + ",".join(missing) if missing else "ok")

    if missing:
        payload = {
            "preset": args.preset,
            "passed": False,
            "checks": [asdict(r) for r in results],
            "summary": {"reason": "missing_columns", "missing": missing},
        }
        args.out_json.parent.mkdir(parents=True, exist_ok=True)
        args.out_json.write_text(json.dumps(payload, indent=2), encoding="utf-8")
        print(f"[invariants] {args.preset}: FAIL (missing columns)")
        return 2

    numeric_cols = [c for c in frame.columns if c not in {"run_id"}]
    finite_ok = all(_is_numeric_series_finite(frame[c]) for c in numeric_cols)
    _append(results, "all_numeric_values_finite", finite_ok, "all finite" if finite_ok else "found NaN/inf")

    monotonic_time = bool(frame["sim_time"].is_monotonic_increasing)
    _append(results, "sim_time_monotonic", monotonic_time, "monotonic increasing" if monotonic_time else "time regression detected")

    non_negative_cols = [
        "total_population",
        "mean_energy",
        "total_feeding_energy",
        "reproduction_rate",
        "death_rate",
        "population_stability_index",
        "rescue_count",
        "cull_count",
        "events_dropped",
        "events_written",
    ]
    non_negative_ok = True
    for col in non_negative_cols:
        if (frame[col] < 0).any():
            non_negative_ok = False
            break
    _append(results, "non_negative_core_metrics", non_negative_ok, "all >= 0" if non_negative_ok else "negative values found")

    soil_mean = pd.to_numeric(frame["soil_mean_nitrogen"], errors="coerce")
    soil_finite = bool(np.isfinite(soil_mean.to_numpy(dtype=float)).all())
    soil_min = float(soil_mean.min()) if len(soil_mean) > 0 else 0.0
    soil_max = float(soil_mean.max()) if len(soil_mean) > 0 else 0.0
    soil_ok = soil_finite and soil_min >= 0.0 and soil_max <= args.max_soil_mean_nitrogen
    _append(
        results,
        "soil_mean_nitrogen_bounded",
        soil_ok,
        f"min={soil_min:.3g}, max={soil_max:.3g}, limit={args.max_soil_mean_nitrogen:.3g}",
    )

    in_window = (frame["total_population"] >= args.min_pop) & (frame["total_population"] <= args.max_pop)
    compliance = float(in_window.mean()) if len(frame) > 0 else 0.0
    compliance_ok = compliance >= args.min_pop_compliance
    _append(
        results,
        "population_window_compliance",
        compliance_ok,
        f"compliance={compliance:.3f}, required>={args.min_pop_compliance:.3f}, window=[{args.min_pop},{args.max_pop}]",
    )

    rescue_monotonic = bool(frame["rescue_count"].is_monotonic_increasing)
    cull_monotonic = bool(frame["cull_count"].is_monotonic_increasing)
    _append(results, "rescue_counter_monotonic", rescue_monotonic, "ok" if rescue_monotonic else "counter decreased")
    _append(results, "cull_counter_monotonic", cull_monotonic, "ok" if cull_monotonic else "counter decreased")

    drop_rate = 0.0
    if frame["events_written"].max() > 0:
        latest_written = float(frame["events_written"].iloc[-1])
        latest_dropped = float(frame["events_dropped"].iloc[-1])
        denom = latest_written + latest_dropped
        drop_rate = (latest_dropped / denom) if denom > 0 else 0.0
    drop_ok = drop_rate <= args.max_drop_rate
    _append(results, "event_drop_rate_bounded", drop_ok, f"drop_rate={drop_rate:.3f}, limit={args.max_drop_rate:.3f}")

    sample_rate_ok = bool(((frame["effective_sampling_rate"] >= 0.0) & (frame["effective_sampling_rate"] <= 1.0)).all())
    _append(results, "effective_sampling_rate_in_unit_interval", sample_rate_ok, "within [0,1]" if sample_rate_ok else "out of bounds")

    proxies, proxy_checks = _compute_quality_proxies(args, frame, drop_rate)
    proxies_passed = all(bool(item.get("passed", False)) for item in proxy_checks)
    if args.fail_on_proxy_regression:
        _append(results,
                "proxy_regression_gate",
                proxies_passed,
                "all proxy thresholds passed" if proxies_passed else "proxy thresholds failed")

    passed = all(item.passed for item in results)
    summary = {
        "rows": int(len(frame)),
        "sim_time_start": float(frame["sim_time"].iloc[0]),
        "sim_time_end": float(frame["sim_time"].iloc[-1]),
        "population_min": float(frame["total_population"].min()),
        "population_max": float(frame["total_population"].max()),
        "population_compliance": compliance,
        "drop_rate": drop_rate,
        "rescues_total": int(frame["rescue_count"].max()),
        "culls_total": int(frame["cull_count"].max()),
        "soil_mean_nitrogen_min": soil_min,
        "soil_mean_nitrogen_max": soil_max,
    }

    payload = {
        "preset": args.preset,
        "passed": passed,
        "checks": [asdict(r) for r in results],
        "summary": summary,
        "proxies": {
            "passed": proxies_passed,
            "values": proxies,
            "checks": proxy_checks,
        },
        "inputs": {
            "min_pop": args.min_pop,
            "max_pop": args.max_pop,
            "min_pop_compliance": args.min_pop_compliance,
            "max_drop_rate": args.max_drop_rate,
            "max_soil_mean_nitrogen": args.max_soil_mean_nitrogen,
        },
    }

    args.out_json.parent.mkdir(parents=True, exist_ok=True)
    args.out_json.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    if args.proxy_json is not None:
        args.proxy_json.parent.mkdir(parents=True, exist_ok=True)
        args.proxy_json.write_text(
            json.dumps(
                {
                    "preset": args.preset,
                    "passed": proxies_passed,
                    "values": proxies,
                    "checks": proxy_checks,
                },
                indent=2,
            ),
            encoding="utf-8",
        )
    print(f"[invariants] {args.preset}: {'PASS' if passed else 'FAIL'}")
    return 0 if passed else 2


if __name__ == "__main__":
    raise SystemExit(main())
