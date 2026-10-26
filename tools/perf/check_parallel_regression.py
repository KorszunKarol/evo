#!/usr/bin/env python3
"""Ten independent 4-worker crash repros; checks complete-owner and ecology/conservation digests.

Run against a TSan sim_app. Unsupported binaries return CTest skip code 77.
This is a correctness regression, not an A/B benchmark. Complete-owner
checkpoints follow documentation/data-contracts/state_verification.md.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile

from benchmark_simulation import measure


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    args = parser.parse_args()
    args.binary = args.binary.resolve(strict=True)
    # Inspect the supplied executable, not a nearby cache that may describe a
    # different build. Release smoke runs cannot satisfy the sanitizer gate.
    symbols = subprocess.run(
        ["nm", "-D", str(args.binary)], capture_output=True, text=True, check=True
    ).stdout
    if not any(line.split() and line.split()[-1].split("@")[0] == "__tsan_init"
               for line in symbols.splitlines()):
        print("SKIP: ParallelSimulationRegression requires a ThreadSanitizer binary.", flush=True)
        return 77
    args.steps, args.warmup, args.population = 150, 100, 1000
    args.profile, args.timeout = "off", 240
    root = Path(tempfile.mkdtemp(prefix="evolution-parallel-regression-"))
    repo = Path(__file__).resolve().parents[2]
    # Pin scientific settings and fail even when the invoking shell would
    # otherwise suppress sanitizer diagnostics or turn off patch sampling.
    os.environ["EVOL_PATCH_MEMORY"] = "0"
    os.environ["TSAN_OPTIONS"] = "halt_on_error=0:exitcode=66"
    os.environ["ASAN_OPTIONS"] = "halt_on_error=1:detect_leaks=1"
    manifest = {
        "binary": str(args.binary),
        "binary_sha256": hashlib.sha256(args.binary.read_bytes()).hexdigest(),
        "sanitizer": "thread",
        "git_commit": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=repo, text=True).strip(),
        "git_dirty": bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=repo)),
        "steps": args.steps, "warmup": args.warmup, "population": args.population,
        "workers": 4, "repeats": 10, "profile": "off", "patch_memory": False,
        "freeze_evolution": True,
        "digest_scope": "ticks 100-149 ecology, all 150 energy ledger rows, and completed-tick owner checkpoint",
    }
    (root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Artifacts: {root}", flush=True)
    results = []
    expected_digest = None
    expected_checkpoint = None
    for repeat in range(10):
        checkpoint_path = root / f"repro_w4_r{repeat}.checkpoint"
        result = measure(args.binary, "repro", 4, repeat, args, root,
                         checkpoint_path=checkpoint_path, collect_frame_timing=False)
        run_id = result["run_id"]
        log = (root / f"{run_id}.log").read_text()
        if any(marker in log for marker in ("WARNING: ThreadSanitizer", "ERROR: AddressSanitizer", "LeakSanitizer", "DEADLYSIGNAL")):
            raise RuntimeError(f"{run_id}: sanitizer diagnostic; see log")
        # A clean process alone cannot prove the telemetry boundary stayed
        # healthy. Require the counter explicitly rather than treating missing
        # instrumentation as zero drops.
        queue_drops = result.get("telemetry_metrics", {}).get("telemetry_dropped")
        if queue_drops != 0:
            raise RuntimeError(f"{run_id}: missing queue-drop counter or dropped telemetry: {queue_drops}")
        db_path = root / run_id / "telemetry.sqlite"
        with sqlite3.connect(f"{db_path.as_uri()}?mode=ro", uri=True) as db:
            config = json.loads(db.execute("SELECT scenario_json FROM runs").fetchone()[0])
            runtime = config["runtime_config"]
            scenario = config["scenario"]
            if (runtime["worker_count"] != 4 or runtime["serial_jobs"] or
                    abs(runtime["fixed_dt"] - 1 / 60) > 1e-12 or
                    scenario["population"]["initial_population"] != 1000 or
                    not scenario["evolution"]["freeze_evolution"]):
                raise RuntimeError(f"{run_id}: incorrect resolved workload")
            rows, low, high, busy = db.execute(
                "SELECT COUNT(*), MIN(worker_count), MAX(worker_count), MAX(worker_busy_ms) FROM runtime_metrics"
            ).fetchone()
            ledger_rows = db.execute("SELECT COUNT(*) FROM energy_accounting").fetchone()[0]
            if (rows, low, high, ledger_rows) != (150, 4, 4, 150) or busy <= 0:
                raise RuntimeError(f"{run_id}: missing rows or no real worker execution")
            result.update(actual_worker_busy_ms=busy, runtime_config=runtime, ledger_rows=ledger_rows)
        checkpoint = checkpoint_path.read_text()
        sections = dict(line.split(" ", 1) for line in checkpoint.splitlines()[2:])
        if (not checkpoint.startswith("entity-checkpoint-v6\n") or
                "energy_economy" not in sections or
                any(name.endswith("_uncovered") for name in sections)):
            raise RuntimeError(f"{run_id}: incomplete owner checkpoint coverage")
        if expected_checkpoint is not None and checkpoint != expected_checkpoint:
            raise RuntimeError(f"{run_id}: completed-owner checkpoint changed")
        expected_checkpoint = checkpoint
        result["checkpoint_sha256"] = hashlib.sha256(checkpoint.encode()).hexdigest()
        result["uncovered_systems"] = []
        digest = result["sampled_state_sha256"]
        if expected_digest is not None and digest != expected_digest:
            raise RuntimeError(f"{run_id}: ecology/conservation digest changed")
        expected_digest = digest
        results.append(result)
        (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
        # Preserve extracted evidence and logs; avoid accumulating SQLite files.
        db_path.unlink()
        print(f"{repeat + 1}/10 clean; queue drops {queue_drops}; "
              f"checkpoint {result['checkpoint_sha256']}; ecology/conservation digest {digest}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
