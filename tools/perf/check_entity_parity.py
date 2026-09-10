#!/usr/bin/env python3
"""Compare entity checkpoints across serial/1/2/4/8 and off/sampled telemetry.

This is a same-binary determinism check, not a performance A/B comparison.
Requires all installed systems to declare state coverage and includes energy history.
A passing matrix establishes equality for the documented checkpoint contract and
these workloads; it is not a proof for arbitrary scenarios or unregistered state.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--evolution-enabled", action="store_true")
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    repo = Path(__file__).resolve().parents[2]
    root = Path(tempfile.mkdtemp(prefix="evolution-entity-parity-"))
    print(f"Artifacts: {root}", flush=True)
    manifest = {
        "binary_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
        "steps": 150, "population": 1000, "patch_memory": 1,
        "evolution": "enabled" if args.evolution_enabled else "frozen",
        "workers": [0, 1, 2, 4, 8], "profiles": ["off", "sampled"],
        "source_commit": subprocess.check_output(
            ["git", "rev-parse", "HEAD"], cwd=repo, text=True).strip(),
        "source_dirty": bool(subprocess.check_output(
            ["git", "status", "--porcelain"], cwd=repo, text=True)),
        "coverage": "ECS fields/order/handles, live AI, serialized genomes, environment fields, lineage, world control, schedule, brain recurrence, water cache, energy history and all installed system configuration; uncovered systems rejected; completed-tick command emptiness enforced",
    }
    (root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    expected = None
    results = []
    for profile in manifest["profiles"]:
        for workers in manifest["workers"]:
            run = f"{profile}_w{workers}"
            checkpoint = root / f"{run}.checkpoint"
            env = {k: v for k, v in os.environ.items() if not k.startswith(("SIM_", "EVOL_"))}
            env.update(
                SIM_PRESET="default", SIM_STEPS="150", SIM_INITIAL_POPULATION="1000",
                SIM_OUTPUT_DIR=str(root), SIM_RUN_ID=run, SIM_TELEMETRY_PROFILE=profile,
                EVOL_WORKER_COUNT=str(workers), EVOL_JOBS_SERIAL="1" if workers == 0 else "0",
                EVOL_FEEDING_MODE="probabilistic", EVOL_FORAGING_SCAFFOLD="input_only",
                EVOL_SELECTION_MODE="shadow", EVOL_LOG_LEVEL="off", EVOL_PATCH_MEMORY="1",
                EVOL_FREEZE_EVOLUTION="0" if args.evolution_enabled else "1",
                EVOL_ENTITY_CHECKPOINT_PATH=str(checkpoint),
            )
            with (root / f"{run}.log").open("w") as log:
                process = subprocess.run(
                    [str(binary)], env=env, stdout=log, stderr=subprocess.STDOUT, timeout=300)
            if process.returncode:
                raise RuntimeError(f"{run}: exit {process.returncode}; see {root / f'{run}.log'}")
            text = checkpoint.read_text()
            if not text.startswith("entity-checkpoint-v6\ncoverage ecs live_ai serialized_genomes environment_fields lineage world_control schedule brain_recurrence seeding_rng soil_timing population_cadence water_cache system_configuration\n"):
                raise RuntimeError(f"{run}: unexpected checkpoint schema")
            if expected is None:
                expected = text
            db_path = root / run / "telemetry.sqlite"
            result = {
                "run": run, "match": text == expected,
                "checkpoint_sha256": hashlib.sha256(text.encode()).hexdigest(),
                "telemetry_database_present": db_path.exists(),
                "uncovered_systems": [line.split(" ", 1)[0] for line in text.splitlines()[2:]
                                      if line.split(" ", 1)[0].endswith("_uncovered")],
            }
            if result["uncovered_systems"]:
                raise RuntimeError(f"{run}: uncovered systems: {result['uncovered_systems']}")
            if not any(line.startswith("energy_economy ") for line in text.splitlines()[2:]):
                raise RuntimeError(f"{run}: energy history section is missing")
            if profile == "sampled":
                with sqlite3.connect(f"{db_path.as_uri()}?mode=ro", uri=True) as db:
                    scenario = json.loads(db.execute("SELECT scenario_json FROM runs").fetchone()[0])
                    result["runtime_config"] = scenario["runtime_config"]
                    result["freeze_evolution"] = scenario["scenario"]["evolution"]["freeze_evolution"]
                    result["telemetry_tick_rows"] = db.execute("SELECT COUNT(*) FROM ticks").fetchone()[0]
                if (result["runtime_config"]["worker_count"] != workers or
                        result["runtime_config"]["serial_jobs"] != (workers == 0) or
                        result["freeze_evolution"] != (not args.evolution_enabled) or
                        result["telemetry_tick_rows"] != 150):
                    raise RuntimeError(f"{run}: resolved configuration or tick count mismatch")
                db_path.unlink()
            results.append(result)
            (root / "results.json").write_text(json.dumps(results, indent=2) + "\n")
            print(json.dumps(result), flush=True)
            if profile == "off" and result["telemetry_database_present"]:
                raise RuntimeError(f"{run}: disabled telemetry unexpectedly produced a database")
            if not result["match"]:
                before = dict(line.split(" ", 1) for line in expected.splitlines()[2:])
                after = dict(line.split(" ", 1) for line in text.splitlines()[2:])
                different = [key for key in sorted(before.keys() | after.keys())
                             if before.get(key) != after.get(key)]
                raise RuntimeError(f"{run}: differing checkpoint sections: {different}")
    print("10/10 entity checkpoints match", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
