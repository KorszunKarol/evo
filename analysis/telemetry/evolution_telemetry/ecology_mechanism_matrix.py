#!/usr/bin/env python3
"""Controlled plant/soil/patch mechanism measurements.

This runner intentionally changes only existing scenario/environment knobs and
records raw SQLite aggregates. It does not alter ecological equations.

Exact command (from repository root):
  PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry.ecology_mechanism_matrix \
    --sim-app build/linux-release/sim_app --out-root output/ecology_mechanisms
"""
from __future__ import annotations

import argparse
import json
import os
import sqlite3
import subprocess
import time
from pathlib import Path
from typing import Any
from .common import resolve_database_path


CRITERIA = {
    "npp_competition": {
        "measure": "primary_production and plant biomass change from energy_accounting/plant_patch_summaries",
        "decision": "allocation warranted only if dense-vs-sparse NPP differs and insertion reversal changes species share; otherwise retain current allocation",
    },
    "grazing_recovery": {
        "measure": "patch grazing_short/long and total_biomass before/after the pulse; recovered means >= 90% pre-pulse biomass by final sample",
        "decision": "suppression/delayed recovery is justified only if a pulse is visible, recovery is monotone enough for the criterion, and stock closure passes",
    },
    "nitrogen_redistribution": {
        "measure": "soil nitrogen totals, patch corpse_nutrients, and patch spatial concentration across stationary/moving consumers",
        "decision": "delayed N is justified only if deposition is not immediate and moving consumers spread the signal beyond stationary concentration",
    },
    "conservation": {
        "measure": "energy_accounting closure_error and nitrogen_closure_error",
        "decision": "every run must have finite closure errors below 1e-6 times the opening stock plus one unit",
    },
}


def _run(app: Path, root: Path, run_id: str, steps: int, overrides: dict[str, str]) -> dict[str, Any]:
    env = dict(os.environ)
    env.update({
        "SIM_TELEMETRY_PROFILE": "forensic",
        "SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE": "1.0",
        "SIM_TELEMETRY_FLUSH_INTERVAL_TICKS": "1",
        "EVOL_PATCH_ECOLOGY": "1",
        "EVOL_PATCH_TELEMETRY_INTERVAL_TICKS": "1",
        "EVOL_PATCH_TELEMETRY_TOP_N": "4096",
        "EVOL_ENERGY_ECONOMY_MODE": "v2_active",
        "SIM_OUTPUT_DIR": str(root),
        "SIM_RUN_ID": run_id,
        "SIM_STEPS": str(steps),
    })
    env.update(overrides)
    run_dir = root / run_id
    run_dir.mkdir(parents=True, exist_ok=True)
    log = run_dir / "sim.log"
    started = time.monotonic()
    with log.open("w", encoding="utf-8") as handle:
        proc = subprocess.run([str(app)], stdout=handle, stderr=subprocess.STDOUT, env=env)
    db = None
    if proc.returncode == 0:
        try:
            db = resolve_database_path(run_dir, run_id)
        except FileNotFoundError:
            db = None
    return {"run_id": run_id, "exit_code": proc.returncode, "seconds": time.monotonic() - started,
            "database": str(db) if db else None, "log": str(log)}

def _query(db: str, sql: str) -> list[dict[str, Any]]:
    with sqlite3.connect(db) as conn:
        conn.row_factory = sqlite3.Row
        return [dict(row) for row in conn.execute(sql)]


def _measure(run: dict[str, Any]) -> dict[str, Any]:
    if run["database"] is None:
        return {"error": "simulation produced no telemetry.sqlite"}
    db = run["database"]
    energy = _query(db, "SELECT * FROM energy_accounting ORDER BY tick")
    patches = _query(db, "SELECT tick,patch_id,ix,iz,nutrient_fast,nutrient_slow,grazing_short,grazing_long,corpse_nutrients,total_biomass,plant_count FROM patch_snapshots ORDER BY tick,patch_id")
    plants = _query(db, "SELECT tick,patch_id,live_plants,total_energy FROM plant_patch_summaries ORDER BY tick,patch_id")
    closure = [float(row.get("closure_error", 0.0)) for row in energy]
    nclosure = [float(row.get("nitrogen_closure_error", 0.0)) for row in energy]
    npp = [float(row.get("primary_production", 0.0)) for row in energy]
    soil = [float(row.get("closing_soil_mineral_nitrogen", 0.0)) for row in energy]
    final_tick = max((int(p["tick"]) for p in patches), default=-1)
    final_patches = [p for p in patches if int(p["tick"]) == final_tick]
    final_corpse = [float(p["corpse_nutrients"]) for p in final_patches]
    values = closure + nclosure + npp + soil
    return {
        "ticks": len(energy), "patch_rows": len(patches), "plant_rows": len(plants),
        "primary_production_total": sum(npp),
        "plant_energy_first": plants[0]["total_energy"] if plants else None,
        "plant_energy_last": plants[-1]["total_energy"] if plants else None,
        "soil_nitrogen_first": soil[0] if soil else None,
        "soil_nitrogen_last": soil[-1] if soil else None,
        "grazing_peak": max((float(p["grazing_short"]) + float(p["grazing_long"]) for p in patches), default=0.0),
        "biomass_peak": max((float(p["total_biomass"]) for p in patches), default=0.0),
        "biomass_last": sum(float(p["total_biomass"]) for p in final_patches),
        "corpse_nutrients_peak": max((float(p["corpse_nutrients"]) for p in patches), default=0.0),
        "final_corpse_nutrient_max": max(final_corpse, default=0.0),
        "final_corpse_nutrient_min": min(final_corpse, default=0.0),
        "final_corpse_active_patch_count": sum(1 for value in final_corpse if value > 1e-9),
        "closure_error_max_abs": max((abs(v) for v in closure), default=0.0),
        "nitrogen_closure_error_max_abs": max((abs(v) for v in nclosure), default=0.0),
        "finite_accounting": all(v == v and abs(v) != float("inf") for v in values),
        "raw_tables": ["energy_accounting", "patch_snapshots", "plant_patch_summaries"],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Run controlled plant/soil/patch mechanism experiments and retain raw SQLite aggregates.")
    parser.add_argument("--sim-app", type=Path, default=Path("build/linux-release/sim_app"))
    parser.add_argument("--out-root", type=Path, default=Path("output/ecology_mechanisms"))
    parser.add_argument("--steps", type=int, default=600)
    parser.add_argument("--base-seed", type=int, default=424242)
    args = parser.parse_args()
    root = args.out_root / time.strftime("ecology_%Y%m%d_%H%M%S")
    root.mkdir(parents=True, exist_ok=True)
    common = {
        "SIM_INITIAL_POPULATION": "24", "SIM_INITIAL_PLANTS": "240",
        "SIM_PLANT_PATCH_COUNT": "4", "SIM_PLANT_PATCH_RADIUS": "5",
        "SIM_PLANT_PATCH_SPECIES": "0,1,2,3", "EVOL_FORAGING_SCAFFOLD": "input_only",
        "EVOL_PATCH_ECOLOGY_EFFECTS": "1",
    }
    cases = {
        "npp_sparse_low_competition_forward": {**common, "SIM_INITIAL_PLANTS": "80", "EVOL_NICHE_COMPETITION_ALPHA": "0.02"},
        "npp_dense_low_competition_forward": {**common, "SIM_INITIAL_PLANTS": "640", "EVOL_NICHE_COMPETITION_ALPHA": "0.02"},
        "npp_dense_high_competition_forward": {**common, "SIM_INITIAL_PLANTS": "640", "EVOL_NICHE_COMPETITION_ALPHA": "0.30"},
        "npp_dense_high_competition_reversed": {**common, "SIM_INITIAL_PLANTS": "640", "EVOL_NICHE_COMPETITION_ALPHA": "0.30", "SIM_PLANT_PATCH_SPECIES": "3,2,1,0"},
        "grazing_stationary_pulse": {**common, "SIM_INITIAL_PLANTS": "320", "EVOL_MOVEMENT_MODEL": "legacy", "EVOL_FEEDING_RATE_SCALE": "2.0", "EVOL_PATCH_RECOVERY_LAG": "1"},
        "grazing_moving_pulse": {**common, "SIM_INITIAL_PLANTS": "320", "EVOL_MOVEMENT_MODEL": "locomotion_v1", "EVOL_FEEDING_RATE_SCALE": "2.0", "EVOL_PATCH_RECOVERY_LAG": "1"},
        "nitrogen_stationary": {**common, "EVOL_MOVEMENT_MODEL": "legacy", "EVOL_FEEDING_RATE_SCALE": "2.0"},
        "nitrogen_moving": {**common, "EVOL_MOVEMENT_MODEL": "locomotion_v1", "EVOL_FEEDING_RATE_SCALE": "2.0"},
    }
    results = []
    for index, (name, overrides) in enumerate(cases.items()):
        result = _run(args.sim_app, root, name, args.steps, {**seed_env(args.base_seed, index), **overrides})
        result["case"] = name
        result["overrides"] = overrides
        result["measurements"] = _measure(result)
        results.append(result)
    payload = {"criteria": CRITERIA, "output_root": str(root), "steps": args.steps, "results": results}
    (root / "summary.json").write_text(json.dumps(payload, indent=2), encoding="utf-8")
    print(root / "summary.json")
    return 0 if all(row["exit_code"] == 0 for row in results) else 2


if __name__ == "__main__":
    raise SystemExit(main())
