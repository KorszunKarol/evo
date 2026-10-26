#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import shlex
import subprocess
import time
from pathlib import Path
from statistics import mean
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json
from evolution_telemetry.selection_metrics import analyze_selection_run, compare_selection_runs


WORLD_PRESETS: dict[str, str] = {
    "default": "default",
    "high_density": "stability_high_density",
    "toxic": "toxic_world",
    "toxic_world": "toxic_world",
    "thorn": "thorn_world",
    "thorn_world": "thorn_world",
    "shoreline": "shoreline_world",
    "shoreline_world": "shoreline_world",
}


BASE_SIM_ENV: dict[str, str] = {
    "SIM_TELEMETRY_PROFILE": "sampled",
    "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "0.10",
    "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE": "0.10",
    "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE": "0.04",
    "SIM_TELEMETRY_BRAIN_SAMPLE_RATE": "0.02",
    "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS": "30",
    "EVOL_SELECTION_MIN_AGE": "8",
    "EVOL_SELECTION_MIN_FEEDING_EVENTS": "2",
    "EVOL_SELECTION_OFFSPRING_CREDIT_AGE": "8",
}


def parse_env_overrides(items: list[str]) -> dict[str, str]:
    overrides: dict[str, str] = {}
    for item in items:
        if "=" not in item:
            raise ValueError(f"--env must be KEY=VALUE, got {item!r}")
        key, value = item.split("=", 1)
        overrides[key] = value
    return overrides


def seed_env(base_seed: int, world_index: int, seed_index: int) -> dict[str, str]:
    seed = base_seed + world_index * 10_000 + seed_index * 101
    return {
        "EVOL_GENOME_SEED": str(seed + 11),
        "EVOL_REPRODUCTION_SEED": str(seed + 23),
        "SIM_TERRAIN_SEED": str(seed + 37),
        "SIM_BIOME_SEED": str(seed + 41),
        "SIM_WATER_SEED": str(seed + 43),
        "SIM_PLANT_SEED": str(seed + 47),
    }


def run_sim(
    sim_app: Path,
    pair_dir: Path,
    run_id: str,
    mode: str,
    steps: int,
    env_overrides: dict[str, str],
) -> dict[str, Any]:
    env = dict(os.environ)
    env.update(BASE_SIM_ENV)
    env.update(env_overrides)
    env["EVOL_SELECTION_MODE"] = mode
    env["SIM_OUTPUT_DIR"] = str(pair_dir)
    env["SIM_RUN_ID"] = run_id
    env["SIM_STEPS"] = str(steps)

    log_path = pair_dir / run_id / "sim.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + shlex.quote(str(sim_app)) + "\n\n")
        handle.flush()
        proc = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)
    return {
        "exit_code": int(proc.returncode),
        "wall_time_s": time.monotonic() - start,
        "log": str(log_path),
    }


def run_pair(
    *,
    sim_app: Path,
    root: Path,
    world: str,
    world_index: int,
    seed_index: int,
    base_seed: int,
    steps: int,
    extra_env: dict[str, str],
    thresholds: dict[str, Any],
) -> dict[str, Any]:
    preset = WORLD_PRESETS[world]
    pair_dir = root / world / f"seed_{seed_index}"
    env = {
        **seed_env(base_seed, world_index, seed_index),
        **extra_env,
        "SIM_PRESET": preset,
    }
    shadow_run = run_sim(sim_app, pair_dir, "shadow", "shadow", steps, env)
    active_run = run_sim(sim_app, pair_dir, "active", "active", steps, env)
    runs = {
        "shadow": shadow_run,
        "active": active_run,
        "steps": steps,
        "world": world,
        "preset": preset,
        "seed_index": seed_index,
        "telemetry_root": str(pair_dir),
    }
    if shadow_run["exit_code"] != 0 or active_run["exit_code"] != 0:
        return {
            "world": world,
            "seed_index": seed_index,
            "passed": False,
            "safety_passed": False,
            "error": "simulation_failed",
            "runs": runs,
        }

    shadow_db = resolve_database_path(pair_dir / "shadow", "shadow")
    active_db = resolve_database_path(pair_dir / "active", "active")
    result = compare_selection_runs(
        analyze_selection_run(shadow_db),
        analyze_selection_run(active_db),
        **thresholds,
    )
    result.update({
        "world": world,
        "preset": preset,
        "seed_index": seed_index,
        "runs": runs,
    })
    result["safety_passed"] = all(
        bool(check["passed"])
        for check in result["checks"]
        if check["name"] not in OUTCOME_LIFT_CHECKS
    )
    return result


OUTCOME_LIFT_CHECKS = {
    "trait_environment_covariance_lift",
    "mature_lineage_lift_floor",
    "resource_niche_entropy_lift_floor",
}


def aggregate_results(pairs: list[dict[str, Any]],
                      min_positive_covariance_fraction: float,
                      min_mean_mature_lineage_lift: float,
                      min_mean_resource_niche_entropy_lift: float) -> dict[str, Any]:
    completed = [pair for pair in pairs if "error" not in pair]
    for pair in completed:
        checks = pair.get("checks", [])
        pair["safety_passed"] = all(
            bool(check["passed"])
            for check in checks
            if check.get("name") not in OUTCOME_LIFT_CHECKS
        )
    safety_failed = [
        pair for pair in completed
        if not bool(pair.get("safety_passed", False))
    ]
    positive_covariance = [
        pair for pair in completed
        if float(pair.get("covariance_lift", 0.0)) > 0.0
    ]
    positive_fraction = (
        len(positive_covariance) / float(len(completed))
        if completed else 0.0
    )
    covariance_lifts = [float(pair.get("covariance_lift", 0.0)) for pair in completed]
    mature_lineage_lifts = [float(pair.get("mature_lineage_delta", 0.0)) for pair in completed]
    resource_niche_entropy_lifts = [
        float(pair.get("resource_niche_entropy_delta", 0.0)) for pair in completed
    ]
    mature_founder_entropy_lifts = [
        float(pair.get("mature_founder_entropy_delta", 0.0)) for pair in completed
    ]
    safety_passed = not safety_failed and len(completed) == len(pairs)
    covariance_passed = positive_fraction >= min_positive_covariance_fraction
    mean_mature_lineage_lift = mean(mature_lineage_lifts) if mature_lineage_lifts else 0.0
    mean_resource_niche_entropy_lift = (
        mean(resource_niche_entropy_lifts) if resource_niche_entropy_lifts else 0.0
    )
    mature_lineage_lift_passed = mean_mature_lineage_lift >= min_mean_mature_lineage_lift
    resource_niche_lift_passed = (
        mean_resource_niche_entropy_lift >= min_mean_resource_niche_entropy_lift
    )
    if not completed:
        verdict = "inconclusive"
    elif not safety_passed:
        verdict = "unsafe"
    elif (
        covariance_passed
        and mature_lineage_lift_passed
        and resource_niche_lift_passed
        and min_positive_covariance_fraction > 0.0
    ):
        verdict = "beneficial"
    else:
        verdict = "neutral_safe"

    by_world: dict[str, dict[str, Any]] = {}
    for pair in pairs:
        world = str(pair["world"])
        summary = by_world.setdefault(world, {
            "pairs": 0,
            "safety_passed": 0,
            "positive_covariance_lift": 0,
            "covariance_lifts": [],
            "mature_lineage_lifts": [],
            "resource_niche_entropy_lifts": [],
            "mature_founder_entropy_lifts": [],
        })
        summary["pairs"] += 1
        summary["safety_passed"] += 1 if bool(pair.get("safety_passed", False)) else 0
        summary["positive_covariance_lift"] += 1 if float(pair.get("covariance_lift", 0.0)) > 0.0 else 0
        if "error" not in pair:
            summary["covariance_lifts"].append(float(pair.get("covariance_lift", 0.0)))
            summary["mature_lineage_lifts"].append(float(pair.get("mature_lineage_delta", 0.0)))
            summary["resource_niche_entropy_lifts"].append(float(pair.get("resource_niche_entropy_delta", 0.0)))
            summary["mature_founder_entropy_lifts"].append(float(pair.get("mature_founder_entropy_delta", 0.0)))
    for summary in by_world.values():
        lifts = summary["covariance_lifts"]
        summary["mean_covariance_lift"] = mean(lifts) if lifts else 0.0
        summary["mean_mature_lineage_lift"] = (
            mean(summary["mature_lineage_lifts"]) if summary["mature_lineage_lifts"] else 0.0
        )
        summary["mean_resource_niche_entropy_lift"] = (
            mean(summary["resource_niche_entropy_lifts"])
            if summary["resource_niche_entropy_lifts"]
            else 0.0
        )
        summary["mean_mature_founder_entropy_lift"] = (
            mean(summary["mature_founder_entropy_lifts"])
            if summary["mature_founder_entropy_lifts"]
            else 0.0
        )

    return {
        "passed": (
            safety_passed
            and covariance_passed
            and mature_lineage_lift_passed
            and resource_niche_lift_passed
        ),
        "verdict": verdict,
        "pairs_total": len(pairs),
        "pairs_completed": len(completed),
        "pairs_safety_failed": len(safety_failed),
        "positive_covariance_lift_count": len(positive_covariance),
        "positive_covariance_lift_fraction": positive_fraction,
        "min_positive_covariance_lift_fraction": min_positive_covariance_fraction,
        "mature_lineage_lift_passed": mature_lineage_lift_passed,
        "min_mean_mature_lineage_lift": min_mean_mature_lineage_lift,
        "resource_niche_entropy_lift_passed": resource_niche_lift_passed,
        "min_mean_resource_niche_entropy_lift": min_mean_resource_niche_entropy_lift,
        "mean_covariance_lift": mean(covariance_lifts) if covariance_lifts else 0.0,
        "mean_mature_lineage_lift": mean_mature_lineage_lift,
        "mean_resource_niche_entropy_lift": mean_resource_niche_entropy_lift,
        "mean_mature_founder_entropy_lift": (
            mean(mature_founder_entropy_lifts) if mature_founder_entropy_lifts else 0.0
        ),
        "by_world": by_world,
    }


def write_result(
    *,
    path: Path | None,
    root: Path,
    worlds: list[str],
    seeds: int,
    steps: int,
    thresholds: dict[str, Any],
    pairs: list[dict[str, Any]],
    min_positive_covariance_fraction: float,
    min_mean_mature_lineage_lift: float,
    min_mean_resource_niche_entropy_lift: float,
    world_index_offset: int,
) -> dict[str, Any]:
    aggregate = aggregate_results(
        pairs,
        min_positive_covariance_fraction,
        min_mean_mature_lineage_lift,
        min_mean_resource_niche_entropy_lift,
    )
    result = {
        **aggregate,
        "root": str(root),
        "worlds": worlds,
        "seeds": seeds,
        "steps": steps,
        "thresholds": thresholds,
        "world_index_offset": world_index_offset,
        "pairs": pairs,
    }
    save_summary_json(path if path else root / "selection_matrix_summary.json", result)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run a replicated Active-vs-Shadow ecological selection matrix."
    )
    parser.add_argument("--sim-app", type=Path, default=Path("build/bin/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/selection_matrix"))
    parser.add_argument("--steps", type=int, default=10_000)
    parser.add_argument("--seeds", type=int, default=3)
    parser.add_argument("--base-seed", type=int, default=20260424)
    parser.add_argument("--worlds", nargs="+", default=["default", "high_density", "toxic", "thorn", "shoreline"])
    parser.add_argument(
        "--world-index-offset",
        type=int,
        default=0,
        help="Offset used for seed derivation when running a slice of the full world matrix.",
    )
    parser.add_argument("--env", action="append", default=[], help="Extra KEY=VALUE simulation env override.")
    parser.add_argument("--smoke", action="store_true", help="Run one short relaxed default-world plumbing check.")
    parser.add_argument(
        "--calibration",
        action="store_true",
        help="Run a cheap strict tuning matrix on representative failure worlds.",
    )
    parser.add_argument("--min-positive-covariance-fraction", type=float, default=0.30)
    parser.add_argument("--min-mean-mature-lineage-lift", type=float, default=0.0)
    parser.add_argument("--min-mean-resource-niche-entropy-lift", type=float, default=0.0)
    parser.add_argument("--min-covariance-lift", type=float, default=0.0)
    parser.add_argument("--allow-no-covariance-lift", action="store_true")
    parser.add_argument("--max-active-founder-share", type=float, default=0.35)
    parser.add_argument("--min-resource-entropy", type=float, default=0.0)
    parser.add_argument("--min-active-resources", type=int, default=1)
    parser.add_argument("--min-trait-clusters", type=int, default=2)
    parser.add_argument("--min-multiplier-mean", type=float, default=0.90)
    parser.add_argument("--max-multiplier-mean", type=float, default=1.10)
    parser.add_argument("--min-multiplier-p05", type=float, default=0.75)
    parser.add_argument("--max-multiplier-p95", type=float, default=1.35)
    parser.add_argument("--min-population-ratio", type=float, default=0.75)
    parser.add_argument("--min-lineage-persistence-ratio", type=float, default=0.55)
    parser.add_argument("--max-resource-entropy-loss", type=float, default=0.15)
    parser.add_argument("--max-trait-cluster-loss", type=int, default=2)
    parser.add_argument("--min-mature-lineage-lift", type=int, default=0)
    parser.add_argument("--min-resource-niche-entropy-lift", type=float, default=-1.0)
    parser.add_argument("--out-json", type=Path, default=None)
    parser.add_argument(
        "--checkpoint-each-pair",
        action="store_true",
        help="Write the current aggregate after every pair so interrupted long runs remain usable.",
    )
    args = parser.parse_args()

    worlds = args.worlds
    seeds = args.seeds
    steps = args.steps
    min_positive_covariance_fraction = args.min_positive_covariance_fraction
    thresholds = {
        "min_covariance_lift": args.min_covariance_lift,
        "max_active_founder_share": args.max_active_founder_share,
        "min_resource_entropy": args.min_resource_entropy,
        "min_active_resources": args.min_active_resources,
        "min_trait_clusters": args.min_trait_clusters,
        "min_multiplier_mean": args.min_multiplier_mean,
        "max_multiplier_mean": args.max_multiplier_mean,
        "min_multiplier_p05": args.min_multiplier_p05,
        "max_multiplier_p95": args.max_multiplier_p95,
        "min_population_ratio": args.min_population_ratio,
        "min_lineage_persistence_ratio": args.min_lineage_persistence_ratio,
        "max_resource_entropy_loss": args.max_resource_entropy_loss,
        "max_trait_cluster_loss": args.max_trait_cluster_loss,
        "min_mature_lineage_lift": args.min_mature_lineage_lift,
        "min_resource_niche_entropy_lift": args.min_resource_niche_entropy_lift,
        "allow_no_covariance_lift": args.allow_no_covariance_lift,
    }
    if args.smoke:
        worlds = ["default"]
        seeds = 1
        steps = min(900, steps)
        min_positive_covariance_fraction = 0.0
        thresholds.update({
            "allow_no_covariance_lift": True,
            "max_active_founder_share": 1.0,
            "min_trait_clusters": 1,
            "min_multiplier_p05": 0.0,
            "max_multiplier_p95": 2.0,
            "min_population_ratio": 0.0,
            "min_lineage_persistence_ratio": 0.0,
            "max_resource_entropy_loss": None,
            "max_trait_cluster_loss": None,
            "min_mature_lineage_lift": -1_000_000,
            "min_resource_niche_entropy_lift": -1.0,
        })
    elif args.calibration:
        worlds = ["default", "toxic", "shoreline"]
        seeds = 1
        steps = min(2_400, steps)
        min_positive_covariance_fraction = 0.34

    unknown = [world for world in worlds if world not in WORLD_PRESETS]
    if unknown:
        raise ValueError(f"Unknown world(s): {', '.join(unknown)}")

    stamp = dt.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
    root = args.out_root / f"selection_matrix_{stamp}"
    extra_env = parse_env_overrides(args.env)
    pairs: list[dict[str, Any]] = []
    for world_index, world in enumerate(worlds):
        for seed_index in range(seeds):
            print(f"[selection-matrix] world={world} seed={seed_index} steps={steps}", flush=True)
            pairs.append(run_pair(
                sim_app=args.sim_app,
                root=root,
                world=world,
                world_index=args.world_index_offset + world_index,
                seed_index=seed_index,
                base_seed=args.base_seed,
                steps=steps,
                extra_env=extra_env,
                thresholds=thresholds,
            ))
            if args.checkpoint_each_pair:
                write_result(
                    path=args.out_json,
                    root=root,
                    worlds=worlds,
                    seeds=seeds,
            steps=steps,
            thresholds=thresholds,
            pairs=pairs,
            min_positive_covariance_fraction=min_positive_covariance_fraction,
            min_mean_mature_lineage_lift=args.min_mean_mature_lineage_lift,
            min_mean_resource_niche_entropy_lift=args.min_mean_resource_niche_entropy_lift,
            world_index_offset=args.world_index_offset,
        )

    result = write_result(
        path=args.out_json,
        root=root,
        worlds=worlds,
        seeds=seeds,
        steps=steps,
        thresholds=thresholds,
        pairs=pairs,
        min_positive_covariance_fraction=min_positive_covariance_fraction,
        min_mean_mature_lineage_lift=args.min_mean_mature_lineage_lift,
        min_mean_resource_niche_entropy_lift=args.min_mean_resource_niche_entropy_lift,
        world_index_offset=args.world_index_offset,
    )
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0 if result["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
