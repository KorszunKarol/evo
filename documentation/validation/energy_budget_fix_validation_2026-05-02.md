# Energy Budget Fix Validation - 2026-05-02

## Scope

This note validates the first roadmap item from
`documentation/validation/deep_systems_multi_agent_audit_report_2026-05-01.md`:
fixing the reserve-reproduction energy exploit before continuing with boundary
camping and predation.

The change is intentionally narrow:

- offspring starting energy now comes from parent investment with 80% efficiency
  and is capped by the offspring's phenotype `max_energy`
- `successful_feeds` now requires a meaningful net gain of at least `0.05`,
  so tiny positive feeding events do not satisfy the reproduction experience gate

## Code Changes

- `sim/src/reproduction_system.cpp`
  - added `OffspringStartingEnergy(investment_energy, child_max_energy)`
  - asexual offspring energy is now `energy_threshold * 0.5 * 0.8`
  - sexual offspring energy is now `(parent_a_cost + parent_b_cost) * 0.8`
  - both paths clamp child energy to child `max_energy`
- `sim/src/environment/feeding_system.cpp`
  - `EcologicalFitnessLedgerComponent::successful_feeds` increments only when
    net feeding gain is at least `0.05`
- `tests/sim/test_reproduction_determinism.cpp`
  - asserts sexual child energy comes from parent investment
- `tests/sim/test_density_reproduction.cpp`
  - asserts reserve-only asexual reproduction is blocked by the feeding gate and
    validates child energy after the gate is met
- `tests/sim/test_integration_system_ordering.cpp`
  - asserts tiny positive feeding events do not count as successful feeds

## Verification

Build target used before the validation run:

```bash
cmake --build --preset linux-release --target sim_tests sim_app -j 2
```

Focused tests:

```bash
ctest --test-dir build/linux-release --output-on-failure -R "ReproductionDeterminism|DensityReproduction|IntegrationSystemOrdering"
```

Result: `22/22` passed.

Full suite:

```bash
ctest --test-dir build/linux-release --output-on-failure
```

Result: `249/249` passed.

## Telemetry Artifacts

Main calibrated probe:

`output/autonomous_strategy_validation/energy_budget_fix_20260502_003235`

Per-mode artifacts:

- `output/autonomous_strategy_validation/energy_budget_fix_20260502_003235/energyfix_off_A_3000`
- `output/autonomous_strategy_validation/energy_budget_fix_20260502_003235/energyfix_input_only_A_3000`
- `output/autonomous_strategy_validation/energy_budget_fix_20260502_003235/energyfix_full_override_A_3000`

Earlier overstrict threshold probe:

`output/autonomous_strategy_validation/energy_budget_fix_20260502_002900`

The overstrict probe used a `1.0` successful-feed threshold and killed all
reproduction because current event-scale feeding gains top out around `0.21`.
The calibrated threshold is therefore `0.05`.

Previous comparison baseline:

`output/autonomous_strategy_validation/min_feed_gate_20260501_233219`

## Calibrated Probe Summary

All three modes used:

- `SIM_PRESET=patch_autonomous_strategy_validation`
- `EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS=5`
- `EVOL_GENOME_SEED=4242`
- `EVOL_REPRODUCTION_SEED=4343`
- `SIM_TERRAIN_SEED=4444`
- `SIM_PLANT_SEED=4545`
- `SIM_STEPS=3000`
- `SIM_TELEMETRY_PROFILE=forensic`

| Mode | Final tick | Creatures | Plants | Births | Deaths | Mean energy | Feeding events | Last feed tick | Min parent feeds | Min meaningful feeds | Avg meaningful feeds | Births below gate | Gen1 children that fed | Edge fraction |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `off` | 2999 | 25 | 630 | 21 | 156 | 232.66 -> 207.20 | 13,505 | 2910 | 8 | 5 | 194.52 | 0 | 4/21 | 0.500 |
| `input_only` | 2999 | 27 | 627 | 22 | 155 | 232.66 -> 199.90 | 15,721 | 2999 | 8 | 8 | 269.05 | 0 | 6/22 | 0.593 |
| `full_override` | 2999 | 33 | 369 | 26 | 153 | 232.66 -> 214.12 | 89,995 | 2999 | 687 | 625 | 1376.00 | 0 | 14/26 | 0.121 |

Previous min-feed baseline had energy inflation:

| Mode | Births before | Mean energy before |
| --- | ---: | ---: |
| `off` | 24 | 232.66 -> 439.70 |
| `input_only` | 24 | 232.66 -> 417.82 |
| `full_override` | 36 | 232.66 -> 419.58 |

After this fix, mean energy declines in all three modes rather than rising.
This is the main positive signal: reproduction no longer mints large free
offspring energy from phenotype `max_energy`.

## Timing

Forensic telemetry is expensive, so the absolute `telemetry` p95/p99 numbers are
not representative of a sampled production profile. The patch ecology hot
systems are still comfortably under the success thresholds.

| Mode | System | p95 ms | p99 ms |
| --- | --- | ---: | ---: |
| `off` | `telemetry` | 21.451914 | 55.129049 |
| `off` | `feeding` | 3.443791 | 4.957205 |
| `off` | `physics` | 0.781733 | 1.002604 |
| `off` | `patch_resources` | 0.013657 | 0.023627 |
| `off` | `patch_impact_resolve` | 0.019601 | 0.033470 |
| `input_only` | `telemetry` | 22.701529 | 66.641448 |
| `input_only` | `feeding` | 3.851411 | 6.247008 |
| `input_only` | `physics` | 1.043864 | 1.586217 |
| `input_only` | `patch_resources` | 0.020852 | 0.032971 |
| `input_only` | `patch_impact_resolve` | 0.029415 | 0.052753 |
| `full_override` | `telemetry` | 19.667556 | 78.485226 |
| `full_override` | `feeding` | 12.249665 | 14.186806 |
| `full_override` | `physics` | 0.866110 | 1.151139 |
| `full_override` | `patch_resources` | 0.017553 | 0.031478 |
| `full_override` | `patch_impact_resolve` | 0.034842 | 0.057995 |

Success thresholds:

- `patch_resources p95 < 0.5 ms`: passed in all modes
- `patch_impact_resolve p95 < 0.3 ms`: passed in all modes

## Warnings And Remaining Failures

Every calibrated probe still has one critical anomaly:

`patch_report_movement_without_payoff`

The patch ecology reports remain red:

- `off`: `passed=false`, mature offspring `0`
- `input_only`: `passed=false`, mature offspring `0`
- `full_override`: `passed=false`, mature offspring `0`

This should not be hidden behind the improved energy accounting. The exploit is
substantially reduced, but autonomous ecology is still not validated.

The next blocker is boundary camping:

- `off`: final edge fraction `0.500`
- `input_only`: final edge fraction `0.593`
- `full_override`: final edge fraction `0.121`

`off` and `input_only` still strand too many creatures at the world boundary,
which explains why movement is expensive without producing mature ecological
payoff.

## Conclusion

The energy-budget bug is fixed enough to unblock the next sprint:

- child energy is now parent-investment-backed
- reserve-only reproduction no longer passes without meaningful feeding history
- all targeted and full tests pass
- telemetry shows energy no longer inflates across the 3000-tick autonomous
  strategy probe

This is mechanically working, but not robustly validated autonomous ecology.
The next implementation target should be boundary camping, then predation.
