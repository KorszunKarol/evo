#!/usr/bin/env python3
from __future__ import annotations

import argparse
import datetime as dt
import json
import math
import os
import random
import shlex
import sqlite3
import subprocess
import time
from pathlib import Path
from statistics import mean, pstdev
from typing import Any

if __package__ is None or __package__ == "":
    import sys

    sys.path.append(str(Path(__file__).resolve().parents[1]))

from evolution_telemetry.common import resolve_database_path, save_summary_json


def _load_payload(raw: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(raw or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def _cov(xs: list[float], ys: list[float]) -> float:
    pairs = [(x, y) for x, y in zip(xs, ys, strict=False) if math.isfinite(x) and math.isfinite(y)]
    if len(pairs) < 2:
        return 0.0
    mx = mean(x for x, _ in pairs)
    my = mean(y for _, y in pairs)
    return sum((x - mx) * (y - my) for x, y in pairs) / float(len(pairs))


def _corr(xs: list[float], ys: list[float]) -> float:
    vx = _cov(xs, xs)
    vy = _cov(ys, ys)
    return _cov(xs, ys) / math.sqrt(vx * vy) if vx > 0.0 and vy > 0.0 else 0.0


def _percentile(values: list[float], p: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    idx = min(len(ordered) - 1, max(0, int(math.floor(p * (len(ordered) - 1)))))
    return ordered[idx]


def analyze_shadow_prediction(db_path: Path,
                              min_samples: int = 20,
                              shuffle_trials: int = 500,
                              min_corr_lift: float = 0.02,
                              min_score_std: float = 1e-6,
                              fail_on_insufficient: bool = True) -> dict[str, Any]:
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row
    try:
        rows = conn.execute(
            """
            SELECT s.tick, t.sim_time, s.entity_id, s.age, s.payload_json
            FROM entity_snapshots s
            JOIN ticks t ON t.tick = s.tick
            WHERE s.kind='creature'
            ORDER BY s.entity_id, s.tick
            """
        ).fetchall()
        selection_events = conn.execute(
            """
            SELECT payload_json
            FROM events
            WHERE type='selection_summary'
            ORDER BY tick
            """
        ).fetchall()
    finally:
        conn.close()

    by_entity: dict[int, list[dict[str, float]]] = {}
    score_values: list[float] = []
    multiplier_values: list[float] = []
    for row in rows:
        payload = _load_payload(row["payload_json"])
        selection = payload.get("selection") if isinstance(payload.get("selection"), dict) else {}
        score = float(selection.get("ecological_score", 0.0) or 0.0)
        multiplier = float(selection.get("selection_multiplier", 1.0) or 1.0)
        offspring = float(payload.get("offspring_count", 0.0) or 0.0)
        credit = float(selection.get("offspring_survival_credit", 0.0) or 0.0)
        sample = {
            "tick": float(row["tick"]),
            "time": float(row["sim_time"]),
            "age": float(row["age"]),
            "score": score,
            "multiplier": multiplier,
            "offspring": offspring,
            "credit": credit,
        }
        by_entity.setdefault(int(row["entity_id"]), []).append(sample)
        score_values.append(score)
        multiplier_values.append(multiplier)

    xs_score: list[float] = []
    xs_multiplier: list[float] = []
    xs_credit: list[float] = []
    ys_future_offspring: list[float] = []
    ys_future_credit: list[float] = []
    ys_future_success: list[float] = []

    for history in by_entity.values():
        if len(history) < 3:
            continue
        history.sort(key=lambda item: item["time"])
        split_index = max(1, len(history) // 2)
        early = history[:split_index]
        late = history[split_index:]
        if not late:
            continue
        early_score = mean(item["score"] for item in early)
        early_multiplier = mean(item["multiplier"] for item in early)
        early_credit = mean(item["credit"] for item in early)
        early_offspring_max = max(item["offspring"] for item in early)
        late_offspring_max = max(item["offspring"] for item in late)
        early_credit_max = max(item["credit"] for item in early)
        late_credit_max = max(item["credit"] for item in late)
        future_offspring = max(0.0, late_offspring_max - early_offspring_max)
        future_credit = max(0.0, late_credit_max - early_credit_max)

        xs_score.append(early_score)
        xs_multiplier.append(early_multiplier)
        xs_credit.append(early_credit)
        ys_future_offspring.append(future_offspring)
        ys_future_credit.append(future_credit)
        ys_future_success.append(future_offspring + future_credit)

    observed_corr = _corr(xs_score, ys_future_success)
    observed_offspring_corr = _corr(xs_score, ys_future_offspring)
    observed_credit_corr = _corr(xs_score, ys_future_credit)
    multiplier_corr = _corr(xs_multiplier, ys_future_success)
    credit_corr = _corr(xs_credit, ys_future_success)

    rng = random.Random(20260424)
    shuffled_corrs: list[float] = []
    for _ in range(max(0, shuffle_trials)):
        shuffled = ys_future_success[:]
        rng.shuffle(shuffled)
        shuffled_corrs.append(_corr(xs_score, shuffled))

    shuffle_mean = mean(shuffled_corrs) if shuffled_corrs else 0.0
    shuffle_std = pstdev(shuffled_corrs) if len(shuffled_corrs) > 1 else 0.0
    shuffle_p95 = _percentile(shuffled_corrs, 0.95)
    corr_lift = observed_corr - shuffle_mean
    score_std = pstdev(score_values) if len(score_values) > 1 else 0.0
    multiplier_p05 = _percentile(multiplier_values, 0.05) if multiplier_values else 1.0
    multiplier_p50 = _percentile(multiplier_values, 0.50) if multiplier_values else 1.0
    multiplier_p95 = _percentile(multiplier_values, 0.95) if multiplier_values else 1.0
    future_offspring_total = sum(ys_future_offspring)
    future_credit_total = sum(ys_future_credit)
    has_future_signal = future_offspring_total > 0.0 or future_credit_total > 0.0

    checks = [
        {
            "name": "minimum_samples",
            "passed": len(xs_score) >= min_samples,
            "details": f"samples={len(xs_score)} required>={min_samples}",
        },
        {
            "name": "future_reproduction_signal",
            "passed": has_future_signal,
            "details": f"future_offspring_total={future_offspring_total:.6g} future_credit_total={future_credit_total:.6g}",
        },
        {
            "name": "score_has_variance",
            "passed": score_std >= min_score_std,
            "details": f"score_std={score_std:.6g} required>={min_score_std:.6g}",
        },
        {
            "name": "beats_shuffle_mean",
            "passed": corr_lift >= min_corr_lift,
            "details": f"observed_corr={observed_corr:.6g} shuffle_mean={shuffle_mean:.6g} lift={corr_lift:.6g} required>={min_corr_lift:.6g}",
        },
        {
            "name": "beats_shuffle_p95",
            "passed": observed_corr > shuffle_p95,
            "details": f"observed_corr={observed_corr:.6g} shuffle_p95={shuffle_p95:.6g}",
        },
    ]
    if not fail_on_insufficient and len(xs_score) < min_samples:
        checks[0]["passed"] = True
    if not fail_on_insufficient and not has_future_signal:
        for check in checks:
            if check["name"] in {"future_reproduction_signal", "beats_shuffle_mean", "beats_shuffle_p95"}:
                check["passed"] = True

    selection_summary_payloads = [_load_payload(row["payload_json"]) for row in selection_events]
    passed = all(bool(check["passed"]) for check in checks)
    return {
        "passed": passed,
        "database": str(db_path),
        "sample_count": len(xs_score),
        "entity_count": len(by_entity),
        "snapshot_count": len(rows),
        "selection_summary_events": len(selection_summary_payloads),
        "observed": {
            "corr_early_score_future_success": observed_corr,
            "corr_early_score_future_offspring": observed_offspring_corr,
            "corr_early_score_future_survival_credit": observed_credit_corr,
            "corr_early_multiplier_future_success": multiplier_corr,
            "corr_early_survival_credit_future_success": credit_corr,
            "cov_early_score_future_success": _cov(xs_score, ys_future_success),
            "future_success_total": sum(ys_future_success),
        },
        "shuffle_baseline": {
            "trials": shuffle_trials,
            "mean_corr": shuffle_mean,
            "std_corr": shuffle_std,
            "p95_corr": shuffle_p95,
            "corr_lift_vs_mean": corr_lift,
        },
        "selection_distribution": {
            "score_std": score_std,
            "multiplier_p05": multiplier_p05,
            "multiplier_p50": multiplier_p50,
            "multiplier_p95": multiplier_p95,
        },
        "checks": checks,
        "latest_selection_summary": selection_summary_payloads[-1] if selection_summary_payloads else {},
    }


def _run_sim(sim_app: Path, out_dir: Path, run_id: str, steps: int, extra_env: dict[str, str]) -> tuple[int, float]:
    env = dict(os.environ)
    env.update(extra_env)
    env["EVOL_SELECTION_MODE"] = "shadow"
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

    log_path = out_dir / run_id / "shadow_prediction_sim.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(sim_app)]
    start = time.monotonic()
    with log_path.open("w", encoding="utf-8") as handle:
        handle.write("$ " + " ".join(shlex.quote(part) for part in cmd) + "\n\n")
        handle.flush()
        proc = subprocess.run(cmd, stdout=handle, stderr=subprocess.STDOUT, env=env)
    return int(proc.returncode), time.monotonic() - start


def main() -> int:
    parser = argparse.ArgumentParser(description="Run or analyze the Shadow Prediction Harness.")
    parser.add_argument("--telemetry-dir", type=Path, default=None)
    parser.add_argument("--run-id", default=None)
    parser.add_argument("--sim-app", type=Path, default=Path("build/bin/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/shadow_prediction"))
    parser.add_argument("--steps", type=int, default=2400)
    parser.add_argument("--shuffle-trials", type=int, default=500)
    parser.add_argument("--min-samples", type=int, default=20)
    parser.add_argument("--min-corr-lift", type=float, default=0.02)
    parser.add_argument("--min-score-std", type=float, default=1e-6)
    parser.add_argument("--allow-insufficient-samples", action="store_true")
    parser.add_argument("--env", action="append", default=[], help="Extra KEY=VALUE simulation env override.")
    parser.add_argument("--out-json", type=Path, default=None)
    args = parser.parse_args()

    run_id = args.run_id or "shadow_prediction"
    sim_result: dict[str, Any] | None = None
    telemetry_root = args.telemetry_dir
    if telemetry_root is None:
        stamp = dt.datetime.now().strftime("%Y-%m-%d_%H-%M-%S")
        telemetry_root = args.out_root / f"{run_id}_{stamp}"
        extra_env: dict[str, str] = {}
        for item in args.env:
            if "=" not in item:
                raise ValueError(f"--env must be KEY=VALUE, got {item!r}")
            key, value = item.split("=", 1)
            extra_env[key] = value
        rc, wall_time = _run_sim(args.sim_app, telemetry_root, run_id, args.steps, extra_env)
        sim_result = {"exit_code": rc, "wall_time_s": wall_time, "steps": args.steps}
        if rc != 0:
            result = {"passed": False, "simulation": sim_result, "error": "simulation_failed"}
            print(json.dumps(result, indent=2, sort_keys=True))
            if args.out_json:
                save_summary_json(args.out_json, result)
            return 2

    db_path = resolve_database_path(telemetry_root, run_id)
    result = analyze_shadow_prediction(
        db_path,
        min_samples=args.min_samples,
        shuffle_trials=args.shuffle_trials,
        min_corr_lift=args.min_corr_lift,
        min_score_std=args.min_score_std,
        fail_on_insufficient=not args.allow_insufficient_samples,
    )
    if sim_result is not None:
        result["simulation"] = sim_result
        result["telemetry_root"] = str(telemetry_root)

    print(json.dumps(result, indent=2, sort_keys=True))
    if args.out_json:
        save_summary_json(args.out_json, result)
    return 0 if result["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
