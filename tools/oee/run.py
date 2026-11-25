#!/usr/bin/env python3
"""Run bounded telemetry experiments and retain only their scored results."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
OUTPUT_ROOT = ROOT / ".local/oee"
MAX_DATABASE_BYTES = 2_000_000_000


def telemetry_bytes(directory):
    total = 0
    for path in directory.glob("telemetry.sqlite*"):
        try:
            total += path.stat().st_size
        except FileNotFoundError:  # SQLite removes -shm/-wal at close, between glob and stat
            pass
    return total


def remove_telemetry(directory):
    for suffix in ("", "-wal", "-shm", "-journal"):
        (directory / ("telemetry.sqlite" + suffix)).unlink(missing_ok=True)


def windows_build_running():
    powershell = shutil.which("powershell.exe")
    if powershell is None:
        raise RuntimeError("Cannot verify Windows build state: powershell.exe is unavailable; use sequential mode")
    result = subprocess.run(
        [powershell, "-NoProfile", "-NonInteractive", "-Command",
         "@(Get-Process -Name cl,link,MSBuild -ErrorAction SilentlyContinue).Count"],
        capture_output=True, text=True, check=True, timeout=20,
    )
    return int(result.stdout.strip()) > 0


# Simulation overrides from --env KEY=VALUE (SIM_/EVOL_ variables of the caller are dropped).
EXTRA_ENV = {}


def run_seed(batch, run_id, seed, steps, persistence_seconds, worker_count, parallel=False):
    from score import score_run, write_scoreboard

    directory = batch / run_id
    directory.mkdir()
    cohort = directory / "alive_genomes.cohort"
    world_seeds = {"SIM_TERRAIN_SEED", "SIM_BIOME_SEED", "SIM_WATER_SEED", "SIM_PLANT_SEED"}
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("SIM_", "EVOL_")) or key in world_seeds}
    env.update({
        "SIM_PRESET": "product_viewer", "SIM_STEPS": str(steps),
        "SIM_TELEMETRY_PROFILE": "sampled", "SIM_OUTPUT_DIR": str(batch),
        "SIM_RUN_ID": run_id, "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE": "0",
        "SIM_TELEMETRY_BRAIN_SAMPLE_RATE": "0", "EVOL_LOG_LEVEL": "warn",
        "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "0",
        # Streams the scorer never reads (~70% of a sampled DB); dropping them lets runs go ~3x longer.
        "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE": "0", "SIM_TELEMETRY_PLANT_PATCH_SUMMARIES": "0",
        "SIM_TELEMETRY_BRAIN_PREDICTION_SAMPLES": "0",
        # score.py reads only creature snapshots (lineage, diet, complexity) and ticks.plant_count;
        # full creature payloads (~4.7 KB/row) were half of a booming DB at 5 sim min, growing with population.
        "SIM_TELEMETRY_CREATURE_PAYLOAD": "oee", "SIM_TELEMETRY_PLANT_SNAPSHOT_SAMPLE_RATE": "0",
        "SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD": "1e30",
        "SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD": "1e30",
        "EVOL_WORKER_COUNT": str(worker_count), "EVOL_GENOME_SEED": str(seed),
        "EVOL_REPRODUCTION_SEED": str(seed),
        "EVOL_EXPORT_ALIVE_GENOME_COHORT": str(cohort),
        "EVOL_EXPORT_ALIVE_GENOME_COHORT_MAX": "0",
    })
    env.update(EXTRA_ENV)
    started = time.monotonic()
    peak_bytes = 0
    process = None
    metadata = {"run_id": run_id, "seed": seed, "steps": steps,
                "sim_seconds": steps / 60,
                "environment": {k: v for k, v in env.items() if k.startswith(("SIM_", "EVOL_"))}}
    try:
        if parallel and windows_build_running():
            raise RuntimeError("Windows MSVC build is running; parallel seeds are forbidden")
        with (directory / "sim.log").open("w") as log:
            process = subprocess.Popen([str(batch / "sim_app")],
                                       cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
            next_build_check = time.monotonic() + 5
            while process.poll() is None:
                size = telemetry_bytes(directory)
                peak_bytes = max(peak_bytes, size)
                # Reserve headroom for the next flush and SQLite's WAL checkpoint.
                if size >= MAX_DATABASE_BYTES * 0.9:
                    raise RuntimeError(f"{run_id}: telemetry approached 2 GB; run terminated")
                if shutil.disk_usage(OUTPUT_ROOT).free < 512_000_000:
                    raise RuntimeError(f"{run_id}: less than 512 MB free disk; run terminated")
                if parallel and time.monotonic() >= next_build_check:
                    if windows_build_running():
                        raise RuntimeError("Windows MSVC build started; terminating parallel seed")
                    next_build_check = time.monotonic() + 5
                time.sleep(0.25)
            if process.returncode:
                raise RuntimeError(f"{run_id}: sim exited {process.returncode}; see {directory / 'sim.log'}")
        metadata["simulation_wall_seconds"] = time.monotonic() - started
        peak_bytes = max(peak_bytes, telemetry_bytes(directory))
        if peak_bytes >= MAX_DATABASE_BYTES:
            raise RuntimeError(f"{run_id}: telemetry exceeded the 2 GB limit")
        report = score_run(directory / "telemetry.sqlite", cohort_path=cohort,
                           persistence_seconds=persistence_seconds, shadow_seed=seed)
        write_scoreboard(report, directory)
        metadata["status"] = "complete"
        return metadata
    except BaseException as exc:
        metadata.update(status="failed", error=str(exc))
        raise
    finally:
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        peak_bytes = max(peak_bytes, telemetry_bytes(directory))
        metadata.update(peak_telemetry_bytes=peak_bytes,
                        wall_seconds=time.monotonic() - started)
        remove_telemetry(directory)
        (directory / "run.json").write_text(json.dumps(metadata, indent=2) + "\n")
        print(f"{run_id}: {metadata['status']}, {metadata['wall_seconds']:.1f}s wall, "
              f"{peak_bytes / 1_000_000:.2f} MB telemetry; database removed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seeds", type=int, default=3, help="replicate count (seed values start at 1)")
    parser.add_argument("--minutes", type=float, default=10)
    parser.add_argument("--parallel", type=int, default=1, metavar="JOBS")
    parser.add_argument("--persistence-seconds", type=float, default=60)
    parser.add_argument("--env", action="append", default=[], metavar="KEY=VALUE",
                        help="simulation override passed to every run (repeatable), e.g. EVOL_PLANT_EVOLUTION=0")
    parser.add_argument("--name", default="", help="batch directory suffix, for readable result folders")
    args = parser.parse_args()
    if args.seeds < 1 or args.minutes <= 0 or args.parallel < 1 or args.persistence_seconds <= 0:
        parser.error("seeds, minutes, parallel and persistence-seconds must be positive")
    binary = Path(os.environ.get("OEE_SIM_BINARY", ROOT / "build/linux-release/bin/sim_app")).resolve()
    if not binary.is_file():
        parser.error("Build sim_app first: cmake --build build/linux-release -j8")
    OUTPUT_ROOT.mkdir(parents=True, exist_ok=True)
    os.environ["MPLCONFIGDIR"] = str(OUTPUT_ROOT / "matplotlib")
    for item in args.env:
        key, sep, value = item.partition("=")
        if not sep or not key.startswith(("SIM_", "EVOL_")):
            parser.error(f"--env expects SIM_*/EVOL_* KEY=VALUE, got {item!r}")
        EXTRA_ENV[key] = value
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    batch = OUTPUT_ROOT / (f"{stamp}_{args.name}" if args.name else stamp)
    batch.mkdir()
    pinned_binary = batch / "sim_app"
    shutil.copy2(binary, pinned_binary)
    binary_sha256 = hashlib.sha256(pinned_binary.read_bytes()).hexdigest()
    baseline = shutil.disk_usage(OUTPUT_ROOT)
    started = time.monotonic()
    summary = {"output_directory": str(batch), "minutes": args.minutes, "replicates": args.seeds,
               "parallel": args.parallel, "disk_used_before_bytes": baseline.used, "runs": [],
               "sim_binary_sha256": binary_sha256,
               "telemetry_limitations": [
                   "Feeding events are suppressed to keep telemetry below 2 GB. "
                   "Snapshot payload_json.diet must provide diet mix; "
                   "without those fields, diet classes and predator-prey cross-correlations are undefined.",
                   "Creature snapshot payloads hold only lineage, diet and complexity "
                   "(SIM_TELEMETRY_CREATURE_PAYLOAD=oee) and plant snapshots are off; "
                   "pass --env SIM_TELEMETRY_CREATURE_PAYLOAD=full to keep the full payload."
               ]}
    print(f"Output: {batch}", flush=True)
    print("Feeding event samples and rare feeding-event overrides are disabled for the disk budget; "
          "diet metrics require snapshot diet fields.", flush=True)
    try:
        pilot = run_seed(batch, "pilot", 1, 3600, args.persistence_seconds, 4)
        estimate = pilot["peak_telemetry_bytes"] * max(1, args.minutes) * 1.5
        summary.update(pilot=pilot, estimated_peak_run_bytes=estimate,
                       extrapolation_safety_factor=1.5)
        print(f"Pilot estimate with 1.5x margin: {estimate / 1_000_000:.2f} MB per full run", flush=True)
        if estimate >= MAX_DATABASE_BYTES * 0.9:
            raise RuntimeError("Pilot projects telemetry too close to 2 GB; shorten --minutes")
        jobs = min(args.parallel, args.seeds)
        if estimate * jobs + 512_000_000 > shutil.disk_usage(OUTPUT_ROOT).free:
            raise RuntimeError("Insufficient disk space for projected concurrent telemetry")
        steps = round(args.minutes * 3600)
        if jobs == 1:
            for seed in range(1, args.seeds + 1):
                summary["runs"].append(run_seed(batch, str(seed), seed, steps, args.persistence_seconds, 4))
        else:
            if windows_build_running():
                raise RuntimeError("Windows MSVC build is running; parallel seeds are forbidden")
            with ThreadPoolExecutor(max_workers=jobs) as pool:
                futures = []
                for seed in range(1, args.seeds + 1):
                    # Recheck before each submission rather than relying on an initial observation.
                    if windows_build_running():
                        raise RuntimeError("Windows MSVC build started; no more parallel seeds will launch")
                    futures.append(pool.submit(run_seed, batch, str(seed), seed, steps, args.persistence_seconds, 4, True))
                summary["runs"] = [future.result() for future in futures]
        combined = {"runs": [json.loads((batch / run["run_id"] / "scoreboard.json").read_text())
                             for run in summary["runs"]]}
        (batch / "scoreboard.json").write_text(json.dumps(combined, indent=2) + "\n")
        summary["status"] = "complete"
    except (RuntimeError, OSError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
        summary.update(status="failed", error=str(exc))
        print(str(exc), file=sys.stderr)
    finally:
        pinned_binary.unlink(missing_ok=True)
        summary.update(wall_seconds=time.monotonic() - started,
                       disk_used_after_bytes=shutil.disk_usage(OUTPUT_ROOT).used,
                       retained_output_bytes=sum(p.stat().st_size for p in batch.rglob("*") if p.is_file()))
        summary["disk_used_delta_bytes"] = summary["disk_used_after_bytes"] - baseline.used
        (batch / "run_summary.json").write_text(json.dumps(summary, indent=2) + "\n")
        print(f"Batch {summary['status']}: {summary['wall_seconds']:.1f}s wall; {batch / 'run_summary.json'}", flush=True)
    return 0 if summary["status"] == "complete" else 1


if __name__ == "__main__":
    sys.exit(main())
