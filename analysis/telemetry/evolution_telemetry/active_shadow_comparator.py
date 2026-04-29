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
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json
from evolution_telemetry.selection_metrics import analyze_selection_run, compare_selection_runs


def _run_sim(sim_app: Path,
             out_dir: Path,
             run_id: str,
             mode: str,
             steps: int,
             extra_env: dict[str, str]) -> tuple[int, float]:
    env = dict(os.environ)
    env.update(extra_env)
    env["EVOL_SELECTION_MODE"] = mode
    env["SIM_OUTPUT_DIR"] = str(out_dir)
    env["SIM_RUN_ID"] = run_id
    env["SIM_STEPS"] = str(steps)
    env.setdefault("SIM_TELEMETRY_PROFILE", "sampled")
    env.setdefault("SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE", "0.10")
    env.setdefault("SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE", "0.10")
    env.setdefault("SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE", "0.04")
    env.setdefault("SIM_TELEMETRY_BRAIN_SAMPLE_RATE", "0.02")
    env.setdefault("SIM_TELEMETRY_FLUSH_INTERVAL_TICKS", "30")
    env.setdefault("EVOL_SELECTION_MIN_AGE", "8")
    env.setdefault("EVOL_SELECTION_MIN_FEEDING_EVENTS", "2")
    env.setdefault("EVOL_SELECTION_OFFSPRING_CREDIT_AGE", "8")

    log_path = out_dir / run_id / "sim.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + shlex.quote(str(sim_app)) + "\n\n")
        handle.flush()
        proc = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)
    return int(proc.returncode), time.monotonic() - start


def main() -> int:
    parser = argparse.ArgumentParser(description="Compare active ecological selection against shadow mode.")
    parser.add_argument("--telemetry-root", type=Path, default=None,
                        help="Existing root containing shadow/ and active/ telemetry runs.")
    parser.add_argument("--shadow-run-id", default="shadow")
    parser.add_argument("--active-run-id", default="active")
    parser.add_argument("--sim-app", type=Path, default=Path("build/bin/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/active_shadow"))
    parser.add_argument("--steps", type=int, default=2400)
    parser.add_argument("--env", action="append", default=[], help="Extra KEY=VALUE simulation env override.")
    parser.add_argument("--min-covariance-lift", type=float, default=0.0)
    parser.add_argument("--allow-no-covariance-lift", action="store_true")
    parser.add_argument("--max-active-founder-share", type=float, default=0.60)
    parser.add_argument("--min-resource-entropy", type=float, default=0.35)
    parser.add_argument("--min-active-resources", type=int, default=5)
    parser.add_argument("--min-trait-clusters", type=int, default=3)
    parser.add_argument("--min-multiplier-mean", type=float, default=0.90)
    parser.add_argument("--max-multiplier-mean", type=float, default=1.10)
    parser.add_argument("--min-multiplier-p05", type=float, default=0.65)
    parser.add_argument("--max-multiplier-p95", type=float, default=1.45)
    parser.add_argument("--min-population-ratio", type=float, default=0.0)
    parser.add_argument("--min-lineage-persistence-ratio", type=float, default=0.0)
    parser.add_argument("--max-resource-entropy-loss", type=float, default=None)
    parser.add_argument("--max-trait-cluster-loss", type=int, default=None)
    parser.add_argument("--out-json", type=Path, default=None)
    args = parser.parse_args()

    telemetry_root = args.telemetry_root
    run_info: dict[str, Any] = {}
    if telemetry_root is None:
        stamp = dt.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
        telemetry_root = args.out_root / f"active_shadow_{stamp}"
        extra_env: dict[str, str] = {}
        for item in args.env:
            if "=" not in item:
                raise ValueError(f"--env must be KEY=VALUE, got {item!r}")
            key, value = item.split("=", 1)
            extra_env[key] = value
        shadow_rc, shadow_wall = _run_sim(
            args.sim_app, telemetry_root, args.shadow_run_id, "shadow", args.steps, extra_env)
        active_rc, active_wall = _run_sim(
            args.sim_app, telemetry_root, args.active_run_id, "active", args.steps, extra_env)
        run_info = {
            "shadow": {"exit_code": shadow_rc, "wall_time_s": shadow_wall},
            "active": {"exit_code": active_rc, "wall_time_s": active_wall},
            "steps": args.steps,
            "telemetry_root": str(telemetry_root),
        }
        if shadow_rc != 0 or active_rc != 0:
            result = {"passed": False, "error": "simulation_failed", "runs": run_info}
            print(json.dumps(result, indent=2, sort_keys=True))
            if args.out_json:
                save_summary_json(args.out_json, result)
            return 2

    shadow_db = resolve_database_path(telemetry_root / args.shadow_run_id, args.shadow_run_id)
    active_db = resolve_database_path(telemetry_root / args.active_run_id, args.active_run_id)
    result = compare_selection_runs(
        analyze_selection_run(shadow_db),
        analyze_selection_run(active_db),
        min_covariance_lift=args.min_covariance_lift,
        max_active_founder_share=args.max_active_founder_share,
        min_resource_entropy=args.min_resource_entropy,
        min_active_resources=args.min_active_resources,
        min_trait_clusters=args.min_trait_clusters,
        min_multiplier_mean=args.min_multiplier_mean,
        max_multiplier_mean=args.max_multiplier_mean,
        min_multiplier_p05=args.min_multiplier_p05,
        max_multiplier_p95=args.max_multiplier_p95,
        min_population_ratio=args.min_population_ratio,
        min_lineage_persistence_ratio=args.min_lineage_persistence_ratio,
        max_resource_entropy_loss=args.max_resource_entropy_loss,
        max_trait_cluster_loss=args.max_trait_cluster_loss,
        allow_no_covariance_lift=args.allow_no_covariance_lift,
    )
    if run_info:
        result["runs"] = run_info

    print(json.dumps(result, indent=2, sort_keys=True))
    if args.out_json:
        save_summary_json(args.out_json, result)
    return 0 if result["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
