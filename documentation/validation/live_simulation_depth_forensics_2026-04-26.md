# Live Simulation Depth Forensics - 2026-04-26

## Scope

This pass followed `documentation/validation/live_simulation_depth_analysis_handoff_2026-04-26.md`: rebuild the interrupted debug target, rerun focused locomotion/water/telemetry tests, run matched live simulations, inspect SQLite telemetry directly, and identify the current shallow bottleneck before adding another mechanism.

## Validation Commands

```bash
pgrep -af "cmake --build|ninja|sim_app|movement_ecology_matrix"
df -h / /tmp /home/karolito/evolution
git status --short
cmake --build build/linux-debug --target sim_tests sim_app -j 4
ctest --test-dir build/linux-debug -R "(LocomotionSystem|WaterEcology|VisionSystem|TelemetrySystem|RuntimeContracts|ScenarioPresetTests|PhysicsWorldBounds|ContactSense)" --output-on-failure
EVOL_SIM_APP=build/linux-debug/bin/sim_app python3 experiments/movement_ecology_matrix.py --out-dir experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live --ticks 1200 --seeds 3 --force
SIM_PRESET=water_ecology SIM_OUTPUT_DIR=experiments/results/live_forensics/water_locomotion_seed1 SIM_RUN_ID=water_locomotion_seed1 SIM_STEPS=1800 EVOL_GENOME_SEED=10001 EVOL_REPRODUCTION_SEED=20001 SIM_TERRAIN_SEED=30001 SIM_WATER_SEED=40001 SIM_PLANT_SEED=50001 EVOL_MOVEMENT_MODEL=locomotion_v1 EVOL_WATER_MOVEMENT_SCAFFOLD=full EVOL_FORAGING_SCAFFOLD=input_only EVOL_HYDRATION_ENABLED=1 EVOL_PLANT_WATER_ENABLED=1 EVOL_VISION_INTERVAL_TICKS=6 EVOL_BRAIN_INTERVAL_TICKS=3 SIM_TELEMETRY_PROFILE=sampled SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.10 SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.25 EVOL_LOG_LEVEL=error build/linux-debug/bin/sim_app
```

Build and focused tests passed:

- Debug rebuild: `sim_tests` and `sim_app` built successfully after Ninja recovered the interrupted build log.
- Focused tests: `43/43` passed.
- Disk at start: `/`, `/tmp`, and repo filesystem had 25 GB free, 90% used.
- Worktree was already very dirty; no unrelated dirty work was reverted.

## Run Artifacts

- Matrix summary: `experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live/summary.json`
- Matrix findings: `experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live/reports/findings.md`
- Matrix per-run DBs: `experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live/*/*/telemetry.sqlite`
- Rich single-run DB: `experiments/results/live_forensics/water_locomotion_seed1/water_locomotion_seed1/telemetry.sqlite`

## Matrix Result

The matrix harness reported `PASS`, and locomotion itself stayed viable. However, the deeper interpretation is not "water behavior solved." It is "the positive control can alter actuation telemetry, but the ecological consequence is weak and inconsistent."

| case | final creatures | births | drinks | dehydration deaths | water align | speed frac | stuck s | motor mean ms | vision mean ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| legacy_impulse | 23.3 | 0.0 | 337.0 | 25.3 | 0.000 | 0.000 | 0.000 | 1.3967 | 3.9820 |
| locomotion_input_only | 21.7 | 0.0 | 366.3 | 27.0 | 0.230 | 0.231 | 0.003 | 1.9213 | 5.1784 |
| locomotion_water_soft | 20.0 | 0.0 | 341.7 | 28.7 | 0.235 | 0.242 | 0.001 | 1.9158 | 5.1755 |
| locomotion_water_full | 21.7 | 0.0 | 376.3 | 27.3 | 0.268 | 0.283 | 0.001 | 1.9391 | 4.8498 |

Seed-level details matter:

| seed | notable result |
| ---: | --- |
| 1 | Full water scaffold raised speed/alignment but ended with fewer creatures than input-only: 35 vs 39. |
| 2 | Full water scaffold improved a poor locomotion seed: 11 final creatures vs 6 for input-only/soft, but still below legacy's 19. |
| 3 | Full water scaffold improved over soft and input-only on final creatures, but dehydration deaths remained high. |

Across all matrix DBs, death causes were mostly starvation plus some dehydration. Example aggregate from direct SQLite payload inspection:

| case | seed | starvation deaths | dehydration deaths | final creatures | final plants |
| --- | ---: | ---: | ---: | ---: | ---: |
| legacy_impulse | 1 | 120 | 13 | 37 | 599 |
| locomotion_input_only | 1 | 120 | 11 | 39 | 584 |
| locomotion_water_full | 1 | 120 | 15 | 35 | 620 |
| legacy_impulse | 2 | 126 | 25 | 19 | 672 |
| locomotion_input_only | 2 | 128 | 36 | 6 | 653 |
| locomotion_water_full | 2 | 127 | 32 | 11 | 647 |
| legacy_impulse | 3 | 118 | 38 | 14 | 669 |
| locomotion_input_only | 3 | 116 | 34 | 20 | 657 |
| locomotion_water_full | 3 | 116 | 35 | 19 | 665 |

## Rich Single-Run Forensics

The rich run used `SIM_PRESET=water_ecology`, `locomotion_v1`, full water scaffold, sampled brain/movement telemetry, and 1800 ticks.

End state:

| tick | creatures | plants | births | deaths | mean energy |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1799 | 52 | 607 | 16 | 134 | 270.00 |

Event counts:

| event | count |
| --- | ---: |
| feeding_event | 24720 |
| actuation_applied | 1493 |
| brain_output | 1172 |
| patch_memory_event | 1022 |
| entity_death | 134 |
| selection_summary | 72 |
| tick_snapshot | 23 |
| entity_spawn | 16 |
| lineage_link | 16 |

Important negative evidence:

- `drink_event`: `0`.
- Death causes: `134 starvation`, `0 dehydration`.
- Final hydration snapshot at tick 1760: mean hydration `0.9811`, p10 hydration `0.9730`, thirsty count `0`, dehydrated count `0`.
- Reproduction funnel at tick 1799: `23` juveniles, `29` adults, `13` energy-ok, `9` timer-ok, `0` ready, `0` attempted, `16` cumulative blocked-energy.

Actuation distribution:

| metric | mean | max |
| --- | ---: | ---: |
| throttle | 0.1984 | 1.0000 |
| brake | 0.2412 | 1.0000 |
| desired_speed | 0.6393 | 1.0000 |
| speed_fraction | 0.2055 | 1.0000 |
| water_alignment | 0.4401 | 1.0000 |
| stuck_time_s | 0.0018 | 0.7000 |
| movement_cost | 0.0054 | 0.0919 |

Derived fractions:

- `speed_fraction > 0.05`: `80.6%` of sampled actuation events.
- `water_alignment > 0.5`: `50.2%`.
- `brake > 0.2`: `44.1%`.

Spatial snapshots show creatures do move, but the ecological structure is still shallow. Late creature centroid stayed near the plant patch:

| tick | kind | count | avg x | avg z | avg planar speed proxy | avg energy |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1760 | creature | 50 | 81.51 | 102.29 | 1.412 | 270.11 |
| 1760 | plant | 32 | 56.03 | 93.94 | 0.000 | 14.27 |
| 1600 | creature | 45 | 75.88 | 103.21 | 2.527 | 260.53 |
| 1600 | plant | 30 | 54.72 | 96.86 | 0.000 | 14.53 |
| 1200 | creature | 52 | 70.61 | 108.97 | 1.567 | 241.37 |
| 1200 | plant | 31 | 54.82 | 96.91 | 0.000 | 13.15 |

Top timings in the rich run:

| system | samples | avg ms | max ms |
| --- | ---: | ---: | ---: |
| brain_inference | 1800 | 7.3967 | 45.4430 |
| vision | 1800 | 5.2039 | 29.9109 |
| feeding | 1800 | 4.4308 | 51.7792 |
| physics | 1800 | 2.7289 | 9.7731 |
| motor | 1800 | 2.3515 | 9.0312 |
| plant_growth | 1800 | 2.0629 | 4.8965 |
| soil_water | 1800 | 2.0539 | 6.1598 |
| telemetry | 1800 | 1.1787 | 63.8778 |

## Diagnosis

Movement is not the main current blocker. `locomotion_v1` produces real displacement and is not stuck: sampled events are usually moving, `stuck_time_s` is near zero, and the full water scaffold raises both speed fraction and water alignment. The movement system is also cheaper than brain, vision, feeding, and physics in the rich run.

Hydration is real in some matrix variants but not robustly causal. The matrix can produce drink events and dehydration deaths, yet the recommended single water-ecology run produced zero drink events and no thirst pressure at all. That means water behavior is environment/preset-sensitive and not yet a stable ecological pressure.

The dominant shallow bottleneck is resource and lifecycle pressure, not raw locomotion. In the matrix, all conditions had zero births despite many drink events and abundant plants. In the rich run, births occurred, but all deaths were starvation, hydration stayed safe, and the reproduction funnel ended with zero ready/attempted despite surviving adults. Creatures are feeding often, but the run still looks like local patch exploitation plus starvation attrition, not a coherent water/food/reproduction tradeoff.

The positive-control water scaffold is useful diagnostically, but it should not be promoted as a solved behavior. It changes actuation telemetry more reliably than survival. Its current effect is too small and seed-dependent to justify making it a default product behavior.

## Recommendation

Next change: build a harsher, explicit `water_food_tradeoff` validation preset and report, not another movement feature.

The preset should make hydration and food simultaneously meaningful without hard-scripting outcomes:

- spawn creatures farther from at least one water source and at least one food patch;
- keep water detectable but not everywhere;
- lower passive hydration safety enough that thirst appears before mass starvation;
- reduce plant abundance or regrowth enough that food depletion creates spatial choice;
- preserve `locomotion_v1` as the tested movement path;
- add or report displacement/path-length and distance-to-water/plant over time, because current snapshots only indirectly reveal spatial behavior.

Acceptance gate for that next change:

- matched seeds comparing `input_only`, `water_soft`, and `water_full`;
- nonzero thirsty/dehydrated windows before collapse;
- drink events that correspond to improved survival or reproduction, not only higher `water_alignment`;
- starvation and dehydration both visible but not immediate total collapse;
- reproduction funnel reaches `ready` and `attempted` in at least one condition;
- motor remains below brain/vision/feeding in `system_timings`.

Until that passes, the honest status is: locomotion v1 is viable, water sensing/scaffold is telemetry-visible, but the live simulation still lacks a strong, reliable ecological tradeoff that creates emergent depth.
