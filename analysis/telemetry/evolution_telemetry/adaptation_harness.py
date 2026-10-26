#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime as dt
import json
import math
import os
import shlex
import sqlite3
import subprocess
import sys
import time
from pathlib import Path
from statistics import fmean
from typing import Any

if __package__ is None or __package__ == "":
    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json

ACTION_SOURCE_BRAIN = 0


def _now_stamp() -> str:
    return dt.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")


def _parse_env(items: list[str]) -> dict[str, str]:
    out: dict[str, str] = {}
    for item in items:
        if "=" not in item:
            raise ValueError(f"--env must be KEY=VALUE, got {item!r}")
        key, value = item.split("=", 1)
        out[key] = value
    return out


def _run_sim(sim_app: Path,
             out_dir: Path,
             run_id: str,
             steps: int,
             extra_env: dict[str, str]) -> dict[str, Any]:
    env = dict(os.environ)
    env.update(extra_env)
    env["SIM_OUTPUT_DIR"] = str(out_dir)
    env["SIM_RUN_ID"] = run_id
    env["SIM_STEPS"] = str(steps)
    env.setdefault("EVOL_LOG_LEVEL", "error")
    env.setdefault("SIM_TELEMETRY_PROFILE", "forensic")
    env.setdefault("SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE", "1")
    env.setdefault("SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE", "1")
    env.setdefault("SIM_TELEMETRY_BRAIN_SAMPLE_RATE", "0.05")
    env.setdefault("SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE", "0.05")
    env.setdefault("SIM_TELEMETRY_FLUSH_INTERVAL_TICKS", "30")

    log_path = out_dir / run_id / "sim.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + shlex.quote(str(sim_app)) + "\n\n")
        handle.flush()
        proc = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)
    return {
        "run_id": run_id,
        "exit_code": int(proc.returncode),
        "wall_time_s": time.monotonic() - started,
        "log": str(log_path),
    }


def _safe_json(raw: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(raw or "{}")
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


def _mean(values: list[float]) -> float:
    return fmean(values) if values else 0.0


def _analyze_cold_run(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        snapshot_rows = conn.execute(
            """
            SELECT tick, entity_id, genome_id, age, payload_json
            FROM entity_snapshots
            WHERE kind='creature'
            ORDER BY tick
            """
        ).fetchall()
        event_rows = conn.execute(
            """
            SELECT type, entity_id, genome_id, payload_json
            FROM events
            WHERE type IN ('feeding_event', 'entity_death', 'actuation_applied')
            ORDER BY tick, id
            """
        ).fetchall()
    finally:
        conn.close()

    max_age_by_entity: dict[int, float] = {}
    genome_by_entity: dict[int, int] = {}
    for row in snapshot_rows:
        entity_id = int(row["entity_id"])
        payload = _safe_json(row["payload_json"])
        genome_id = _as_int(payload.get("genome_id"), 0)
        if genome_id == 0:
            genome_id = _as_int(row["genome_id"], 0)
        if genome_id:
            genome_by_entity.setdefault(entity_id, genome_id)
        max_age_by_entity[entity_id] = max(max_age_by_entity.get(entity_id, 0.0),
                                           _as_float(row["age"]))

    brain_feed_count = 0
    feed_count = 0
    energy_gained = 0.0
    movement_cost = 0.0
    death_lifespans: list[float] = []
    active_entities: set[int] = set(max_age_by_entity)
    for row in event_rows:
        payload = _safe_json(row["payload_json"])
        event_type = str(row["type"])
        entity_id = int(row["entity_id"] or 0)
        if event_type == "feeding_event":
            transferred = max(0.0, _as_float(payload.get("energy_transferred")))
            if transferred <= 0.0:
                continue
            feed_count += 1
            energy_gained += transferred
            if _as_int(payload.get("eat_source"), ACTION_SOURCE_BRAIN) == ACTION_SOURCE_BRAIN:
                brain_feed_count += 1
        elif event_type == "entity_death":
            active_entities.discard(entity_id)
            death_lifespans.append(_as_float(payload.get("age"), max_age_by_entity.get(entity_id, 0.0)))
        elif event_type == "actuation_applied":
            movement_cost += max(0.0, _as_float(payload.get("movement_cost")))

    lifespans = death_lifespans + [max_age_by_entity[e] for e in sorted(active_entities)]
    founder_life_count = max(1, len(max_age_by_entity))
    brain_feeds_per_life = brain_feed_count / float(founder_life_count)
    efficiency = energy_gained / max(1e-6, movement_cost)
    mean_lifespan = _mean(lifespans)
    brain_feed_fraction = brain_feed_count / float(feed_count) if feed_count > 0 else 0.0
    competence_score = (
        mean_lifespan
        * (1.0 + brain_feeds_per_life)
        * (0.5 + min(2.0, efficiency))
        * max(0.0, brain_feed_fraction)
    )

    return {
        "database": str(db_path),
        "founder_life_count": founder_life_count,
        "distinct_genomes": len(set(genome_by_entity.values())),
        "mean_lifespan_s": mean_lifespan,
        "brain_attributed_feeds": brain_feed_count,
        "feeding_events": feed_count,
        "brain_attributed_feed_fraction": brain_feed_fraction,
        "brain_attributed_feeds_per_life": brain_feeds_per_life,
        "energy_gained": energy_gained,
        "movement_cost": movement_cost,
        "energy_efficiency": efficiency,
        "competence_score": competence_score,
    }


def _analyze_source_run(db_path: Path) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    try:
        row = conn.execute(
            """
            SELECT
                COALESCE(MAX(tick), 0),
                COALESCE(MAX(creature_count), 0),
                COALESCE(MAX(births_total), 0),
                COALESCE(MAX(deaths_total), 0),
                COALESCE(MAX(mean_energy), 0.0)
            FROM ticks
            """
        ).fetchone()
    finally:
        conn.close()
    return {
        "database": str(db_path),
        "latest_tick": int(row[0] or 0),
        "max_creature_count": int(row[1] or 0),
        "births_total": int(row[2] or 0),
        "deaths_total": int(row[3] or 0),
        "max_mean_energy": _as_float(row[4]),
    }


def _cohort_run_id(treatment: str, label: str, seed: int) -> str:
    return f"{treatment}_{label}_seed{seed}"


def _cold_run_id(treatment: str, label: str, seed: int) -> str:
    return f"cold_{treatment}_{label}_seed{seed}"


def _write_markdown(path: Path, payload: dict[str, Any]) -> None:
    lines = [
        "# Adaptation Harness",
        "",
        f"- Passed: `{'PASS' if payload['passed'] else 'FAIL'}`",
        f"- Adaptation score: `{payload['adaptation_score']:.6g}`",
        f"- Output: `{payload['out_dir']}`",
        "",
        "| Treatment | Cohort | Seed | Competence | Lifespan | Brain feeds/life | Efficiency | Brain feed frac |",
        "|---|---|---:|---:|---:|---:|---:|---:|",
    ]
    for row in payload["cold_transfer_results"]:
        metrics = row["metrics"]
        lines.append(
            "| {treatment} | {label} | {seed} | {score:.4g} | {life:.3f} | {feeds:.3f} | {eff:.3f} | {frac:.3f} |".format(
                treatment=row["treatment"],
                label=row["cohort_label"],
                seed=row["seed"],
                score=metrics["competence_score"],
                life=metrics["mean_lifespan_s"],
                feeds=metrics["brain_attributed_feeds_per_life"],
                eff=metrics["energy_efficiency"],
                frac=metrics["brain_attributed_feed_fraction"],
            )
        )
    lines.extend(["", "## Checks", ""])
    for check in payload["checks"]:
        lines.append(f"- `{check['name']}`: `{'PASS' if check['passed'] else 'FAIL'}` - {check['details']}")
    path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run cold-transfer adaptation validation.")
    parser.add_argument("--sim-app", type=Path, default=Path("build/bin/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/adaptation_harness"))
    parser.add_argument("--preset", default="patch_autonomous_strategy_no_scaffold")
    parser.add_argument("--evolve-steps", type=int, default=3600)
    parser.add_argument("--cold-steps", type=int, default=1800)
    parser.add_argument("--seeds", type=int, nargs="+", default=[2025])
    parser.add_argument("--cohort-size", type=int, default=64)
    parser.add_argument("--env", action="append", default=[], help="Extra KEY=VALUE simulation env override.")
    parser.add_argument("--min-gen-lift", type=float, default=0.05)
    parser.add_argument("--min-treatment-lift", type=float, default=0.02)
    parser.add_argument("--min-gen-n-brain-feed-fraction", type=float, default=0.50)
    parser.add_argument("--out-json", type=Path, default=None)
    parser.add_argument("--out-md", type=Path, default=None)
    args = parser.parse_args()

    stamp = _now_stamp()
    out_dir = args.out_root / f"adaptation_{stamp}"
    out_dir.mkdir(parents=True, exist_ok=True)
    extra_env = _parse_env(args.env)

    cohort_specs = [
        ("gen0", 0),
        ("gen_mid", max(1, args.evolve_steps // 2)),
        ("gen_n", max(1, args.evolve_steps)),
    ]
    all_runs: list[dict[str, Any]] = []
    cold_results: list[dict[str, Any]] = []
    source_results: list[dict[str, Any]] = []

    for seed in args.seeds:
        for treatment, freeze in (("evolving", False), ("frozen", True)):
            for label, steps in cohort_specs:
                cohort_path = out_dir / "cohorts" / f"{treatment}_{label}_seed{seed}.evgcohort"
                env = {
                    **extra_env,
                    "SIM_PRESET": args.preset,
                    "EVOL_GENOME_SEED": str(seed),
                    "EVOL_REPRODUCTION_SEED": str(seed + 1000003),
                    "EVOL_FREEZE_EVOLUTION": "1" if freeze else "0",
                    "EVOL_EXPORT_ALIVE_GENOME_COHORT": str(cohort_path),
                    "EVOL_EXPORT_ALIVE_GENOME_COHORT_MAX": str(args.cohort_size),
                }
                run_id = _cohort_run_id(treatment, label, seed)
                run_info = _run_sim(args.sim_app, out_dir / "source_runs", run_id, steps, env)
                run_info.update({
                    "treatment": treatment,
                    "cohort_label": label,
                    "seed": seed,
                    "cohort_path": str(cohort_path),
                    "steps": steps,
                })
                all_runs.append(run_info)
                if run_info["exit_code"] != 0:
                    result = {
                        "passed": False,
                        "error": "source_run_failed",
                        "failed_run": run_info,
                        "runs": all_runs,
                        "out_dir": str(out_dir),
                    }
                    if args.out_json:
                        save_summary_json(args.out_json, result)
                    print(json.dumps(result, indent=2, sort_keys=True))
                    return 2
                source_db = resolve_database_path(out_dir / "source_runs" / run_id, run_id)
                source_results.append({
                    "treatment": treatment,
                    "cohort_label": label,
                    "seed": seed,
                    "run_id": run_id,
                    "metrics": _analyze_source_run(source_db),
                })

                cold_env = {
                    **extra_env,
                    "SIM_PRESET": args.preset,
                    "EVOL_IMPORT_GENOME_COHORT": str(cohort_path),
                    "SIM_INITIAL_POPULATION": str(args.cohort_size),
                    "EVOL_GENOME_SEED": str(seed + 424242),
                    "EVOL_REPRODUCTION_SEED": str(seed + 31337),
                    "EVOL_FREEZE_EVOLUTION": "1",
                    "EVOL_FORAGING_SCAFFOLD": "off",
                }
                cold_id = _cold_run_id(treatment, label, seed)
                cold_info = _run_sim(args.sim_app, out_dir / "cold_runs", cold_id, args.cold_steps, cold_env)
                cold_info.update({
                    "treatment": treatment,
                    "cohort_label": label,
                    "seed": seed,
                    "source_cohort": str(cohort_path),
                    "steps": args.cold_steps,
                })
                all_runs.append(cold_info)
                if cold_info["exit_code"] != 0:
                    result = {
                        "passed": False,
                        "error": "cold_transfer_run_failed",
                        "failed_run": cold_info,
                        "runs": all_runs,
                        "out_dir": str(out_dir),
                    }
                    if args.out_json:
                        save_summary_json(args.out_json, result)
                    print(json.dumps(result, indent=2, sort_keys=True))
                    return 2

                db_path = resolve_database_path(out_dir / "cold_runs" / cold_id, cold_id)
                cold_results.append({
                    "treatment": treatment,
                    "cohort_label": label,
                    "seed": seed,
                    "run_id": cold_id,
                    "metrics": _analyze_cold_run(db_path),
                })

    def mean_score(treatment: str, label: str) -> float:
        return _mean([
            float(row["metrics"]["competence_score"])
            for row in cold_results
            if row["treatment"] == treatment and row["cohort_label"] == label
        ])

    evolving_gen0 = mean_score("evolving", "gen0")
    evolving_gen_n = mean_score("evolving", "gen_n")
    frozen_gen_n = mean_score("frozen", "gen_n")
    evolving_gen_n_brain_feed_fraction = _mean([
        float(row["metrics"]["brain_attributed_feed_fraction"])
        for row in cold_results
        if row["treatment"] == "evolving" and row["cohort_label"] == "gen_n"
    ])
    gen_lift = (evolving_gen_n - evolving_gen0) / max(1e-6, abs(evolving_gen0))
    treatment_lift = (evolving_gen_n - frozen_gen_n) / max(1e-6, abs(frozen_gen_n))
    adaptation_score = 0.5 * gen_lift + 0.5 * treatment_lift
    evolving_births = sum(
        int(row["metrics"]["births_total"])
        for row in source_results
        if row["treatment"] == "evolving" and row["cohort_label"] == "gen_n"
    )
    frozen_births = sum(
        int(row["metrics"]["births_total"])
        for row in source_results
        if row["treatment"] == "frozen" and row["cohort_label"] == "gen_n"
    )
    checks = [
        {
            "name": "source_runs_had_evolutionary_opportunity",
            "passed": evolving_births > 0 and frozen_births > 0,
            "details": f"evolving_births={evolving_births} frozen_births={frozen_births}",
        },
        {
            "name": "generation_n_beats_generation_0",
            "passed": gen_lift >= args.min_gen_lift,
            "details": f"lift={gen_lift:.6g} required>={args.min_gen_lift:.6g}",
        },
        {
            "name": "generation_n_retains_brain_attributed_feeding",
            "passed": evolving_gen_n_brain_feed_fraction >= args.min_gen_n_brain_feed_fraction,
            "details": (
                f"brain_feed_fraction={evolving_gen_n_brain_feed_fraction:.6g} "
                f"required>={args.min_gen_n_brain_feed_fraction:.6g}"
            ),
        },
        {
            "name": "evolving_beats_frozen_control",
            "passed": treatment_lift >= args.min_treatment_lift,
            "details": f"lift={treatment_lift:.6g} required>={args.min_treatment_lift:.6g}",
        },
    ]
    result = {
        "passed": all(check["passed"] for check in checks),
        "adaptation_score": adaptation_score,
        "generation_lift": gen_lift,
        "treatment_lift": treatment_lift,
        "mean_scores": {
            "evolving_gen0": evolving_gen0,
            "evolving_gen_n": evolving_gen_n,
            "frozen_gen_n": frozen_gen_n,
            "evolving_gen_n_brain_attributed_feed_fraction": evolving_gen_n_brain_feed_fraction,
        },
        "checks": checks,
        "source_results": source_results,
        "cold_transfer_results": cold_results,
        "runs": all_runs,
        "out_dir": str(out_dir),
        "preset": args.preset,
        "evolve_steps": args.evolve_steps,
        "cold_steps": args.cold_steps,
        "seeds": args.seeds,
    }
    out_json = args.out_json or (out_dir / "adaptation_summary.json")
    out_md = args.out_md or (out_dir / "adaptation_summary.md")
    save_summary_json(out_json, result)
    _write_markdown(out_md, result)
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0 if result["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
