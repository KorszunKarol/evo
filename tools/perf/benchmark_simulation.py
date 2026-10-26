#!/usr/bin/env python3
"""Sequential Linux headless A/B runs; outputs timings and sampled-state equality.

Use Release binaries built from identical sources except the optimization under test.
Telemetry equality is a regression signal, not a complete simulation-state hash.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import sqlite3
import signal
import statistics
import subprocess
import tempfile


def positive(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("must be positive")
    return number


def percentile(values, fraction):
    return sorted(values)[max(0, math.ceil(len(values) * fraction) - 1)]


def read_kernel_metrics(db, warmup, steps):
    if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='kernel_metrics'").fetchone():
        return {}
    result = {}
    for row in db.execute(
        "SELECT kernel_name, COUNT(*), AVG(wall_ms), AVG(chunks), AVG(items), "
        "1.0*SUM(worker_busy_ms)/NULLIF(SUM(worker_count*wall_ms),0), "
        "AVG(caller_busy_ms), AVG(worker_busy_ms), "
        "AVG(1.0*max_chunk_ms*chunks/NULLIF(total_chunk_ms,0)), "
        "MAX(1.0*max_chunk_ms*chunks/NULLIF(total_chunk_ms,0)) "
        "FROM kernel_metrics WHERE tick>=? AND tick<? GROUP BY kernel_name",
        (warmup, steps)):
        result[row[0]] = dict(zip(
            ("samples", "wall_mean_ms", "chunks_mean", "items_mean",
             "worker_utilization", "caller_busy_mean_ms", "worker_busy_mean_ms",
             "chunk_imbalance_mean", "chunk_imbalance_max"), row[1:]))
    return result


def completed_frame_times(db, tick_ids, warmup):
    table = db.execute(
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name='frame_timings'"
    ).fetchone()
    if table is None:
        raise RuntimeError("Binary lacks completed-frame timing; rebuild both A/B binaries "
                           "with simulation_app_tick_v1 instrumentation")
    rows = list(db.execute("SELECT tick, duration_ms FROM frame_timings ORDER BY tick"))
    if [row[0] for row in rows] != tick_ids:
        raise RuntimeError("Completed-frame timing rows must match every simulation tick exactly")
    if any(not isinstance(row[1], (int, float)) or
           not math.isfinite(row[1]) or row[1] < 0 for row in rows):
        raise RuntimeError("Completed-frame durations must be finite and non-negative")
    return [row[1] for row in rows[warmup:]]


def measure(binary, label, workers, repeat, args, root, *, checkpoint_path=None, collect_frame_timing=True):
    run_id = f"{label}_w{workers}_r{repeat}"
    # Do not silently inherit scientific overrides from the invoking shell.
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SIM_", "EVOL_"))}
    env.update(SIM_PRESET="default", SIM_STEPS=str(args.steps), SIM_INITIAL_POPULATION=str(args.population),
               SIM_OUTPUT_DIR=str(root), SIM_RUN_ID=run_id,
               SIM_TELEMETRY_PROFILE=args.profile, EVOL_WORKER_COUNT=str(workers),
               EVOL_JOBS_SERIAL="1" if workers == 0 else "0",
               EVOL_FORAGING_SCAFFOLD="input_only", EVOL_SELECTION_MODE="shadow",
               EVOL_LOG_LEVEL="off", EVOL_FEEDING_MODE="probabilistic",
               EVOL_PATCH_MEMORY=os.environ.get("EVOL_PATCH_MEMORY", "0"),
               EVOL_FREEZE_EVOLUTION="0" if getattr(args, "evolution_enabled", False) else "1",
               SIM_TELEMETRY_TIMING_ONLY="1" if args.profile == "off" else "")
    if checkpoint_path is not None:
        env["EVOL_ENTITY_CHECKPOINT_PATH"] = str(checkpoint_path)
    usage_path = root / f"{run_id}.usage"
    with (root / f"{run_id}.log").open("w") as log:
        with subprocess.Popen(
            ["/usr/bin/time", "-f", "%e %U %S %M", "-o", str(usage_path), str(binary)],
            env=env, stdout=log, stderr=log, start_new_session=True,
        ) as process:
            try:
                returncode = process.wait(timeout=args.timeout)
            except (subprocess.TimeoutExpired, KeyboardInterrupt):
                os.killpg(process.pid, signal.SIGKILL)
                process.wait()
                raise
            if returncode:
                raise RuntimeError(f"{run_id}: exit {returncode}; see {root / f'{run_id}.log'}")
    wall, user, system, rss = map(float, usage_path.read_text().split())
    result = dict(run_id=run_id, label=label, workers=workers, wall_s=wall,
                  cpu_s=user + system, peak_rss_kib=int(rss))
    if args.profile in ("sampled", "off"):
        db_path = root / run_id / "telemetry.sqlite"
        with sqlite3.connect(f"{db_path.as_uri()}?mode=ro", uri=True) as db:
            resolved = json.loads(db.execute("SELECT scenario_json FROM runs").fetchone()[0])
            runtime = resolved["runtime_config"]
            frozen = resolved["scenario"]["evolution"]["freeze_evolution"]
            if (runtime["worker_count"] != workers or
                    runtime["serial_jobs"] != (workers == 0) or
                    frozen != (not getattr(args, "evolution_enabled", False))):
                raise RuntimeError(f"{run_id}: resolved worker/evolution configuration differs from request")
            scenario = resolved["scenario"]
            population = scenario["population"]["initial_population"]
            patch_memory = scenario["brain_and_movement"]["enable_personal_patch_memory"]
            expected_patch_memory = env["EVOL_PATCH_MEMORY"].lower() not in ("0", "false", "no", "off")
            if (population != args.population or patch_memory != expected_patch_memory or
                    abs(runtime["fixed_dt"] - 1 / 60) > 1e-12):
                raise RuntimeError(f"{run_id}: resolved population/patch-memory/fixed-dt differs from request")
            result.update(runtime_config=runtime, freeze_evolution=frozen,
                          initial_population=population, patch_memory=patch_memory,
                          preset=resolved["scenario_name"])
            ticks = list(db.execute("SELECT * FROM ticks ORDER BY tick"))
            if len(ticks) != args.steps:
                raise RuntimeError(f"{run_id}: expected {args.steps} tick rows, got {len(ticks)}")
            tick_ids = [int(row[0]) for row in ticks]
            if tick_ids != list(range(args.steps)):
                raise RuntimeError(f"{run_id}: tick ids are not contiguous 0..{args.steps - 1}")
            measured_ticks = ticks[args.warmup:]
            if not measured_ticks:
                raise RuntimeError(f"{run_id}: warm-up consumes all ticks")
            if collect_frame_timing:
                times = completed_frame_times(db, tick_ids, args.warmup)
                result.update(timing_definition="simulation_app_tick_v1",
                              tick_mean_ms=statistics.mean(times),
                              tick_p50_ms=percentile(times, .5),
                              tick_p95_ms=percentile(times, .95),
                              tick_p99_ms=percentile(times, .99),
                              tick_max_ms=max(times))
            result["system_mean_ms"] = dict(db.execute(
                "SELECT system_name, AVG(duration_ms) FROM system_timings "
                "WHERE tick >= ? AND tick < ? GROUP BY system_name",
                (args.warmup, args.steps)))
            result["kernel_metrics"] = read_kernel_metrics(db, args.warmup, args.steps)
            metric_cols = ("telemetry_queue_depth_max", "telemetry_enqueued",
                           "telemetry_completed", "telemetry_dropped",
                           "telemetry_enqueue_wait_ms", "telemetry_writer_busy_ms",
                           "telemetry_sampled_out")
            columns = {row[1] for row in db.execute("PRAGMA table_info(runtime_metrics)")}
            available = tuple(column for column in metric_cols if column in columns)
            row = db.execute("SELECT %s FROM runtime_metrics ORDER BY tick DESC LIMIT 1" %
                             ",".join(available)).fetchone() if available else None
            if row:
                result["telemetry_metrics"] = dict(zip(available, row))
            # Exclude only ticks.wall_ms. All tick ecological fields and EU/NU
            # ledger fields must match exactly, including ordering and row count.
            digest = hashlib.sha256()
            for row in measured_ticks:
                digest.update(repr(row[:3] + row[4:]).encode())
            for row in db.execute("SELECT * FROM energy_accounting ORDER BY tick"):
                digest.update(repr(row).encode())
            result["sampled_state_sha256"] = digest.hexdigest()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--steps", type=positive, default=600)
    parser.add_argument("--warmup", type=int, default=50,
                        help="Initial ticks excluded from steady-state timing/digest statistics")
    parser.add_argument("--population", type=positive, default=120)
    parser.add_argument("--workers", type=int, nargs="+", default=[1, 2],
                        help="Worker counts; 0 explicitly enables serial jobs")
    parser.add_argument("--evolution-enabled", action="store_true",
                        help="Run evolution-enabled workload instead of frozen evolution")
    parser.add_argument("--repeats", type=positive, default=3)
    parser.add_argument("--profile", choices=["sampled", "off"], default="sampled")
    parser.add_argument("--timeout", type=positive, default=120)
    args = parser.parse_args()
    if any(workers < 0 for workers in args.workers):
        parser.error("--workers must be non-negative")
    if args.warmup < 0 or args.warmup >= args.steps:
        parser.error("--warmup must be non-negative and smaller than --steps")
    for field in ("baseline", "candidate"):
        binary = getattr(args, field).resolve(strict=True)
        setattr(args, field, binary)
    if args.baseline == args.candidate:
        parser.error("--baseline and --candidate must be distinct binaries")
    root = Path(tempfile.mkdtemp(prefix="evolution-benchmark-"))
    cpu_model = "unknown"
    try:
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.lower().startswith("model name"):
                cpu_model = line.split(":", 1)[1].strip()
                break
    except OSError:
        pass
    try:
        source_commit = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
        source_dirty = bool(subprocess.check_output(["git", "status", "--porcelain"], text=True).strip())
    except (OSError, subprocess.CalledProcessError):
        source_commit, source_dirty = "unknown", None
    manifest = {**vars(args), "cpu_model": cpu_model,
                "timing_definition": "simulation_app_tick_v1",
                "source_commit": source_commit,
                "source_dirty": source_dirty,
                "cmake_preset": os.environ.get("CMAKE_PRESET", "unknown"),
                "build_type": os.environ.get("CMAKE_BUILD_TYPE", "unknown"),
                "run_environment": {
                    "SIM_STEPS": str(args.steps),
                    "SIM_INITIAL_POPULATION": str(args.population),
                    "SIM_TELEMETRY_PROFILE": args.profile,
                    "EVOL_FORAGING_SCAFFOLD": "input_only",
                    "EVOL_SELECTION_MODE": "shadow",
                    "EVOL_LOG_LEVEL": "off",
                    "EVOL_WORKER_COUNT": ",".join(map(str, args.workers)),
                    "EVOL_JOBS_SERIAL": ",".join("1" if w == 0 else "0" for w in args.workers),
                    "EVOL_FEEDING_MODE": "probabilistic",
                    "EVOL_PATCH_MEMORY": os.environ.get("EVOL_PATCH_MEMORY", "0"),
                    "EVOL_BENCHMARK_SEED": os.environ.get("EVOL_BENCHMARK_SEED", "default"),
                    "EVOL_FREEZE_EVOLUTION": "0" if args.evolution_enabled else "1",
                },
                "environment": {k: v for k, v in os.environ.items()
                                if k.startswith(("SIM_", "EVOL_"))},
                "binary_sha256": {
        label: hashlib.sha256(getattr(args, label).read_bytes()).hexdigest()
        for label in ("baseline", "candidate")
    }}
    if manifest["binary_sha256"]["baseline"] == manifest["binary_sha256"]["candidate"]:
        parser.error("A/B binaries have identical contents; build distinct revisions")
    (root / "manifest.json").write_text(json.dumps(manifest, indent=2, default=str) + "\n")
    print(f"Artifacts: {root}", flush=True)
    results = []
    for workers in args.workers:
        for repeat in range(args.repeats):
            # Alternate A/B order to reduce systematic warmup/host drift bias.
            order = ["baseline", "candidate"] if repeat % 2 == 0 else ["candidate", "baseline"]
            for label in order:
                result = measure(getattr(args, label), label, workers, repeat, args, root)
                results.append(result)
                (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
                print(json.dumps(result), flush=True)
                (root / result["run_id"] / "telemetry.sqlite").unlink()
    if args.profile in ("sampled", "off"):
        equal = len({r["sampled_state_sha256"] for r in results}) == 1
        print(f"Sampled ecological and conservation state identical across all runs: {equal}")
        return 0 if equal else 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
