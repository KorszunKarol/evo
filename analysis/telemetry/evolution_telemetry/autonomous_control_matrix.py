#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import shlex
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json
from evolution_telemetry.patch_ecology import analyze


BASE_ENV = {
    "SIM_PRESET": "patch_autonomous_strategy_validation",
    "SIM_TELEMETRY_PROFILE": "forensic",
    "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS": "30",
    "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "1.0",
    "SIM_TELEMETRY_BRAIN_SAMPLE_RATE": "1.0",
    "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE": "0.20",
    "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE": "0.20",
    "EVOL_PATCH_TELEMETRY_INTERVAL_TICKS": "60",
    "EVOL_PATCH_TELEMETRY_TOP_N": "512",
    "EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS": "3",
    "EVOL_LOG_LEVEL": "error",
}

MODE_ENV = {
    "off": {"EVOL_FORAGING_SCAFFOLD": "off"},
    "input_only": {"EVOL_FORAGING_SCAFFOLD": "input_only"},
    "full_override": {"EVOL_FORAGING_SCAFFOLD": "full_override"},
}

VARIANT_ENV = {
    "baseline": {
        "EVOL_PATCH_FOOD_GRADIENT_SENSORS": "0",
        "EVOL_REPRODUCTION_MIN_RECENT_SUCCESSFUL_FEEDS": "0",
        "EVOL_REPRODUCTION_SUCCESSFUL_FEED_WINDOW_TICKS": "0",
    },
    "gradient_recency": {
        "EVOL_PATCH_FOOD_GRADIENT_SENSORS": "1",
        "EVOL_REPRODUCTION_MIN_RECENT_SUCCESSFUL_FEEDS": "1",
        "EVOL_REPRODUCTION_SUCCESSFUL_FEED_WINDOW_TICKS": "1200",
    },
}


def _seed_env(base_seed: int, seed_index: int) -> dict[str, str]:
    seed = base_seed + seed_index * 1009
    return {
        "EVOL_GENOME_SEED": str(seed + 11),
        "EVOL_REPRODUCTION_SEED": str(seed + 23),
        "SIM_TERRAIN_SEED": str(seed + 37),
        "SIM_BIOME_SEED": str(seed + 41),
        "SIM_WATER_SEED": str(seed + 43),
        "SIM_PLANT_SEED": str(seed + 47),
    }


def _prune_database_files(database: Path) -> list[str]:
    deleted: list[str] = []
    for path in (database, database.with_suffix(database.suffix + "-shm"), database.with_suffix(database.suffix + "-wal")):
        if path.exists():
            path.unlink()
            deleted.append(str(path))
    return deleted


def _run_sim(sim_app: Path,
             root: Path,
             run_id: str,
             steps: int,
             env_overrides: dict[str, str],
             *,
             prune_database: bool) -> dict[str, Any]:
    env = dict(os.environ)
    env.update(BASE_ENV)
    env.update(env_overrides)
    env["SIM_OUTPUT_DIR"] = str(root)
    env["SIM_RUN_ID"] = run_id
    env["SIM_STEPS"] = str(steps)

    run_dir = root / run_id
    run_dir.mkdir(parents=True, exist_ok=True)
    log_path = run_dir / "sim.log"
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + " ".join(shlex.quote(part) for part in [str(sim_app)]) + "\n")
        handle.write(json.dumps({k: env[k] for k in sorted(env_overrides | {"SIM_STEPS": str(steps)})}, indent=2))
        handle.write("\n\n")
        handle.flush()
        proc = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)

    report = None
    db_path: Path | None = None
    if proc.returncode == 0:
        db_path = resolve_database_path(run_dir, run_id)
        report = analyze(db_path, write_anomalies=True)
        save_summary_json(run_dir / "patch_ecology_report.json", report)
    pruned_database_files = _prune_database_files(db_path) if prune_database and db_path is not None else []
    return {
        "run_id": run_id,
        "exit_code": int(proc.returncode),
        "wall_time_s": time.monotonic() - start,
        "log": str(log_path),
        "database": str(db_path) if db_path is not None else None,
        "database_pruned": bool(pruned_database_files),
        "pruned_database_files": pruned_database_files,
        "patch_ecology_report": str(run_dir / "patch_ecology_report.json") if report is not None else None,
        "report": report,
    }


def _metric(run: dict[str, Any], section: str, key: str, default: float = 0.0) -> float:
    report = run.get("report") or {}
    value = (report.get(section) or {}).get(key, default)
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def _not_less_than(active_value: float,
                   baseline_value: float,
                   *,
                   relative_slack: float,
                   absolute_slack: float = 0.0) -> bool:
    return active_value + absolute_slack >= baseline_value * (1.0 - relative_slack)


def _not_greater_than(active_value: float,
                      baseline_value: float,
                      *,
                      relative_slack: float,
                      absolute_slack: float = 0.0) -> bool:
    return active_value <= baseline_value * (1.0 + relative_slack) + absolute_slack


def _delta(active: dict[str, Any], baseline: dict[str, Any]) -> dict[str, float]:
    return {
        "patch_gradient_alignment_delta": _metric(active, "behavior_gates", "patch_gradient_alignment_rate")
        - _metric(baseline, "behavior_gates", "patch_gradient_alignment_rate"),
        "eat_to_feed_conversion_delta": _metric(active, "behavior_gates", "eat_to_feed_conversion_10")
        - _metric(baseline, "behavior_gates", "eat_to_feed_conversion_10"),
        "offspring_first_feed_rate_delta": _metric(active, "behavior_gates", "offspring_first_feed_rate")
        - _metric(baseline, "behavior_gates", "offspring_first_feed_rate"),
        "brain_attributed_feed_fraction_delta": _metric(
            active, "behavior_gates", "brain_attributed_feed_fraction"
        )
        - _metric(baseline, "behavior_gates", "brain_attributed_feed_fraction"),
        "brain_attributed_move_fraction_delta": _metric(
            active, "behavior_gates", "brain_attributed_move_fraction"
        )
        - _metric(baseline, "behavior_gates", "brain_attributed_move_fraction"),
        "food_gain_per_meter_delta": _metric(active, "patch_events", "food_gain_per_meter")
        - _metric(baseline, "patch_events", "food_gain_per_meter"),
        "movement_cost_per_food_delta": _metric(active, "patch_events", "movement_cost_per_food")
        - _metric(baseline, "patch_events", "movement_cost_per_food"),
        "mature_offspring_delta": _metric(active, "patch_events", "mature_offspring")
        - _metric(baseline, "patch_events", "mature_offspring"),
    }


def _check_pair(mode: str, active: dict[str, Any], baseline: dict[str, Any], steps: int) -> dict[str, Any]:
    deltas = _delta(active, baseline)
    active_report = active.get("report") or {}
    baseline_report = baseline.get("report") or {}
    behavior = active_report.get("behavior_gates") or {}
    patch_events = active_report.get("patch_events") or {}
    baseline_behavior = baseline_report.get("behavior_gates") or {}
    baseline_patch_events = baseline_report.get("patch_events") or {}
    autonomous_mode = mode in {"off", "input_only"}
    active_conversion = float(behavior.get("eat_to_feed_conversion_10", 0.0))
    baseline_conversion = float(baseline_behavior.get("eat_to_feed_conversion_10", 0.0))
    active_food_gain = float(patch_events.get("food_gain_per_meter", 0.0))
    baseline_food_gain = float(baseline_patch_events.get("food_gain_per_meter", 0.0))
    active_total_food = float(patch_events.get("total_food_energy", 0.0))
    baseline_total_food = float(baseline_patch_events.get("total_food_energy", 0.0))
    active_move_cost = float(patch_events.get("movement_cost_per_food", 0.0))
    baseline_move_cost = float(baseline_patch_events.get("movement_cost_per_food", 0.0))
    active_offspring_first_feed = float(behavior.get("offspring_first_feed_rate", 0.0))
    baseline_offspring_first_feed = float(baseline_behavior.get("offspring_first_feed_rate", 0.0))
    active_brain_feed_fraction = float(behavior.get("brain_attributed_feed_fraction", 0.0))
    active_brain_move_fraction = float(behavior.get("brain_attributed_move_fraction", 0.0))
    final_eat_samples = int(behavior.get("final_eat_samples", 0) or 0)
    movement_command_samples = int(behavior.get("movement_command_samples", 0) or 0)
    active_mature_offspring = float(patch_events.get("mature_offspring", 0.0))
    baseline_mature_offspring = float(baseline_patch_events.get("mature_offspring", 0.0))
    food_payoff_aligned = (
        float(behavior.get("food_payoff_alignment_rate", 0.0))
        > float(behavior.get("food_payoff_anti_alignment_rate", 0.0))
    )
    mature_offspring_stable = (
        baseline_mature_offspring <= 0.0
        or (
            active_mature_offspring >= 1.0
            and _not_less_than(
                active_mature_offspring,
                baseline_mature_offspring,
                relative_slack=0.25,
                absolute_slack=1.0,
            )
        )
    )
    total_food_stable = _not_less_than(active_total_food, baseline_total_food, relative_slack=0.10, absolute_slack=1.0)
    food_gain_not_collapsed = _not_less_than(
        active_food_gain,
        baseline_food_gain,
        relative_slack=0.50,
        absolute_slack=0.05,
    )
    movement_not_severely_worse = _not_greater_than(
        active_move_cost,
        baseline_move_cost,
        relative_slack=1.0,
        absolute_slack=1000.0,
    )
    positive_control_outcome = (
        food_payoff_aligned
        and active_offspring_first_feed >= 0.50
        and mature_offspring_stable
        and _not_less_than(active_total_food, baseline_total_food, relative_slack=0.20, absolute_slack=1.0)
    )
    offspring_cohorts = max(
        int(behavior.get("offspring_births", 0) or 0),
        int(baseline_behavior.get("offspring_births", 0) or 0),
    )
    offspring_first_feed_ok = (
        offspring_cohorts == 0
        or (
            active_offspring_first_feed >= 0.50
            and float(behavior.get("offspring_brain_attributed_first_feed_rate", active_offspring_first_feed)) >= 0.50
            and _not_less_than(
                active_offspring_first_feed,
                baseline_offspring_first_feed,
                relative_slack=0.25,
                absolute_slack=0.05,
            )
        )
    )

    conversion_floor = 0.45 if mode == "full_override" else 0.55
    conversion_ok = active_conversion >= conversion_floor and _not_less_than(
        active_conversion,
        baseline_conversion,
        relative_slack=0.20 if mode == "full_override" else 0.08,
        absolute_slack=0.05 if mode == "full_override" else 0.01,
    )
    brain_autonomy_ok = (
        final_eat_samples >= 20
        and active_brain_feed_fraction >= 0.70
        and (
            movement_command_samples < 20
            or active_brain_move_fraction >= 0.50
        )
    )
    movement_efficiency_ok = _not_greater_than(
        active_move_cost,
        baseline_move_cost,
        relative_slack=0.35,
        absolute_slack=1000.0,
    )
    if mode == "full_override":
        movement_efficiency_ok = movement_efficiency_ok or positive_control_outcome

    autonomous_outcome_ok = conversion_ok and offspring_first_feed_ok and mature_offspring_stable and total_food_stable
    if autonomous_mode:
        movement_efficiency_ok = movement_efficiency_ok or (
            autonomous_outcome_ok
            and food_gain_not_collapsed
            and movement_not_severely_worse
        )

    check_results: dict[str, bool] = {
        "exit_codes_ok": active["exit_code"] == 0 and baseline["exit_code"] == 0,
        "patch_gradient_samples_ok": behavior.get("patch_gradient_samples", 0) >= 50,
        "offspring_first_feed_ok": offspring_first_feed_ok,
        "movement_efficiency_ok": movement_efficiency_ok,
    }
    if autonomous_mode:
        check_results["brain_autonomy_ok"] = brain_autonomy_ok
        check_results["eat_to_feed_conversion_supporting_ok"] = conversion_ok
        check_results["early_gradient_alignment_ok"] = (
            behavior.get("patch_gradient_early_samples", 0) >= 50
            and behavior.get("patch_gradient_early_alignment_rate", 0.0)
            > behavior.get("patch_gradient_early_anti_alignment_rate", 0.0)
        )
        check_results["food_efficiency_or_total_food_ok"] = (
            _not_less_than(active_food_gain, baseline_food_gain, relative_slack=0.10, absolute_slack=0.05)
            or (
                _not_less_than(active_total_food, baseline_total_food, relative_slack=0.05, absolute_slack=1.0)
                and _not_greater_than(active_move_cost, baseline_move_cost, relative_slack=0.05, absolute_slack=1000.0)
            )
            or (autonomous_outcome_ok and food_gain_not_collapsed)
        )
        check_results["autonomous_ecology_outcome_ok"] = autonomous_outcome_ok
        if patch_events.get("eligible_birth_events_for_maturity", 0) >= 5:
            check_results["mature_offspring_when_eligible_ok"] = patch_events.get("mature_offspring", 0) >= 1
    else:
        check_results["eat_to_feed_conversion_ok"] = conversion_ok
        check_results["food_payoff_alignment_ok"] = food_payoff_aligned
        check_results["positive_control_outcome_ok"] = positive_control_outcome
    checks = list(check_results.values())
    return {
        "mode": mode,
        "passed": all(bool(item) for item in checks),
        "checks": checks,
        "check_results": check_results,
        "deltas": deltas,
        "active_behavior": behavior,
    }


def _mean(values: list[float]) -> float:
    return sum(values) / len(values) if values else 0.0


def _run_adaptation_harness(args: argparse.Namespace, root: Path) -> dict[str, Any]:
    out_json = root / "adaptation_summary.json"
    out_md = root / "adaptation_summary.md"
    cmd = [
        sys.executable,
        "-m",
        "evolution_telemetry",
        "adaptation-harness",
        "--sim-app",
        str(args.sim_app),
        "--out-root",
        str(root / "adaptation_harness"),
        "--preset",
        args.adaptation_preset,
        "--evolve-steps",
        str(args.adaptation_evolve_steps),
        "--cold-steps",
        str(args.adaptation_cold_steps),
        "--cohort-size",
        str(args.adaptation_cohort_size),
        "--min-gen-lift",
        str(args.adaptation_min_gen_lift),
        "--min-treatment-lift",
        str(args.adaptation_min_treatment_lift),
        "--out-json",
        str(out_json),
        "--out-md",
        str(out_md),
        "--seeds",
        *[str(args.base_seed + i * 1009) for i in range(args.adaptation_seeds)],
    ]
    env = dict(os.environ)
    env["PYTHONPATH"] = str(Path(__file__).resolve().parents[1])
    log_path = root / "adaptation_harness.log"
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + " ".join(shlex.quote(part) for part in cmd) + "\n\n")
        handle.flush()
        proc = subprocess.run(cmd, stdout=handle, stderr=subprocess.STDOUT, env=env)
    payload = json.loads(out_json.read_text(encoding="utf-8")) if out_json.exists() else {}
    return {
        "exit_code": int(proc.returncode),
        "passed": int(proc.returncode) == 0 and bool(payload.get("passed", False)),
        "adaptation_score": float(payload.get("adaptation_score", 0.0) or 0.0),
        "generation_lift": float(payload.get("generation_lift", 0.0) or 0.0),
        "treatment_lift": float(payload.get("treatment_lift", 0.0) or 0.0),
        "summary": str(out_json),
        "report": str(out_md),
        "log": str(log_path),
    }


def _check_mode_summary(mode: str, pairs: list[dict[str, Any]]) -> dict[str, Any]:
    mode_pairs = [pair for pair in pairs if pair["mode"] == mode]
    if not mode_pairs:
        return {"mode": mode, "passed": False, "checks": {"has_pairs": False}}

    food_gain_deltas = [float(pair["deltas"]["food_gain_per_meter_delta"]) for pair in mode_pairs]
    offspring_first_feed_deltas = [
        float(pair["deltas"]["offspring_first_feed_rate_delta"]) for pair in mode_pairs
    ]
    gradient_alignment_deltas = [
        float(pair["deltas"]["patch_gradient_alignment_delta"]) for pair in mode_pairs
    ]
    brain_feed_fractions = [
        float((pair.get("active_behavior") or {}).get("brain_attributed_feed_fraction", 0.0))
        for pair in mode_pairs
    ]
    brain_move_fractions = [
        float((pair.get("active_behavior") or {}).get("brain_attributed_move_fraction", 0.0))
        for pair in mode_pairs
    ]
    required_positive_seeds = max(1, (len(mode_pairs) + 1) // 2)
    checks = {
        "all_runs_completed": all(
            bool((pair.get("check_results") or {}).get("exit_codes_ok", False)) for pair in mode_pairs
        ),
        "all_pairs_have_patch_gradient_samples": all(
            bool((pair.get("check_results") or {}).get("patch_gradient_samples_ok", False))
            for pair in mode_pairs
        ),
        "mean_patch_gradient_alignment_improved": _mean(gradient_alignment_deltas) >= 0.05,
    }
    if mode in {"off", "input_only"}:
        checks.update({
            "mean_food_gain_per_meter_improved": _mean(food_gain_deltas) > 0.0,
            "food_gain_per_meter_improved_in_seed_majority": (
                sum(1 for delta in food_gain_deltas if delta > 0.0) >= required_positive_seeds
            ),
            "mean_offspring_first_feed_improved": _mean(offspring_first_feed_deltas) > 0.0,
            "no_severe_offspring_first_feed_regression": (
                min(offspring_first_feed_deltas, default=0.0) >= -0.08
            ),
            "mean_brain_attributed_feed_fraction_ok": _mean(brain_feed_fractions) >= 0.70,
            "brain_attributed_feed_ok_in_seed_majority": (
                sum(1 for value in brain_feed_fractions if value >= 0.70) >= required_positive_seeds
            ),
        })
    else:
        checks["positive_control_has_food_payoff_alignment"] = all(
            bool((pair.get("check_results") or {}).get("food_payoff_alignment_ok", False))
            for pair in mode_pairs
        )

    return {
        "mode": mode,
        "passed": all(checks.values()),
        "checks": checks,
        "metrics": {
            "mean_food_gain_per_meter_delta": _mean(food_gain_deltas),
            "mean_offspring_first_feed_rate_delta": _mean(offspring_first_feed_deltas),
            "mean_patch_gradient_alignment_delta": _mean(gradient_alignment_deltas),
            "mean_brain_attributed_feed_fraction": _mean(brain_feed_fractions),
            "mean_brain_attributed_move_fraction": _mean(brain_move_fractions),
            "positive_food_gain_per_meter_seeds": sum(1 for delta in food_gain_deltas if delta > 0.0),
            "positive_offspring_first_feed_seeds": sum(1 for delta in offspring_first_feed_deltas if delta > 0.0),
            "seed_count": len(mode_pairs),
        },
    }


def _write_markdown(path: Path, payload: dict[str, Any]) -> None:
    lines = ["# Autonomous Control Matrix", ""]
    lines.append(f"- Passed: `{payload['passed']}`")
    lines.append(f"- Output: `{payload['output_root']}`")
    lines.append("")
    if payload.get("mode_checks"):
        lines.extend([
            "| Mode | Passed | Failed aggregate checks | Mean brain feed | Mean brain move | Mean food/meter delta | Mean first-feed delta | Mean gradient align delta |",
            "|---|---:|---|---:|---:|---:|---:|---:|",
        ])
        for mode_check in payload["mode_checks"]:
            failed_checks = ", ".join(
                name for name, passed in (mode_check.get("checks") or {}).items() if not passed
            )
            metrics = mode_check.get("metrics") or {}
            lines.append(
                f"| {mode_check['mode']} | {mode_check['passed']} | {failed_checks or '-'} | "
                f"{metrics.get('mean_brain_attributed_feed_fraction', 0.0):.3f} | "
                f"{metrics.get('mean_brain_attributed_move_fraction', 0.0):.3f} | "
                f"{metrics.get('mean_food_gain_per_meter_delta', 0.0):.3f} | "
                f"{metrics.get('mean_offspring_first_feed_rate_delta', 0.0):.3f} | "
                f"{metrics.get('mean_patch_gradient_alignment_delta', 0.0):.3f} |"
            )
        lines.append("")
    lines.extend([
        "| Seed | Mode | Passed | Failed checks | Brain feed | Brain move | Gradient align delta | Eat->feed delta | Offspring first-feed delta | Food/meter delta | Move/food delta | Mature offspring delta |",
        "|---:|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|",
    ])
    for pair in payload["pairs"]:
        d = pair["deltas"]
        failed_checks = ", ".join(
            name for name, passed in (pair.get("check_results") or {}).items() if not passed
        )
        lines.append(
            f"| {pair['seed_index']} | {pair['mode']} | {pair['passed']} | "
            f"{failed_checks or '-'} | "
            f"{(pair.get('active_behavior') or {}).get('brain_attributed_feed_fraction', 0.0):.3f} | "
            f"{(pair.get('active_behavior') or {}).get('brain_attributed_move_fraction', 0.0):.3f} | "
            f"{d['patch_gradient_alignment_delta']:.3f} | {d['eat_to_feed_conversion_delta']:.3f} | "
            f"{d['offspring_first_feed_rate_delta']:.3f} | {d['food_gain_per_meter_delta']:.3f} | "
            f"{d['movement_cost_per_food_delta']:.3f} | {d['mature_offspring_delta']:.3f} |"
        )
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run matched autonomous-control validation.")
    parser.add_argument("--sim-app", type=Path, default=Path("build/linux-release/bin/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/autonomous_control_matrix"))
    parser.add_argument("--steps", type=int, default=3000)
    parser.add_argument("--seeds", type=int, default=3)
    parser.add_argument("--base-seed", type=int, default=4242)
    parser.add_argument("--modes", default="off,input_only,full_override")
    parser.add_argument("--prune-databases", action="store_true", help="Delete telemetry DBs after reports are captured.")
    parser.add_argument("--with-adaptation", action="store_true",
                        help="Run the long cold-transfer adaptation harness and include it in summary.json.")
    parser.add_argument("--adaptation-preset", default="patch_autonomous_strategy_no_scaffold")
    parser.add_argument("--adaptation-evolve-steps", type=int, default=3600)
    parser.add_argument("--adaptation-cold-steps", type=int, default=1800)
    parser.add_argument("--adaptation-seeds", type=int, default=1)
    parser.add_argument("--adaptation-cohort-size", type=int, default=64)
    parser.add_argument("--adaptation-min-gen-lift", type=float, default=0.05)
    parser.add_argument("--adaptation-min-treatment-lift", type=float, default=0.02)
    args = parser.parse_args()

    stamp = dt.datetime.now().strftime("autonomous_control_%Y%m%d_%H%M%S")
    root = args.out_root / stamp
    root.mkdir(parents=True, exist_ok=True)
    selected_modes = [mode.strip() for mode in args.modes.split(",") if mode.strip()]

    runs: list[dict[str, Any]] = []
    pairs: list[dict[str, Any]] = []
    for seed_index in range(args.seeds):
        seed_env = _seed_env(args.base_seed, seed_index)
        for mode in selected_modes:
            if mode not in MODE_ENV:
                raise ValueError(f"unknown mode {mode!r}")
            baseline = _run_sim(
                args.sim_app,
                root,
                f"seed{seed_index}_{mode}_baseline",
                args.steps,
                {**seed_env, **MODE_ENV[mode], **VARIANT_ENV["baseline"]},
                prune_database=args.prune_databases,
            )
            active = _run_sim(
                args.sim_app,
                root,
                f"seed{seed_index}_{mode}_gradient_recency",
                args.steps,
                {**seed_env, **MODE_ENV[mode], **VARIANT_ENV["gradient_recency"]},
                prune_database=args.prune_databases,
            )
            runs.extend([baseline, active])
            pair = _check_pair(mode, active, baseline, args.steps)
            pair["seed_index"] = seed_index
            pair["baseline_run_id"] = baseline["run_id"]
            pair["active_run_id"] = active["run_id"]
            pairs.append(pair)

    mode_checks = [_check_mode_summary(mode, pairs) for mode in selected_modes]
    adaptation_result = _run_adaptation_harness(args, root) if args.with_adaptation else None
    payload = {
        "output_root": str(root),
        "steps": args.steps,
        "seeds": args.seeds,
        "modes": selected_modes,
        "passed": all(check["passed"] for check in mode_checks)
        and (adaptation_result is None or bool(adaptation_result.get("passed", False))),
        "runs": runs,
        "pairs": pairs,
        "mode_checks": mode_checks,
        "adaptation_harness": adaptation_result,
    }
    save_summary_json(root / "summary.json", payload)
    _write_markdown(root / "report.md", payload)
    print(f"[autonomous-control-matrix] wrote {root / 'summary.json'}")
    return 0 if payload["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
