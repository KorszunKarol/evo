# Water/Food Tradeoff Validation - 2026-04-26

## Mission

This is the completion note for the live-simulation depth handoff in
`documentation/validation/live_simulation_depth_analysis_handoff_2026-04-26.md`.

The handoff warned that the previous water/movement smoke was not decisive:
creatures remained viable, but hydration pressure was too weak to prove that
water, food, locomotion, and reproduction were interacting as a real ecological
tradeoff. The goal here was to turn that into a repeatable acceptance gate.

## Result

Decision: **PASS**.

The new `water_food_tradeoff` preset now creates a non-collapsing live ecology
where:

- thirst pressure is visible in telemetry,
- creatures drink enough for water response to be measurable,
- reproduction reaches the ready/attempt/success funnel,
- starvation still competes with water pressure instead of water being the only
  scripted outcome,
- the soft water scaffold improves aggregate water response without becoming a
  hard-coded survival script,
- motor cost remains in the same range as other core systems.

This is not a final ecology solution. It is a focused validation microcosm that
keeps the pressure visible enough to catch shallow behavior regressions.

## Code Changes

New scenario and preset:

- `sim/include/evolution/sim/scenario.h`
- `sim/src/scenario.cpp`
- `sim/src/main.cpp`

The new preset is selected with:

```bash
SIM_PRESET=water_food_tradeoff
```

New validation harness:

- `experiments/water_food_tradeoff_matrix.py`

The harness runs matched seeds across:

- `input_only`
- `water_soft`
- `water_full`

It summarizes the per-run SQLite telemetry and gates the result on:

- thirst/dehydration pressure,
- drink response,
- survival/reproduction consequence,
- reproduction funnel activity,
- non-collapse,
- water scaffold telemetry,
- motor timing.

Brain water-scaffold fix:

- `sim/src/brain_inference_system.cpp`

The old scaffold pressure used `1.0 - nearest_drinkable_water_dist_norm`, which
made water steering strongest when the creature was already close to water and
weakest when water was far away. The pressure now increases with normalized
water distance, and the full scaffold blend was reduced so it remains a
diagnostic positive control instead of overwhelming locomotion.

New focused preset test:

- `tests/sim/test_scenarios.cpp`

## Final Matrix

Command:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
python3 experiments/water_food_tradeoff_matrix.py \
  --out-dir experiments/results/water_food_tradeoff/20260426_final_3seed_1800 \
  --ticks 1800 \
  --seeds 3 \
  --force
```

Report:

- `experiments/results/water_food_tradeoff/20260426_final_3seed_1800/reports/findings.md`
- `experiments/results/water_food_tradeoff/20260426_final_3seed_1800/summary.json`

Aggregate result:

| case | creatures | births | drinks | starve | dehyd | p10 hyd | thirsty max | ready | attempted | water align | speed | scaffold | motor ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| input_only | 28.0 | 8.3 | 198.3 | 44.0 | 0.3 | 0.207 | 21.7 | 8.3 | 8.3 | 0.133 | 0.231 | 0.000 | 1.060 |
| water_soft | 28.0 | 8.3 | 229.3 | 44.3 | 0.0 | 0.195 | 21.3 | 8.3 | 8.3 | 0.181 | 0.243 | 0.027 | 1.063 |
| water_full | 28.0 | 8.3 | 205.3 | 44.0 | 0.3 | 0.219 | 21.3 | 8.3 | 8.3 | 0.142 | 0.239 | 0.030 | 1.054 |

Seed-level notes:

- Seed 1 is the clearest pressure case: `water_soft` raised drinks from 250 to
  328 and removed the one dehydration death while preserving final population
  and births.
- Seed 2 showed no dehydration deaths in any case; the scaffold did not need to
  rescue survival there.
- Seed 3 improved drink response in both scaffolded cases while preserving the
  reproduction funnel.

## Verification Commands

Syntax check:

```bash
python3 -m py_compile experiments/water_food_tradeoff_matrix.py
```

Build:

```bash
cmake --build build/linux-debug --target sim_tests sim_app -j 4
```

Focused tests:

```bash
ctest --test-dir build/linux-debug \
  -R "(ScenarioPresetTests|WaterEcology|LocomotionSystem|TelemetrySystem|RuntimeContracts)" \
  --output-on-failure
```

Result:

- `35/35` focused tests passed after the final matrix.
- The final 3-seed matrix reported `Decision: PASS`.

## Interpretation

The intended depth is now present at the validation scale: water is neither a
dead variable nor a one-line survival override. It changes movement telemetry
and drinking behavior under matched seeds while the population still has to
deal with food and reproduction constraints.

The soft scaffold is currently the useful positive-control case. The full
scaffold remains a stronger diagnostic mode, but it is not the best candidate
for default behavior because it can interfere with the rest of the control
policy. The matrix therefore accepts the best scaffolded case against
`input_only`, while still reporting both scaffold modes.

Starvation remains the dominant death mode in this preset. That is acceptable
for this gate because the purpose is a water/food tradeoff, not a hydration-only
scenario. Future ecology work should use this gate to avoid regressing water
behavior while improving richer food, depletion, reproduction, and lineage
dynamics.

## Current Caveats

- The final matrix is 3 seeds and 1800 ticks. It is enough for the intended
  acceptance gate, but not enough to claim long-run ecological stability.
- `water_soft` is promising but should not be made a permanent default until it
  passes a longer matrix and a viewer/product smoke.
- Generated result directories are large. The final 3-seed run is about 160 MB,
  and the filesystem had about 24 GB free after validation.

## Recommended Next Move

Keep `water_food_tradeoff` as the short acceptance gate for future live-depth
changes. The next high-leverage core work is to make food/resource depletion
and reproduction consequences deeper under the same matched-seed matrix, not to
add another isolated sensor or scaffold.
