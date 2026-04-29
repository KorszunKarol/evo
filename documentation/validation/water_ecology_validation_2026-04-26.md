# Water Ecology Validation - 2026-04-26

## Scope

Implemented hydration plus plant-water ecology as a real simulation mechanic, not just telemetry fields.

Core additions:
- Creature hydration state, drink intent, dehydration physiology, and dehydration death cause.
- Plant water availability, drought stress, and growth multiplier.
- Soil water recharge/evaporation from the water map.
- Water perception inputs for brains.
- `SIM_PRESET=water_ecology` plus env controls for mild and stress validation.
- SQLite telemetry for drink events, dehydration deaths, aggregate hydration, and plant water stress.
- Matched-seed validation runner: `experiments/water_ecology_matrix.py`.

## Verification Commands

```bash
cmake --build build/linux-debug --target sim_tests sim_app -j 4
ctest --test-dir build/linux-debug -R "(WaterEcology|BiomeWater|PlantSpecies|ScenarioBootstrap|RuntimeContracts|Telemetry)" --output-on-failure
python3 -m py_compile experiments/water_ecology_matrix.py
```

All targeted checks passed:
- 41/41 focused CTest tests passed.
- New `WaterEcology.*` tests passed for deterministic hydration drain, drinking refill, dehydration death, and plant drought growth suppression.

## Real-Simulation Validation

Default/mild campaign:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
WATER_ECOLOGY_STEPS=1800 \
WATER_ECOLOGY_SEEDS=1,2,3 \
python3 experiments/water_ecology_matrix.py \
  experiments/results/water_ecology/20260426_hydration_plant_water_validation_v2
```

Stress/matter campaign:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
WATER_ECOLOGY_STEPS=1800 \
WATER_ECOLOGY_SEEDS=1,2,3 \
WATER_ECOLOGY_CASES=baseline,dry_full \
python3 experiments/water_ecology_matrix.py \
  experiments/results/water_ecology/20260426_hydration_plant_water_stress_validation
```

Primary artifacts:
- `experiments/results/water_ecology/20260426_hydration_plant_water_validation_v2/summary.json`
- `experiments/results/water_ecology/20260426_hydration_plant_water_validation_v2/reports/findings.md`
- `experiments/results/water_ecology/20260426_hydration_plant_water_stress_validation/summary.json`
- `experiments/results/water_ecology/20260426_hydration_plant_water_stress_validation/reports/findings.md`

## Result

The system matters under matched stress:

| case | births | creatures | plants | drink events | dehydration deaths | p10 hydration | plant stress | drought plants |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| baseline | 12.7 | 46.7 | 698.3 | 0.0 | 0.0 | 1.000 | 0.000 | 0.0 |
| dry_full | 4.3 | 20.7 | 702.0 | 0.0 | 25.7 | 0.561 | 0.523 | 355.7 |

Mean paired dry-full deltas vs baseline:
- births: -8.3
- final creatures: -26.0
- final plants: +3.7
- deaths: +17.7

Per-seed final creature deltas:
- seed 1: 12 vs 49
- seed 2: 30 vs 42
- seed 3: 20 vs 49

## Interpretation

Hydration and plant-water ecology are not dead fields. Under pressure, they change survival, reproduction, plant stress, and final population.

The important caveat is autonomous drinking: the matched campaigns produced zero `drink_event` rows. The unit-level drinking mechanism works, but current random/evolving behavior does not reliably move creatures into drinkable water within the 1800-tick validation window. The next system-level improvement should therefore not be more hydration plumbing; it should be a behavioral affordance that lets evolution exploit water: stronger water sensors, thirst-conditioned action pressure, or a non-scripted water-seeking learning/scaffold experiment.

## Recommendation

Keep the water ecology system. It passes the "could matter in a real simulation" test.

Do not declare the drinking behavior solved. The next validation should use a matched `baseline/full/water-seeking-affordance` campaign and promote only if drink events and survival improve without simply teleporting or hard-scripting creatures to water.
