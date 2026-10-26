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
from evolution_telemetry.patch_ecology import analyze


BASE_ENV = {
    "SIM_TELEMETRY_PROFILE": "sampled",
    "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "0.25",
    "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE": "0.05",
    "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE": "0.04",
    "SIM_TELEMETRY_BRAIN_SAMPLE_RATE": "0.04",
    "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS": "60",
    "EVOL_PATCH_ECOLOGY": "1",
    "EVOL_PATCH_TELEMETRY_INTERVAL_TICKS": "180",
    "EVOL_PATCH_TELEMETRY_TOP_N": "64",
}


FULL_GATE_DEFAULTS = {
    "0": {"seeds": 5, "steps": 1800},
    "1": {"seeds": 5, "steps": 3600},
    "2": {"seeds": 5, "steps": 7200},
    "3": {"seeds": 10, "steps": 7200},
    "4": {"seeds": 5, "steps": 3600},
    "5": {"seeds": 5, "steps": 3600},
}

QUICK_GATE_DEFAULTS = {
    "0": {"seeds": 1, "steps": 900},
    "1": {"seeds": 1, "steps": 1200},
    "2": {"seeds": 1, "steps": 1800},
    "3": {"seeds": 2, "steps": 1800},
    "4": {"seeds": 1, "steps": 1200},
    "5": {"seeds": 1, "steps": 3600},
}

ABLATION_PRESETS = {
    "no_depletion": "patch_no_depletion",
    "no_recovery_lag": "patch_no_recovery_lag",
    "no_succession_stage": "patch_no_succession_stage",
    "no_corpse_nutrients": "patch_no_corpse_nutrients",
    "no_patch_sensors": "patch_no_patch_sensors",
    "no_personal_patch_memory": "patch_no_personal_patch_memory",
    "no_plant_defense_costs": "patch_no_plant_defense_costs",
    "no_reproduction_density_gate": "patch_no_reproduction_density_gate",
}


def seed_env(base_seed: int, seed_index: int) -> dict[str, str]:
    seed = base_seed + seed_index * 1009
    return {
        "EVOL_GENOME_SEED": str(seed + 11),
        "EVOL_REPRODUCTION_SEED": str(seed + 23),
        "SIM_TERRAIN_SEED": str(seed + 37),
        "SIM_BIOME_SEED": str(seed + 41),
        "SIM_WATER_SEED": str(seed + 43),
        "SIM_PLANT_SEED": str(seed + 47),
    }


def run_sim(sim_app: Path, root: Path, run_id: str, steps: int, env_overrides: dict[str, str]) -> dict[str, Any]:
    env = dict(os.environ)
    env.update(BASE_ENV)
    env.update(env_overrides)
    env["SIM_OUTPUT_DIR"] = str(root)
    env["SIM_RUN_ID"] = run_id
    env["SIM_STEPS"] = str(steps)
    log_path = root / run_id / "sim.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + " ".join(shlex.quote(part) for part in [str(sim_app)]) + "\n")
        handle.write(json.dumps({k: env[k] for k in sorted(env_overrides | {"SIM_STEPS": str(steps)})}, indent=2))
        handle.write("\n\n")
        handle.flush()
        proc = subprocess.run([str(sim_app)], stdout=handle, stderr=subprocess.STDOUT, env=env)
    db_path = None
    report = None
    if proc.returncode == 0:
        db_path = resolve_database_path(root / run_id, run_id)
        report = analyze(db_path, write_anomalies=True)
    return {
        "run_id": run_id,
        "exit_code": int(proc.returncode),
        "wall_time_s": time.monotonic() - start,
        "log": str(log_path),
        "database": str(db_path) if db_path else None,
        "report": report,
    }


def check(cond: bool, name: str, details: dict[str, Any] | None = None) -> dict[str, Any]:
    return {"name": name, "passed": bool(cond), "details": details or {}}


def gate_passed(checks: list[dict[str, Any]], min_passes: int | None = None) -> bool:
    passed = sum(1 for item in checks if item["passed"])
    return passed >= (len(checks) if min_passes is None else min_passes)


def gate0(sim_app: Path, root: Path, seeds: int, steps: int, base_seed: int) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []
    runs: list[dict[str, Any]] = []
    for seed_index in range(seeds):
        env = {**seed_env(base_seed, seed_index), "SIM_PRESET": "patch_succession_microcosm"}
        a = run_sim(sim_app, root / "gate0_replay", f"seed_{seed_index}_a", steps, env)
        b = run_sim(sim_app, root / "gate0_replay", f"seed_{seed_index}_b", steps, env)
        runs.extend([a, b])
        same_hash = (
            a["exit_code"] == 0
            and b["exit_code"] == 0
            and a["report"]["canonical_hash"]["hash"] == b["report"]["canonical_hash"]["hash"]
        )
        timing_ok = a["exit_code"] == 0 and all(
            a["report"]["system_timings"].get(name, {}).get("p95_ms", 999.0) <= limit
            for name, limit in {"patch_resources": 0.5, "patch_impact_resolve": 0.3}.items()
        )
        checks.append(check(same_hash, f"seed_{seed_index}_deterministic_replay"))
        checks.append(check(timing_ok, f"seed_{seed_index}_patch_timing_budget"))
    return {"gate": "0", "name": "deterministic_replay", "passed": gate_passed(checks), "checks": checks, "runs": runs}


def gate1(sim_app: Path, root: Path, seeds: int, steps: int, base_seed: int) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []
    runs: list[dict[str, Any]] = []
    for seed_index in range(seeds):
        run = run_sim(
            sim_app,
            root / "gate1_causal",
            f"seed_{seed_index}",
            steps,
            {**seed_env(base_seed, seed_index), "SIM_PRESET": "patch_overgraze_recovery"},
        )
        runs.append(run)
        report = run.get("report") or {}
        snap = report.get("patch_snapshots", {})
        lag = report.get("lag_signals", {}).get("grazing_regrowth_lag", {})
        checks.append(check(run["exit_code"] == 0 and snap.get("turnover", {}).get("stage_changed_patch_share", 0.0) > 0.0, f"seed_{seed_index}_stage_changes"))
        checks.append(check((lag.get("sample_pairs") or 0) > 0, f"seed_{seed_index}_lag_pairs_present"))
        checks.append(check(report.get("passed", False), f"seed_{seed_index}_single_run_degeneracy"))
    return {"gate": "1", "name": "causal_mechanics", "passed": gate_passed(checks), "checks": checks, "runs": runs}


def _paired_delta(on: dict[str, Any], off: dict[str, Any]) -> dict[str, float]:
    on_r = on.get("report") or {}
    off_r = off.get("report") or {}
    return {
        "patch_entropy_delta": on_r.get("patch_events", {}).get("patch_use_entropy", {}).get("normalized", 0.0)
        - off_r.get("patch_events", {}).get("patch_use_entropy", {}).get("normalized", 0.0),
        "resource_entropy_delta": on_r.get("patch_events", {}).get("resource_use_entropy", {}).get("normalized", 0.0)
        - off_r.get("patch_events", {}).get("resource_use_entropy", {}).get("normalized", 0.0),
        "mature_offspring_delta": on_r.get("patch_events", {}).get("mature_offspring", 0)
        - off_r.get("patch_events", {}).get("mature_offspring", 0),
        "biomass_fraction_delta": on_r.get("patch_snapshots", {}).get("plant_biomass_final_capacity_fraction", 0.0)
        - off_r.get("patch_snapshots", {}).get("plant_biomass_final_capacity_fraction", 0.0),
    }


def _patch_gradient_alignment_ok(report: dict[str, Any],
                                 *,
                                 min_samples: int = 50,
                                 min_margin: float = 0.02) -> tuple[bool, dict[str, Any]]:
    behavior = report.get("behavior_gates") or {}
    samples = int(behavior.get("patch_gradient_samples", 0) or 0)
    align = float(behavior.get("patch_gradient_alignment_rate", 0.0) or 0.0)
    anti = float(behavior.get("patch_gradient_anti_alignment_rate", 0.0) or 0.0)
    critical_codes = {
        str(alarm.get("code", ""))
        for alarm in report.get("degeneracy_alarms", [])
        if str(alarm.get("severity", "")) == "critical"
    }
    ok = (
        samples >= min_samples
        and align >= anti + min_margin
        and "patch_gradient_movement_unaligned" not in critical_codes
        and "patch_gradient_signal_missing" not in critical_codes
    )
    return ok, {
        "samples": samples,
        "alignment_rate": align,
        "anti_alignment_rate": anti,
        "min_samples": min_samples,
        "min_margin": min_margin,
        "critical_codes": sorted(critical_codes),
    }


def gate2_or_3(sim_app: Path, root: Path, gate: str, seeds: int, steps: int, base_seed: int) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []
    runs: list[dict[str, Any]] = []
    preset = "patch_mosaic_validation" if gate == "3" else "patch_succession_microcosm"
    for seed_index in range(seeds):
        env = {**seed_env(base_seed, seed_index), "SIM_PRESET": preset}
        shadow = run_sim(sim_app, root / f"gate{gate}_paired", f"seed_{seed_index}_shadow", steps, {**env, "EVOL_PATCH_ECOLOGY_EFFECTS": "0"})
        full = run_sim(sim_app, root / f"gate{gate}_paired", f"seed_{seed_index}_full", steps, {**env, "EVOL_PATCH_ECOLOGY_EFFECTS": "1"})
        runs.extend([shadow, full])
        delta = _paired_delta(full, shadow)
        checks.append(check(shadow["exit_code"] == 0 and full["exit_code"] == 0, f"seed_{seed_index}_pair_completed"))
        checks.append(check(any(abs(v) > 1e-6 for v in delta.values()), f"seed_{seed_index}_matched_divergence", delta))
        gradient_ok, gradient_details = _patch_gradient_alignment_ok(full.get("report") or {})
        checks.append(check(gradient_ok, f"seed_{seed_index}_per_run_patch_gradient_alignment", gradient_details))
        if gate == "3":
            checks.append(check(full.get("report", {}).get("patch_snapshots", {}).get("plant_biomass_final_capacity_fraction", 0.0) > 0.35, f"seed_{seed_index}_biomass_sustained"))
            checks.append(check(full.get("report", {}).get("patch_events", {}).get("top_founder_share", 1.0) < 0.70, f"seed_{seed_index}_founder_not_monoculture"))
    name = "biodiversity_sustainability" if gate == "3" else "matched_on_shadow"
    return {"gate": gate, "name": name, "passed": gate_passed(checks), "checks": checks, "runs": runs}


def gate4(sim_app: Path, root: Path, seeds: int, steps: int, base_seed: int) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []
    runs: list[dict[str, Any]] = []
    for seed_index in range(seeds):
        env = {**seed_env(base_seed, seed_index), "SIM_PRESET": "uniform_resource_negative_control", "EVOL_PATCH_ECOLOGY": "1"}
        shadow = run_sim(sim_app, root / "gate4_negative", f"seed_{seed_index}_shadow", steps, {**env, "EVOL_PATCH_ECOLOGY_EFFECTS": "0"})
        full = run_sim(sim_app, root / "gate4_negative", f"seed_{seed_index}_full", steps, {**env, "EVOL_PATCH_ECOLOGY_EFFECTS": "1"})
        runs.extend([shadow, full])
        delta = _paired_delta(full, shadow)
        checks.append(check(shadow["exit_code"] == 0 and full["exit_code"] == 0, f"seed_{seed_index}_negative_pair_completed"))
        checks.append(check(abs(delta["mature_offspring_delta"]) <= max(3, 0.1 * max(1, full.get("report", {}).get("patch_events", {}).get("mature_offspring", 0))), f"seed_{seed_index}_negative_maturity_neutral", delta))
    return {"gate": "4", "name": "negative_controls", "passed": gate_passed(checks), "checks": checks, "runs": runs}


def gate5(sim_app: Path, root: Path, seeds: int, steps: int, base_seed: int) -> dict[str, Any]:
    checks: list[dict[str, Any]] = []
    runs: list[dict[str, Any]] = []
    for seed_index in range(seeds):
        base_env = {**seed_env(base_seed, seed_index), "SIM_PRESET": "patch_mosaic_validation"}
        full = run_sim(sim_app, root / "gate5_ablations", f"seed_{seed_index}_full", steps, base_env)
        runs.append(full)
        full_hash = (full.get("report") or {}).get("canonical_hash", {}).get("hash")
        for name, preset in ABLATION_PRESETS.items():
            ablated = run_sim(
                sim_app,
                root / "gate5_ablations",
                f"seed_{seed_index}_{name}",
                steps,
                {**seed_env(base_seed, seed_index), "SIM_PRESET": preset},
            )
            runs.append(ablated)
            ab_hash = (ablated.get("report") or {}).get("canonical_hash", {}).get("hash")
            checks.append(check(ablated["exit_code"] == 0, f"seed_{seed_index}_{name}_completed"))
            checks.append(check(bool(full_hash and ab_hash and full_hash != ab_hash), f"seed_{seed_index}_{name}_signature_changed"))
    return {"gate": "5", "name": "ablations", "passed": gate_passed(checks), "checks": checks, "runs": runs}


def write_markdown(path: Path, payload: dict[str, Any]) -> None:
    lines = ["# Patch Ecology Validation Matrix", ""]
    lines.append(f"- Passed: `{payload['passed']}`")
    lines.append(f"- Output: `{payload['output_root']}`")
    lines.append("")
    lines.extend(["| Gate | Name | Passed | Checks |", "|---|---|---:|---:|"])
    for gate in payload["gates"]:
        lines.append(
            f"| {gate['gate']} | {gate['name']} | {gate['passed']} | "
            f"{sum(1 for c in gate['checks'] if c['passed'])}/{len(gate['checks'])} |"
        )
    lines.append("")
    for gate in payload["gates"]:
        lines.append(f"## Gate {gate['gate']}: {gate['name']}")
        for item in gate["checks"]:
            mark = "PASS" if item["passed"] else "FAIL"
            details = f" `{json.dumps(item.get('details', {}), sort_keys=True)}`" if item.get("details") else ""
            lines.append(f"- {mark} `{item['name']}`{details}")
        lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser(description="Run the patch ecology Pro Plan validation matrix.")
    parser.add_argument("--sim-app", type=Path, default=Path("build/linux-release/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/patch_validation_matrix"))
    parser.add_argument("--mode", choices=("quick", "full"), default="quick")
    parser.add_argument("--gates", default="0,1,2,3,4,5")
    parser.add_argument("--base-seed", type=int, default=424242)
    parser.add_argument("--seeds", type=int, default=None, help="Override seeds for every selected gate.")
    parser.add_argument("--steps", type=int, default=None, help="Override steps for every selected gate.")
    args = parser.parse_args()

    defaults = FULL_GATE_DEFAULTS if args.mode == "full" else QUICK_GATE_DEFAULTS
    run_id = dt.datetime.now().strftime("patch_matrix_%Y%m%d_%H%M%S")
    root = args.out_root / run_id
    root.mkdir(parents=True, exist_ok=True)
    selected = [gate.strip() for gate in args.gates.split(",") if gate.strip()]
    gate_results: list[dict[str, Any]] = []
    for gate in selected:
        seeds = args.seeds if args.seeds is not None else int(defaults[gate]["seeds"])
        steps = args.steps if args.steps is not None else int(defaults[gate]["steps"])
        if gate == "0":
            result = gate0(args.sim_app, root, seeds, steps, args.base_seed)
        elif gate == "1":
            result = gate1(args.sim_app, root, seeds, steps, args.base_seed)
        elif gate in {"2", "3"}:
            result = gate2_or_3(args.sim_app, root, gate, seeds, steps, args.base_seed)
        elif gate == "4":
            result = gate4(args.sim_app, root, seeds, steps, args.base_seed)
        elif gate == "5":
            result = gate5(args.sim_app, root, seeds, steps, args.base_seed)
        else:
            raise ValueError(f"unknown gate {gate!r}")
        gate_results.append(result)

    payload = {
        "mode": args.mode,
        "output_root": str(root),
        "passed": all(gate["passed"] for gate in gate_results),
        "gates": gate_results,
    }
    save_summary_json(root / "summary.json", payload)
    write_markdown(root / "report.md", payload)
    print(f"[patch-validation-matrix] wrote {root / 'summary.json'}")
    return 0 if payload["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
