# Boundary Return Validation - 2026-05-02

## Scope

This note validates the second roadmap item from
`documentation/validation/deep_systems_multi_agent_audit_report_2026-05-01.md`:
reducing autonomous boundary camping without adding hidden foraging steering.

The implemented rule is a deterministic soft physical return zone near the
terrain boundary. It applies inward velocity inside a 16m margin, then caps
planar speed to the existing 12m/s limit. This is a world-physics constraint,
not a plant-navigation scaffold.

## Code Changes

- `sim/src/physics_system.cpp`
  - added `apply_soft_boundary_return`
  - added `cap_planar_speed`
  - world-bound enforcement now pushes dynamic bodies back inward inside the
    soft boundary margin and caps speed after the correction
- `tests/sim/test_physics_world_bounds.cpp`
  - added `SoftBoundaryReturnPushesBodiesBackIntoDomain`

## Verification

Build:

```bash
cmake --build --preset linux-release --target sim_tests sim_app -j 2
```

Focused tests:

```bash
ctest --test-dir build/linux-release --output-on-failure -R "PhysicsWorldBounds|ReproductionDeterminism|DensityReproduction|IntegrationSystemOrdering"
```

Result: `24/24` passed.

Full suite:

```bash
ctest --test-dir build/linux-release --output-on-failure
```

Result: `250/250` passed.

## Telemetry Artifacts

Main boundary probe:

`output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837`

Per-mode artifacts:

- `output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837/boundary2_off_A_3000`
- `output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837/boundary2_input_only_A_3000`
- `output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837/boundary2_full_override_A_3000`

Comparison baseline:

`output/autonomous_strategy_validation/energy_budget_fix_20260502_003235`

Discarded tuning probe:

`output/autonomous_strategy_validation/boundary_return_fix_20260502_004417`

The discarded probe used a 6m soft-return margin. It removed literal `<=5m`
edge pinning, but creatures still packed around 6-9m from the boundary. Its
heavy SQLite DBs were deleted to recover disk space; its reports and logs were
left in place.

## Matched Probe Summary

All modes used the same seeds and settings as the energy-budget validation:

- `SIM_PRESET=patch_autonomous_strategy_validation`
- `EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS=5`
- `EVOL_GENOME_SEED=4242`
- `EVOL_REPRODUCTION_SEED=4343`
- `SIM_TERRAIN_SEED=4444`
- `SIM_PLANT_SEED=4545`
- `SIM_STEPS=3000`
- `SIM_TELEMETRY_PROFILE=forensic`

| Mode | Final tick | Creatures | Plants | Births | Deaths | Mean energy | Feeding events | Last feed tick | Min meaningful parent feeds | Births below gate | Gen1 children that fed | Edge <=5m | Edge <=10m | Edge <=16m | Median edge distance | Report |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| `off` | 2999 | 26 | 635 | 21 | 155 | 198.05 | 13,846 | 2999 | 8 | 0 | 3/21 | 0.000 | 0.000 | 0.154 | 21.40 | red |
| `input_only` | 2999 | 27 | 626 | 24 | 157 | 197.33 | 16,139 | 2598 | 8 | 0 | 8/24 | 0.000 | 0.000 | 0.185 | 17.68 | red |
| `full_override` | 2999 | 33 | 331 | 26 | 153 | 223.99 | 91,896 | 2999 | 652 | 0 | 16/26 | 0.000 | 0.000 | 0.030 | 71.02 | green |

Before the boundary fix:

| Mode | Edge <=5m | Edge <=10m | Median edge distance | Report |
| --- | ---: | ---: | ---: | --- |
| `off` | 0.500 | 0.538 | 5.90 | red |
| `input_only` | 0.593 | 0.630 | 4.14 | red |
| `full_override` | 0.121 | 0.121 | 66.84 | red |

After the boundary fix:

- literal edge camping is eliminated in all modes at the `<=5m` and `<=10m`
  thresholds
- autonomous `off` and `input_only` remain ecologically red, but no longer
  because half the population is pinned on the boundary
- `full_override` now passes the patch ecology report with no anomalies and one
  mature offspring

## Timing

| Mode | System | p95 ms | p99 ms |
| --- | --- | ---: | ---: |
| `off` | `telemetry` | 20.323745 | 68.510598 |
| `off` | `feeding` | 3.370268 | 4.943802 |
| `off` | `physics` | 0.729125 | 0.839699 |
| `off` | `patch_resources` | 0.009471 | 0.015610 |
| `off` | `patch_impact_resolve` | 0.017524 | 0.025951 |
| `input_only` | `telemetry` | 19.575388 | 50.565169 |
| `input_only` | `feeding` | 3.084103 | 4.758825 |
| `input_only` | `physics` | 0.697850 | 0.819689 |
| `input_only` | `patch_resources` | 0.009630 | 0.016194 |
| `input_only` | `patch_impact_resolve` | 0.016495 | 0.023946 |
| `full_override` | `telemetry` | 18.539817 | 69.937474 |
| `full_override` | `feeding` | 11.472178 | 13.101543 |
| `full_override` | `physics` | 0.731571 | 0.854838 |
| `full_override` | `patch_resources` | 0.011553 | 0.023877 |
| `full_override` | `patch_impact_resolve` | 0.027012 | 0.041201 |

Success thresholds:

- `patch_resources p95 < 0.5 ms`: passed in all modes
- `patch_impact_resolve p95 < 0.3 ms`: passed in all modes

## Warnings And Remaining Failures

`off` and `input_only` still have one critical anomaly:

`patch_report_movement_without_payoff`

They also still have `mature_offspring = 0` at 3000 ticks. The system is no
longer behaviorally dead because creatures are stuck on the boundary, but fully
autonomous patch strategy is still not validated.

`full_override` is now green:

- `passed=true`
- `mature_offspring=1`
- no anomaly rows

## Conclusion

Boundary camping is fixed as a physical containment problem. This does not prove
autonomous foraging, because the no-scaffold modes still fail movement payoff
and mature-offspring gates. The next implementation target should be predation
activation and/or a deeper autonomous-control loop that turns patch sensors and
memory into reliable feeding payoff without restoring hardcoded plant steering.
