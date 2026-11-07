#!/usr/bin/env python3
"""Run one ablation arm (a pinned sim_app binary) on several seeds of product_viewer,
analyse each telemetry DB with analyze.py, keep the JSON and delete the DB.

  python3 tools/behaviour/ablation.py ARM --binary path/to/sim_app [--seeds 1,2,3]
      [--minutes 10] [--parallel 3] [--set KEY=VALUE ...]
  python3 tools/behaviour/ablation.py --compare ARM [ARM ...]
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from analyze import analyze  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / ".local" / "behaviour"


def run_seed(arm: str, binary: Path, seed: int, minutes: float, extra: dict[str, str]) -> dict:
    run_dir = OUT / arm / f"seed{seed}"
    shutil.rmtree(run_dir, ignore_errors=True)
    run_dir.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SIM_", "EVOL_"))}
    env.update({
        "SIM_PRESET": "product_viewer", "SIM_STEPS": str(int(minutes * 3600)),
        "SIM_TELEMETRY_PROFILE": "sampled", "SIM_OUTPUT_DIR": str(OUT / arm), "SIM_RUN_ID": f"seed{seed}",
        "SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE": "0", "SIM_TELEMETRY_BRAIN_SAMPLE_RATE": "0.01",
        "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "0", "SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE": "0",
        "SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD": "1e30", "SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD": "1e30",
        "EVOL_LOG_LEVEL": "warn", "EVOL_WORKER_COUNT": "4",
        "EVOL_GENOME_SEED": str(seed), "EVOL_REPRODUCTION_SEED": str(seed),
    })
    env.update(extra)
    start = time.monotonic()
    with open(run_dir / "sim.log", "w") as log:
        code = subprocess.run([str(binary)], env=env, stdout=log, stderr=subprocess.STDOUT, cwd=ROOT).returncode
    db = run_dir / "telemetry.sqlite"
    result = {"arm": arm, "seed": seed, "exit_code": code, "wall_s": round(time.monotonic() - start, 1),
              "env": extra}
    if db.exists():
        result.update(analyze(db))
        for suffix in ("", "-wal", "-shm"):
            Path(str(db) + suffix).unlink(missing_ok=True)
    (run_dir / "metrics.json").write_text(json.dumps(result, indent=1))
    print(f"{arm} seed {seed}: exit {code}, {result['wall_s']} s", flush=True)
    return result


def flatten(d: dict, prefix: str = "") -> dict[str, float]:
    out = {}
    for k, v in d.items():
        if isinstance(v, dict) and k != "deaths_by_cause" and k != "env":
            out.update(flatten(v, f"{prefix}{k}."))
        elif isinstance(v, (int, float)) and not isinstance(v, bool):
            out[f"{prefix}{k}"] = v
    return out


def compare(arms: list[str]) -> None:
    table: dict[str, dict[str, list[float]]] = {}
    for arm in arms:
        cols: dict[str, list[float]] = {}
        for path in sorted((OUT / arm).glob("seed*/metrics.json")):
            for k, v in flatten(json.loads(path.read_text())).items():
                cols.setdefault(k, []).append(v)
        table[arm] = cols
    keys = sorted({k for cols in table.values() for k in cols if k not in ("seed", "exit_code")})
    print(f"{'metric':45s}" + "".join(f"{a:>24s}" for a in arms))
    for k in keys:
        cells = []
        for arm in arms:
            vals = table[arm].get(k, [])
            cells.append(" / ".join(f"{v:.3g}" for v in vals) if vals else "-")
        print(f"{k:45s}" + "".join(f"{c:>24s}" for c in cells))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("arm", nargs="*")
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--seeds", default="1,2,3")
    parser.add_argument("--minutes", type=float, default=10.0)
    parser.add_argument("--parallel", type=int, default=3)
    parser.add_argument("--set", action="append", default=[])
    parser.add_argument("--compare", action="store_true")
    args = parser.parse_args()
    if args.compare:
        compare(args.arm)
        return
    arm = args.arm[0]
    (OUT / arm).mkdir(parents=True, exist_ok=True)
    pinned = OUT / arm / "sim_app"
    shutil.copy2(args.binary, pinned)
    extra = dict(item.split("=", 1) for item in args.set)
    seeds = [int(s) for s in args.seeds.split(",")]
    with ThreadPoolExecutor(args.parallel) as pool:
        list(pool.map(lambda s: run_seed(arm, pinned, s, args.minutes, extra), seeds))
    compare([arm])


if __name__ == "__main__":
    main()
