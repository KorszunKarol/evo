from __future__ import annotations

import json
import sqlite3
import tempfile
import unittest
from pathlib import Path

from evolution_telemetry.calibrate_closure import (
    _failure_probability_upper95,
    aggregate_replicates,
    morris_design,
    seed_environment,
)
from evolution_telemetry.generational_closure import ClosureThresholds, analyze_closure


class GenerationalClosureTest(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.database = Path(self.temp.name) / "telemetry.sqlite"
        self._create_database(selection_mode="shadow", reported_generation=1)

    def tearDown(self) -> None:
        self.temp.cleanup()

    def _create_database(self, *, selection_mode: str, reported_generation: int) -> None:
        scenario = {
            "scenario": {
                "population": {
                    "initial_population": 2,
                    "min_viable_population": 1,
                    "control_enabled": False,
                },
                "ecological_selection": {"mode": selection_mode},
                "evolution": {"energy_economy_mode": "v2_active"},
                "brain_and_movement": {"foraging_scaffold": "input_only"},
            }
        }
        conn = sqlite3.connect(self.database)
        conn.executescript(
            """
            CREATE TABLE runs(run_id TEXT, schema_version INTEGER, telemetry_profile TEXT, scenario_json TEXT);
            CREATE TABLE ticks(
              tick INTEGER, creature_count INTEGER, plant_count INTEGER,
              births_delta INTEGER, deaths_delta INTEGER, births_total INTEGER,
              deaths_total INTEGER, wall_ms REAL, anomaly_flags INTEGER
            );
            CREATE TABLE events(
              id INTEGER PRIMARY KEY, tick INTEGER, type TEXT, entity_id INTEGER, payload_json TEXT
            );
            CREATE TABLE anomalies(tick INTEGER);
            CREATE TABLE energy_accounting(
              tick INTEGER, closure_error REAL, primary_production REAL,
              consumer_demand REAL, assimilated_energy REAL,
              metabolic_movement_expenditure REAL, reproductive_investment REAL,
              nutrient_uptake REAL, nutrient_return REAL,
              resource_recovery_ticks REAL, resource_recovery_active INTEGER,
              nitrogen_closure_error REAL, nitrogen_opening_discontinuity REAL,
              herbivory_conversion REAL, digestion_dissipation REAL,
              predation_conversion REAL, reproduction_conversion REAL,
              lifecycle_adjustment REAL, plant_seeding_adjustment REAL,
              population_control_adjustment REAL, god_tool_adjustment REAL,
              opening_discontinuity REAL,
              edible_biomass_local_demand_ratio REAL,
              opening_plant_energy REAL, closing_plant_energy REAL
            );
            """
        )
        conn.execute("INSERT INTO runs VALUES(?, ?, ?, ?)", ("fixture", 20, "lean", json.dumps(scenario)))
        populations = [2, 3, 2, 1, 1, 1, 1, 1, 1, 1]
        plants = [10] * 10
        births = [0, 1] + [0] * 8
        deaths = [0, 0, 1, 1] + [0] * 6
        for tick in range(10):
            conn.execute(
                "INSERT INTO ticks VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)",
                (tick, populations[tick], plants[tick], births[tick], deaths[tick], int(tick >= 1), int(tick >= 2) + int(tick >= 3), 1.0, 0),
            )
            conn.execute(
                "INSERT INTO energy_accounting VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                (tick, 0.0, 1.0, 0.8, 0.5, 0.4, 0.1, 0.02, 0.02,
                 0.0, 0, 0.0, 0.0, 0.0, -0.1, -0.1, 0.0, 0.0, 0.0,
                 0.0, 0.0, 0.0, 12.0, 100.0, 100.0),
            )
        events = [
            (1, 1, "entity_spawn", 3, {"parent_a": 1, "parent_b": 0, "generation": reported_generation, "founder_lineage": 1}),
            (2, 2, "offspring_first_feed", 3, {"death_before_feed": False}),
            (3, 2, "offspring_matured", 3, {}),
            (4, 2, "entity_death", 1, {"generation": 0, "cause": "old_age"}),
            (5, 3, "entity_death", 2, {"generation": 0, "cause": "old_age"}),
        ]
        for event_id, tick, kind, entity_id, payload in events:
            conn.execute("INSERT INTO events VALUES(?, ?, ?, ?, ?)", (event_id, tick, kind, entity_id, json.dumps(payload)))
        conn.commit()
        conn.close()

    def _thresholds(self) -> ClosureThresholds:
        return ClosureThresholds(
            required_ticks=10,
            min_population=1,
            min_final_population_ratio=0.25,
            min_living_generation=1,
            min_living_founder_lineages=1,
            min_late_replacement_ratio=0.0,
            min_first_feed_rate=1.0,
            min_maturity_rate=1.0,
            min_final_plant_ratio=1.0,
            max_population_drawdown=0.8,
            max_starvation_death_fraction=0.0,
            maturity_exposure_ticks=0,
        )

    def test_complete_founder_replacement_passes(self) -> None:
        report = analyze_closure(self.database, self._thresholds())
        self.assertTrue(report["passed"], report["failed_checks"])
        self.assertEqual(report["metrics"]["living_founders"], 0)
        self.assertEqual(report["metrics"]["max_living_generation"], 1)

    def test_active_selection_and_inconsistent_genealogy_fail(self) -> None:
        self.database.unlink()
        self._create_database(selection_mode="active", reported_generation=2)
        report = analyze_closure(self.database, self._thresholds())
        self.assertIn("selection_not_active", report["failed_checks"])
        self.assertIn("genealogy_generation_consistency", report["failed_checks"])

    def test_nitrogen_residual_and_internal_mint_fail(self) -> None:
        conn = sqlite3.connect(self.database)
        conn.execute(
            "UPDATE energy_accounting SET nitrogen_closure_error=0.5, "
            "reproduction_conversion=0.25 WHERE tick=4"
        )
        conn.commit()
        conn.close()

        report = analyze_closure(self.database, self._thresholds())
        self.assertIn("nitrogen_ledger_closes", report["failed_checks"])
        self.assertIn("internal_energy_flows_do_not_mint", report["failed_checks"])


class CalibrationDesignTest(unittest.TestCase):
    def test_zero_failure_risk_bound_requires_many_seeds(self) -> None:
        self.assertAlmostEqual(_failure_probability_upper95(0, 64), 0.04573, places=4)

    def test_seed_bundle_is_stable_and_changes_as_a_block(self) -> None:
        first = seed_environment(2025)
        self.assertEqual(first, seed_environment(2025))
        self.assertNotEqual(first, seed_environment(2026))
        self.assertEqual(len(set(first.values())), len(first))

    def test_morris_design_has_one_edge_per_dimension_per_trajectory(self) -> None:
        points, edges = morris_design(dimensions=4, trajectories=3, levels=6, seed=7)
        self.assertEqual(len(points), 15)
        self.assertEqual(len(edges), 12)
        self.assertTrue(all(bool((point >= 0).all() and (point <= 1).all()) for point in points))

    def test_risk_aggregation_requires_every_seed(self) -> None:
        reports = [
            {"score": 0.8, "exit_code": 0, "passed": True, "master_seed": 1, "condition": "default"},
            {"score": 0.7, "exit_code": 0, "passed": False, "master_seed": 2, "condition": "default"},
        ]
        summary = aggregate_replicates("candidate", {"x": 1.0}, reports)
        self.assertFalse(summary["feasible"])
        self.assertEqual(summary["pass_fraction"], 0.5)
        self.assertLess(summary["optimization_target"], summary["robust_score"])


if __name__ == "__main__":
    unittest.main()
