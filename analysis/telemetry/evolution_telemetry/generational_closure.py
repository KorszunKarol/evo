#!/usr/bin/env python3
"""Evidence gate for autonomous, multi-generational ecosystem persistence."""

from __future__ import annotations

import argparse
import json
import math
import sqlite3
import statistics
from collections import Counter
from dataclasses import asdict, dataclass, replace
from pathlib import Path
from typing import Any, Iterable

from evolution_telemetry.common import resolve_database_path, save_summary_json


@dataclass(frozen=True)
class ClosureThresholds:
    required_ticks: int = 14_400
    min_population: int | None = None
    min_final_population_ratio: float = 0.25
    min_living_generation: int = 4
    min_living_founder_lineages: int = 4
    late_window_fraction: float = 0.25
    min_late_replacement_ratio: float = 0.75
    min_first_feed_rate: float = 0.90
    min_maturity_rate: float = 0.80
    min_final_plant_ratio: float = 0.75
    max_population_drawdown: float = 0.90
    max_starvation_death_fraction: float = 0.80
    maturity_exposure_ticks: int = 1_200
    require_founder_replacement: bool = True

    @classmethod
    def for_stage(cls, stage: str, required_ticks: int) -> "ClosureThresholds":
        if stage == "screen":
            return cls(
                required_ticks=required_ticks,
                min_final_population_ratio=0.20,
                min_living_generation=1,
                min_living_founder_lineages=2,
                min_late_replacement_ratio=0.0,
                min_first_feed_rate=0.75,
                min_maturity_rate=0.50,
                min_final_plant_ratio=0.50,
                max_population_drawdown=0.95,
                max_starvation_death_fraction=0.95,
                require_founder_replacement=False,
            )
        if stage == "optimize":
            return cls(
                required_ticks=required_ticks,
                min_final_population_ratio=0.25,
                min_living_generation=2,
                min_living_founder_lineages=3,
                min_late_replacement_ratio=0.50,
                min_first_feed_rate=0.85,
                min_maturity_rate=0.70,
                min_final_plant_ratio=0.65,
                require_founder_replacement=False,
            )
        if stage != "validate":
            raise ValueError(f"unknown closure stage: {stage}")
        return cls(required_ticks=required_ticks)


def _payload(value: str | None) -> dict[str, Any]:
    try:
        decoded = json.loads(value or "{}")
    except json.JSONDecodeError:
        return {}
    return decoded if isinstance(decoded, dict) else {}


def _nested(mapping: dict[str, Any], *keys: str, default: Any = None) -> Any:
    value: Any = mapping
    for key in keys:
        if not isinstance(value, dict):
            return default
        value = value.get(key)
    return default if value is None else value


def _event_rows(
    conn: sqlite3.Connection, event_types: Iterable[str]
) -> list[tuple[int, str, int, dict[str, Any]]]:
    selected = tuple(event_types)
    placeholders = ",".join("?" for _ in selected)
    rows = conn.execute(
        f"SELECT tick, type, entity_id, payload_json FROM events "
        f"WHERE type IN ({placeholders}) ORDER BY tick, id",
        selected,
    ).fetchall()
    return [(int(tick), str(kind), int(entity_id), _payload(data)) for tick, kind, entity_id, data in rows]


def _effective_count(counts: Counter[int]) -> float:
    total = sum(counts.values())
    if total <= 0:
        return 0.0
    entropy = -sum((count / total) * math.log(count / total) for count in counts.values())
    return math.exp(entropy)


def _effective_count_order2(counts: Counter[int]) -> float:
    total = sum(counts.values())
    if total <= 0:
        return 0.0
    concentration = sum((count / total) ** 2 for count in counts.values())
    return 1.0 / concentration


def _population_drawdown(population: list[int]) -> float:
    peak = 0
    worst = 0.0
    for value in population:
        peak = max(peak, value)
        if peak > 0:
            worst = max(worst, (peak - value) / peak)
    return worst


def _check(name: str, actual: Any, expected: str, passed: bool) -> dict[str, Any]:
    return {"name": name, "actual": actual, "expected": expected, "passed": bool(passed)}


def analyze_closure(
    telemetry: Path,
    thresholds: ClosureThresholds | None = None,
) -> dict[str, Any]:
    database = resolve_database_path(telemetry)
    limits = thresholds or ClosureThresholds()
    conn = sqlite3.connect(database)
    try:
        run_row = conn.execute(
            "SELECT run_id, schema_version, telemetry_profile, scenario_json FROM runs LIMIT 1"
        ).fetchone()
        if run_row is None:
            raise ValueError("telemetry database has no run metadata")
        run_id, schema_version, telemetry_profile, scenario_data = run_row
        scenario = _payload(scenario_data)

        tick_rows = conn.execute(
            "SELECT tick, creature_count, plant_count, births_delta, deaths_delta, "
            "births_total, deaths_total, wall_ms, anomaly_flags FROM ticks ORDER BY tick"
        ).fetchall()
        if not tick_rows:
            raise ValueError("telemetry database has no tick rows")

        event_rows = _event_rows(
            conn,
            (
                "entity_spawn",
                "entity_death",
                "offspring_first_feed",
                "offspring_matured",
                "population_rescue",
                "overpopulation_cull",
            ),
        )
        anomaly_rows = int(conn.execute("SELECT COUNT(*) FROM anomalies").fetchone()[0])
        energy_columns = {
            str(row[1]) for row in conn.execute("PRAGMA table_info(energy_accounting)")
        }
        required_energy_columns = {
            "primary_production",
            "consumer_demand",
            "assimilated_energy",
            "metabolic_movement_expenditure",
            "reproductive_investment",
            "nutrient_uptake",
            "nutrient_return",
            "edible_biomass_local_demand_ratio",
            "resource_recovery_ticks",
            "resource_recovery_active",
            "nitrogen_closure_error",
            "nitrogen_opening_discontinuity",
        }
        energy_summary = None
        if required_energy_columns.issubset(energy_columns):
            energy_summary = conn.execute(
                "SELECT COUNT(*), MAX(ABS(closure_error)), "
                "SUM(consumer_demand), SUM(primary_production), "
                "SUM(assimilated_energy), SUM(metabolic_movement_expenditure), "
                "SUM(reproductive_investment), SUM(nutrient_uptake), "
                "SUM(nutrient_return), MAX(resource_recovery_ticks), "
                "(SELECT resource_recovery_active FROM energy_accounting ORDER BY tick DESC LIMIT 1), "
                "MAX(ABS(nitrogen_closure_error)), "
                "MAX(ABS(nitrogen_opening_discontinuity)), "
                "MAX(MAX(herbivory_conversion, digestion_dissipation, predation_conversion, "
                "reproduction_conversion, lifecycle_adjustment, plant_seeding_adjustment)), "
                "MAX(ABS(population_control_adjustment)), MAX(ABS(god_tool_adjustment)), "
                "MAX(ABS(opening_discontinuity)), "
                "AVG(CASE WHEN consumer_demand > 0 "
                "THEN edible_biomass_local_demand_ratio END), "
                "MIN(CASE WHEN consumer_demand > 0 "
                "THEN edible_biomass_local_demand_ratio END) "
                "FROM energy_accounting"
            ).fetchone()
    finally:
        conn.close()

    ticks = [int(row[0]) for row in tick_rows]
    population = [int(row[1]) for row in tick_rows]
    plants = [int(row[2]) for row in tick_rows]
    first_tick = ticks[0]
    final_tick = ticks[-1]
    expected_rows = final_tick - first_tick + 1
    contiguous_ticks = first_tick == 0 and len(ticks) == expected_rows

    declared_initial_population = int(
        _nested(scenario, "scenario", "population", "initial_population", default=population[0])
    )
    initial_population = population[0] - int(tick_rows[0][3]) + int(tick_rows[0][4])
    scenario_floor = int(
        _nested(scenario, "scenario", "population", "min_viable_population", default=1)
    )
    population_floor = limits.min_population if limits.min_population is not None else scenario_floor
    selection_mode = str(
        _nested(scenario, "scenario", "ecological_selection", "mode", default="unknown")
    ).lower()
    energy_mode = str(
        _nested(scenario, "scenario", "evolution", "energy_economy_mode", default="unknown")
    ).lower()
    foraging_scaffold = str(
        _nested(scenario, "scenario", "brain_and_movement", "foraging_scaffold", default="unknown")
    ).lower()
    population_control = bool(
        _nested(scenario, "scenario", "population", "control_enabled", default=True)
    )

    spawns: dict[int, tuple[int, dict[str, Any]]] = {}
    deaths: dict[int, tuple[int, dict[str, Any]]] = {}
    first_feeds: dict[int, tuple[int, dict[str, Any]]] = {}
    matured: dict[int, tuple[int, dict[str, Any]]] = {}
    interventions = Counter()
    for tick, kind, entity_id, data in event_rows:
        if kind == "entity_spawn":
            spawns[entity_id] = (tick, data)
        elif kind == "entity_death":
            deaths[entity_id] = (tick, data)
        elif kind == "offspring_first_feed":
            first_feeds[entity_id] = (tick, data)
        elif kind == "offspring_matured":
            matured[entity_id] = (tick, data)
        else:
            interventions[kind] += 1

    living_offspring = {
        entity_id: spawn for entity_id, spawn in spawns.items() if entity_id not in deaths
    }
    observed_generations: dict[int, int] = {}
    generation_mismatches = 0
    for entity_id, (_, data) in spawns.items():
        parents = [int(data.get("parent_a", 0)), int(data.get("parent_b", 0))]
        parent_generations = [observed_generations.get(parent, 0) for parent in parents if parent != 0]
        observed_generation = 1 + max(parent_generations, default=0)
        observed_generations[entity_id] = observed_generation
        generation_mismatches += int(observed_generation != int(data.get("generation", -1)))
    living_generations = [observed_generations[entity_id] for entity_id in living_offspring]
    living_lineages = Counter(
        int(data.get("founder_lineage", 0))
        for _, data in living_offspring.values()
        if int(data.get("founder_lineage", 0)) > 0
    )
    founder_deaths = sum(
        1 for _, data in deaths.values() if int(data.get("generation", -1)) == 0
    )
    living_founders = max(0, initial_population - founder_deaths)

    eligible_for_maturity = {
        entity_id
        for entity_id, (birth_tick, _) in spawns.items()
        if birth_tick <= final_tick - limits.maturity_exposure_ticks
    }
    matured_eligible = eligible_for_maturity.intersection(matured)
    maturity_rate = len(matured_eligible) / max(1, len(eligible_for_maturity))
    eligible_for_first_feed = {
        entity_id for entity_id, (birth_tick, _) in spawns.items() if birth_tick < final_tick
    }
    successful_first_feeds = sum(
        1
        for entity_id, (_, data) in first_feeds.items()
        if entity_id in eligible_for_first_feed and not bool(data.get("death_before_feed", False))
    )
    first_feed_rate = successful_first_feeds / max(1, len(eligible_for_first_feed))

    late_start = first_tick + int((final_tick - first_tick + 1) * (1.0 - limits.late_window_fraction))
    late_rows = [row for row in tick_rows if int(row[0]) >= late_start]
    late_births = sum(int(row[3]) for row in late_rows)
    late_deaths = sum(int(row[4]) for row in late_rows)
    late_replacement_ratio = late_births / max(1, late_deaths)

    births = len(spawns)
    death_count = len(deaths)
    reconstructed_final = initial_population + births - death_count
    reported_final = population[-1]
    final_population_ratio = reported_final / max(1, initial_population)
    max_living_generation = max(living_generations, default=0)
    cause_counts = Counter(str(data.get("cause", "unknown")) for _, data in deaths.values())
    starvation_fraction = cause_counts["starvation"] / max(1, death_count)
    initial_plant_energy = 0.0
    final_plant_energy = 0.0
    minimum_plant_energy = 0.0
    if {
        "opening_plant_energy",
        "closing_plant_energy",
    }.issubset(energy_columns):
        conn = sqlite3.connect(database)
        try:
            plant_energy_row = conn.execute(
                "SELECT "
                "(SELECT opening_plant_energy FROM energy_accounting ORDER BY tick LIMIT 1), "
                "(SELECT closing_plant_energy FROM energy_accounting ORDER BY tick DESC LIMIT 1), "
                "MIN(closing_plant_energy) FROM energy_accounting"
            ).fetchone()
        finally:
            conn.close()
        if plant_energy_row is not None:
            initial_plant_energy = float(plant_energy_row[0] or 0.0)
            final_plant_energy = float(plant_energy_row[1] or 0.0)
            minimum_plant_energy = float(plant_energy_row[2] or 0.0)
    final_plant_ratio = final_plant_energy / max(1e-9, initial_plant_energy)
    maximum_drawdown = _population_drawdown(population)
    anomaly_tick_count = sum(1 for row in tick_rows if int(row[8]) != 0)
    population_cv = (
        statistics.pstdev(population) / max(1.0, statistics.fmean(population))
        if len(population) > 1
        else 0.0
    )

    checks = [
        _check(
            "complete_tick_span",
            {"first": first_tick, "last": final_tick, "rows": len(ticks)},
            f"contiguous ticks 0..{limits.required_ticks - 1} or longer",
            contiguous_ticks and final_tick + 1 >= limits.required_ticks,
        ),
        _check("selection_not_active", selection_mode, "off or shadow", selection_mode in {"off", "shadow"}),
        _check("no_population_rescue", interventions["population_rescue"], "0", interventions["population_rescue"] == 0),
        _check("no_overpopulation_cull", interventions["overpopulation_cull"], "0", interventions["overpopulation_cull"] == 0),
        _check("no_anomalies", anomaly_rows + anomaly_tick_count, "0", anomaly_rows == 0 and anomaly_tick_count == 0),
        _check("event_population_reconciles", reconstructed_final, str(reported_final), reconstructed_final == reported_final),
        _check("declared_initial_population_matches", declared_initial_population, str(initial_population), declared_initial_population == initial_population),
        _check("genealogy_generation_consistency", generation_mismatches, "0", generation_mismatches == 0),
        _check("population_floor", min(population), f">= {population_floor}", min(population) >= population_floor),
        _check("final_population_ratio", final_population_ratio, f">= {limits.min_final_population_ratio}", final_population_ratio >= limits.min_final_population_ratio),
        _check("living_generation_depth", max_living_generation, f">= {limits.min_living_generation}", max_living_generation >= limits.min_living_generation),
        _check("living_founder_lineages", len(living_lineages), f">= {limits.min_living_founder_lineages}", len(living_lineages) >= limits.min_living_founder_lineages),
        _check("late_replacement_ratio", late_replacement_ratio, f">= {limits.min_late_replacement_ratio}", late_replacement_ratio >= limits.min_late_replacement_ratio),
        _check("offspring_first_feed_rate", first_feed_rate, f">= {limits.min_first_feed_rate}", first_feed_rate >= limits.min_first_feed_rate),
        _check("eligible_offspring_maturity_rate", maturity_rate, f">= {limits.min_maturity_rate}", maturity_rate >= limits.min_maturity_rate),
        _check("resource_recovery", final_plant_ratio, f">= {limits.min_final_plant_ratio}", final_plant_ratio >= limits.min_final_plant_ratio),
        _check("population_drawdown", maximum_drawdown, f"<= {limits.max_population_drawdown}", maximum_drawdown <= limits.max_population_drawdown),
        _check("starvation_death_fraction", starvation_fraction, f"<= {limits.max_starvation_death_fraction}", starvation_fraction <= limits.max_starvation_death_fraction),
    ]
    if limits.require_founder_replacement:
        recovery_ticks = (
            -1.0
            if energy_summary is None or energy_summary[9] is None
            else float(energy_summary[9])
        )
        checks.extend(
            [
                _check("energy_economy_active", energy_mode, "v2_active", energy_mode == "v2_active"),
                _check(
                    "brain_controlled_foraging",
                    foraging_scaffold,
                    "input_only or off",
                    foraging_scaffold in {"input_only", "off"},
                ),
                _check("population_control_disabled", population_control, "false", not population_control),
                _check("lean_telemetry_profile", str(telemetry_profile), "lean", str(telemetry_profile).lower() == "lean"),
                _check(
                    "telemetry_schema_supports_local_food_cover",
                    int(schema_version),
                    ">= 20",
                    int(schema_version) >= 20,
                ),
                _check(
                    "proximal_ecosystem_flows_present",
                    0 if energy_summary is None else int(energy_summary[0]),
                    f">= {limits.required_ticks}",
                    energy_summary is not None and int(energy_summary[0]) >= limits.required_ticks,
                ),
                _check(
                    "energy_ledger_closes",
                    None if energy_summary is None else float(energy_summary[1] or 0.0),
                    "<= 1e-7 EU",
                    energy_summary is not None and float(energy_summary[1] or 0.0) <= 1e-7,
                ),
                _check(
                    "nitrogen_ledger_closes",
                    None if energy_summary is None else float(energy_summary[11] or 0.0),
                    "<= 1e-4 NU",
                    energy_summary is not None
                    and float(energy_summary[11] or 0.0) <= 1e-4,
                ),
                _check(
                    "no_nitrogen_discontinuity",
                    None if energy_summary is None else float(energy_summary[12] or 0.0),
                    "<= 1e-4 NU",
                    energy_summary is not None
                    and float(energy_summary[12] or 0.0) <= 1e-4,
                ),
                _check(
                    "internal_energy_flows_do_not_mint",
                    None if energy_summary is None else float(energy_summary[13] or 0.0),
                    "<= 1e-7 EU",
                    energy_summary is not None
                    and float(energy_summary[13] or 0.0) <= 1e-7,
                ),
                _check(
                    "no_population_or_god_energy_adjustment",
                    None
                    if energy_summary is None
                    else max(float(energy_summary[14] or 0.0),
                             float(energy_summary[15] or 0.0)),
                    "<= 1e-7 EU",
                    energy_summary is not None
                    and float(energy_summary[14] or 0.0) <= 1e-7
                    and float(energy_summary[15] or 0.0) <= 1e-7,
                ),
                _check(
                    "no_energy_discontinuity",
                    None if energy_summary is None else float(energy_summary[16] or 0.0),
                    "<= 1e-7 EU",
                    energy_summary is not None
                    and float(energy_summary[16] or 0.0) <= 1e-7,
                ),
                _check(
                    "grazing_pulse_recovered",
                    None if energy_summary is None else recovery_ticks,
                    ">= 0 ticks and no active recovery",
                    energy_summary is not None
                    and recovery_ticks >= 0.0
                    and int(energy_summary[10] or 0) == 0,
                ),
            ]
        )
        checks.append(_check("all_founders_replaced", living_founders, "0", living_founders == 0))

    # The score rewards several independent patterns; hard checks remain authoritative.
    soft_score = (
        0.15 * min(1.0, final_population_ratio)
        + 0.10 * min(1.0, min(population) / max(1.0, population_floor * 2.0))
        + 0.15 * min(1.0, late_replacement_ratio)
        + 0.13 * min(1.0, first_feed_rate)
        + 0.13 * min(1.0, maturity_rate)
        + 0.10 * min(1.0, _effective_count(living_lineages) / 8.0)
        + 0.08 * min(1.0, max_living_generation / 6.0)
        + 0.08 * min(1.0, final_plant_ratio)
        + 0.08 * (1.0 - starvation_fraction)
        - 0.05 * min(1.0, population_cv)
        - 0.05 * maximum_drawdown
    )
    failed_checks = [check["name"] for check in checks if not check["passed"]]
    return {
        "run_id": str(run_id),
        "database": str(database),
        "schema_version": int(schema_version),
        "telemetry_profile": str(telemetry_profile),
        "passed": not failed_checks,
        "failed_checks": failed_checks,
        "score": max(0.0, min(1.0, soft_score)),
        "thresholds": asdict(limits),
        "checks": checks,
        "metrics": {
            "first_tick": first_tick,
            "final_tick": final_tick,
            "initial_population": initial_population,
            "declared_initial_population": declared_initial_population,
            "final_population": reported_final,
            "minimum_population": min(population),
            "peak_population": max(population),
            "final_population_ratio": final_population_ratio,
            "births": births,
            "deaths": death_count,
            "founder_deaths": founder_deaths,
            "living_founders": living_founders,
            "living_offspring": len(living_offspring),
            "max_living_generation": max_living_generation,
            "living_founder_lineages": len(living_lineages),
            "effective_living_founder_lineages": _effective_count(living_lineages),
            "inverse_simpson_living_founder_lineages": _effective_count_order2(living_lineages),
            "late_window_start_tick": late_start,
            "late_births": late_births,
            "late_deaths": late_deaths,
            "late_replacement_ratio": late_replacement_ratio,
            "offspring_first_feed_rate": first_feed_rate,
            "offspring_eligible_for_first_feed": len(eligible_for_first_feed),
            "genealogy_generation_mismatches": generation_mismatches,
            "eligible_offspring": len(eligible_for_maturity),
            "eligible_offspring_maturity_rate": maturity_rate,
            "population_cv": population_cv,
            "maximum_population_drawdown": maximum_drawdown,
            "initial_plants": plants[0],
            "final_plants": plants[-1],
            "minimum_plants": min(plants),
            "initial_plant_energy": initial_plant_energy,
            "final_plant_energy": final_plant_energy,
            "minimum_plant_energy": minimum_plant_energy,
            "final_plant_ratio": final_plant_ratio,
            "mean_tick_wall_ms": statistics.fmean(float(row[7]) for row in tick_rows),
            "selection_mode": selection_mode,
            "energy_economy_mode": energy_mode,
            "foraging_scaffold": foraging_scaffold,
            "population_control_enabled": population_control,
            "consumer_demand_primary_production_ratio": (
                float(energy_summary[2] or 0.0) / float(energy_summary[3])
                if energy_summary is not None and float(energy_summary[3] or 0.0) > 0.0
                else 0.0
            ),
            "assimilated_expenditure_ratio": (
                float(energy_summary[4] or 0.0) / float(energy_summary[5])
                if energy_summary is not None and float(energy_summary[5] or 0.0) > 0.0
                else 0.0
            ),
            "reproductive_investment_net_intake_ratio": (
                float(energy_summary[6] or 0.0) / float(energy_summary[4])
                if energy_summary is not None and float(energy_summary[4] or 0.0) > 0.0
                else 0.0
            ),
            "mean_edible_biomass_local_demand_ratio": (
                float(energy_summary[17])
                if energy_summary is not None and energy_summary[17] is not None
                else 0.0
            ),
            "minimum_edible_biomass_local_demand_ratio": (
                float(energy_summary[18])
                if energy_summary is not None and energy_summary[18] is not None
                else 0.0
            ),
            "nutrient_uptake_return_ratio": (
                float(energy_summary[7] or 0.0) / float(energy_summary[8])
                if energy_summary is not None and float(energy_summary[8] or 0.0) > 0.0
                else 0.0
            ),
            "resource_recovery_ticks": (
                float(energy_summary[9])
                if energy_summary is not None and energy_summary[9] is not None
                else -1.0
            ),
            "max_nitrogen_closure_error": (
                float(energy_summary[11] or 0.0)
                if energy_summary is not None
                else None
            ),
            "death_causes": dict(sorted(cause_counts.items())),
            "starvation_death_fraction": starvation_fraction,
        },
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Evaluate autonomous generational closure from Lean telemetry.")
    parser.add_argument("telemetry", type=Path)
    parser.add_argument("--stage", choices=("screen", "optimize", "validate"), default="validate")
    parser.add_argument("--required-ticks", type=int, default=14_400)
    parser.add_argument("--min-population", type=int)
    parser.add_argument("--out-json", type=Path)
    args = parser.parse_args()

    limits = ClosureThresholds.for_stage(args.stage, args.required_ticks)
    if args.min_population is not None:
        limits = replace(limits, min_population=args.min_population)
    report = analyze_closure(args.telemetry, limits)
    if args.out_json:
        save_summary_json(args.out_json, report)
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0 if report["passed"] else 2


if __name__ == "__main__":
    raise SystemExit(main())
