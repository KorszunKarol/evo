# Predation Activation Validation - 2026-05-11

## Scope

This note validates the third high-leverage ecology blocker from
`documentation/validation/deep_systems_multi_agent_audit_report_2026-05-01.md`:
predation existed structurally, but produced no trophic deaths and no carnivore
feeding.

The goal was not to maximize predator kills. The goal was to introduce real,
bounded trophic pressure without turning the autonomous validation preset into a
predator collapse scenario.

## Code Changes

- `sim/src/scenario.cpp`
  - `patch_autonomous_strategy_validation` now uses:
    - `predation_damage_scale = 1.20`
    - `attack_cooldown_scale = 0.90`
    - `predation_locomotion_pursuit_blend = 0.70`
- `sim/src/environment/feeding_system.cpp`
  - carnivores ignore prey with `LifecycleComponent::reproduction_allowed == false`
  - this prevents predators from spending the trophic pathway on newborn/immature
    prey that provide little ecological payoff
- `tests/sim/test_advanced_predation.cpp`
  - added a sustained multi-hit predation regression
  - added an immature-prey exclusion regression
- `tests/sim/test_scenarios.cpp`
  - locks the autonomous validation predation tuning

## Verification

Build:

```bash
cmake --build --preset linux-release --target sim_tests sim_app -j 2
```

Focused tests:

```bash
ctest --test-dir build/linux-release --output-on-failure -R "AdvancedPredation|ScenarioTests|ScenarioResolution|LocomotionSystem"
```

Result: `21/21` passed.

Full suite:

```bash
ctest --test-dir build/linux-release --output-on-failure
```

Result: `254/254` passed.

## Telemetry Artifacts

Main calibrated probe:

`output/autonomous_strategy_validation/predation_activation4_20260511_184007`

Per-mode artifacts:

- `output/autonomous_strategy_validation/predation_activation4_20260511_184007/predation4_off_A_3000`
- `output/autonomous_strategy_validation/predation_activation4_20260511_184007/predation4_input_only_A_3000`
- `output/autonomous_strategy_validation/predation_activation4_20260511_184007/predation4_full_override_A_3000`

Comparison baseline:

`output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837`

Over-hot tuning attempts:

- `output/autonomous_strategy_validation/predation_activation_20260511_182742`
- `output/autonomous_strategy_validation/predation_activation2_20260511_183130`
- `output/autonomous_strategy_validation/predation_activation3_20260511_183537`

The heavy SQLite DBs from the over-hot attempts were deleted to preserve disk
space after metrics were extracted. Their `run.log`, `exit_code.txt`, and patch
ecology reports remain.

## Matched Probe Summary

All modes used:

- `SIM_PRESET=patch_autonomous_strategy_validation`
- `EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS=5`
- `EVOL_GENOME_SEED=4242`
- `EVOL_REPRODUCTION_SEED=4343`
- `SIM_TERRAIN_SEED=4444`
- `SIM_PLANT_SEED=4545`
- `SIM_STEPS=3000`
- `SIM_TELEMETRY_PROFILE=forensic`

Before this change, the boundary-fixed baseline had zero predation deaths and
zero carnivore feeding in every mode.

| Mode | Predation deaths before | Carnivore feeds before | Predation deaths after | Carnivore feeds after | Carnivore predators fed | Carnivore energy gained | Min predation death age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `off` | 0 | 0 | 2 | 2 | 2 | 0.27 | 26.22 |
| `input_only` | 0 | 0 | 6 | 6 | 6 | 0.83 | 26.83 |
| `full_override` | 0 | 0 | 3 | 3 | 3 | 0.48 | 36.17 |

Final ecology:

| Mode | Final tick | Creatures | Plants | Births | Deaths | Death causes | Mean energy | Edge <=10m | Report |
| --- | ---: | ---: | ---: | ---: | ---: | --- | ---: | ---: | --- |
| `off` | 2999 | 20 | 773 | 6 | 146 | predation 2, starvation 144 | 336.82 | 0.000 | red |
| `input_only` | 2999 | 18 | 711 | 7 | 149 | predation 6, starvation 143 | 367.24 | 0.000 | red |
| `full_override` | 2999 | 29 | 317 | 25 | 156 | predation 3, starvation 153 | 243.40 | 0.000 | red |

The previous over-hot calibrations proved the path could produce predation, but
they were too disruptive:

- `predation_activation_20260511_182742`: 35/44/40 predation deaths
- `predation_activation2_20260511_183130`: 24/32/27 predation deaths
- `predation_activation3_20260511_183537`: 21/19/24 predation deaths

Those settings suppressed reproduction and made the validation less useful. The
final calibration is intentionally weaker.

## Timing

| Mode | System | p95 ms | p99 ms |
| --- | --- | ---: | ---: |
| `off` | `telemetry` | 20.050331 | 52.290824 |
| `off` | `feeding` | 3.315750 | 5.277181 |
| `off` | `physics` | 0.837537 | 1.013359 |
| `off` | `patch_resources` | 0.009580 | 0.018967 |
| `off` | `patch_impact_resolve` | 0.014097 | 0.023128 |
| `input_only` | `telemetry` | 19.064282 | 81.430541 |
| `input_only` | `feeding` | 3.489815 | 4.869553 |
| `input_only` | `physics` | 0.779993 | 0.978251 |
| `input_only` | `patch_resources` | 0.006834 | 0.013770 |
| `input_only` | `patch_impact_resolve` | 0.012695 | 0.022335 |
| `full_override` | `telemetry` | 18.361787 | 116.482530 |
| `full_override` | `feeding` | 12.808858 | 14.595044 |
| `full_override` | `physics` | 0.785980 | 0.950729 |
| `full_override` | `patch_resources` | 0.012404 | 0.021575 |
| `full_override` | `patch_impact_resolve` | 0.022727 | 0.038043 |

Patch ecology hot-path thresholds remain comfortably passed:

- `patch_resources p95 < 0.5 ms`: passed in all modes
- `patch_impact_resolve p95 < 0.3 ms`: passed in all modes

## Warnings And Remaining Failures

All three final calibrated probes remain red with:

`patch_report_movement_without_payoff`

No mode produced mature offspring in this 3000-tick predation run. That is an
important regression relative to the boundary-only `full_override` run, which
had one mature offspring and passed the patch report.

This means predation is mechanically active, but the ecology is not robustly
validated. The simulation now has real trophic pressure, but autonomous movement
and feeding still do not convert into reliable mature offspring.

## Conclusion

Predation is no longer dormant:

- predation deaths are present
- carnivore feeding events are present
- predators no longer waste the pathway on immature lifecycle prey
- unit and full test suites pass

This is mechanically working, not robustly validated. The next highest-leverage
move is to make autonomous feeding/movement produce enough payoff under this
new pressure, probably by improving the patch/food directional signal rather
than increasing predator strength further.
