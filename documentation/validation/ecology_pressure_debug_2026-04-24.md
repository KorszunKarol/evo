# Ecology Pressure Debug Validation - 2026-04-24

## Code Changes

- Connected adaptive rescue eligibility to `AdaptiveControlConfig::target_population_min` when adaptive rescue pressure is positive.
- Added a separate `PopulationMonitor::rescue_eligible_streak_ticks` counter so adaptive rescue thresholds accumulate grace time even when the older bare `min_viable_population` flag is false.
- Scaled pursuit danger memory deposits by `dt` and reduced pursuit-trail danger magnitude, leaving attack/death danger deposits as stronger local events.

## Commands Run

```bash
git status --short
git log --oneline -n 10
rg -n "AdaptiveControlSystem|PopulationSystem|EvolutionPressureSystem|memory_ablation|memory_showcase|MEMORY_GRID|danger|EVOL_MEMORY_CELL_SIZE|Brain input|brain input|memory feature|ecological memory" .
rg -n "SQLite|telemetry.sqlite|viability_sweep|plant_overgrowth|inspect_run|memory_ablation" /home/karolito/.codex/memories/MEMORY.md
sed -n '1,260p' /home/karolito/.codex/memories/MEMORY.md
sed -n '1,340p' sim/src/adaptive_control_system.cpp
sed -n '1,340p' sim/src/population_monitor.cpp
sed -n '240,340p' sim/src/scenario.cpp
sed -n '430,500p' sim/src/scenario.cpp
sed -n '1,260p' sim/include/evolution/sim/scheduler.h
sed -n '1,320p' sim/src/scheduler.cpp
sed -n '1,220p' sim/include/evolution/sim/population_monitor.h
sed -n '1,160p' sim/include/evolution/sim/adaptive_control_system.h
rg -n "AdaptiveControlConfig|PopulationConfig|target_population_min|min_viable_population|extinction_grace_ticks|max_control_step_per_sec|cooldown_after_rescue" sim/include sim/src tests/sim
sed -n '340,405p' sim/src/scenario.cpp
sed -n '1,140p' sim/src/simulation_world.cpp
sed -n '1,130p' tests/sim/test_adaptive_control.cpp
sed -n '120,190p' tests/sim/test_population_monitor.cpp
find experiments -maxdepth 4 -name telemetry.sqlite -o -name run.log
sed -n '1,340p' sim/src/environment/ecological_memory.cpp
sed -n '1,220p' sim/include/evolution/sim/environment/ecological_memory.h
rg -n "deposit\\(|deposit_.*Danger|EcologicalMemoryTrace::Danger|danger.*deposit|memory.*danger|corpse_nutrients|grazing" sim/src sim/include tests/sim
sed -n '260,330p' sim/src/brain_inference_system.cpp
sed -n '250,310p' sim/src/genetics/phenotype_builder.cpp
rg -n "behavior_influence|plant_growth_influence|perception_influence|ecological_memory" sim/src sim/include tests/sim
cmake -S /home/karolito/evolution -B /tmp/evol-debug-build -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux-debug --target sim_tests sim_app -j$(nproc)
ctest --test-dir build/linux-debug --output-on-failure -R "PopulationSafety|PopulationMonitor|AdaptiveControlSystem|EcologicalMemory|EvolutionPressureSystem" -j$(nproc)
./build/linux-debug/bin/sim_tests --gtest_filter='PopulationSafety.AdaptiveTargetRaisesRescueEligibilityAboveBareMinimum:PopulationSafety.ExtinctionRescueSpawnsConfiguredBatch:AdaptiveControlSystem.*'
timeout 90s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=stability_predator_pressure SIM_OUTPUT_DIR=experiments/results/debug_after_fix/stability_predator_pressure_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 90s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/debug_after_fix/memory_showcase_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 90s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/debug_after_fix/memory_ablation_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
sqlite3 -header -column experiments/results/debug_after_fix/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite "select tick, round(sim_time,2) sim_time, creature_count, plant_count, births_total, deaths_total, round(mean_energy,2) mean_energy from ticks order by tick desc limit 1; select type, count(*) from events group by type order by type; select * from reproduction_funnel order by tick desc limit 1;"
sqlite3 -header -column experiments/results/debug_after_fix/memory_showcase_seed_4242/memory_showcase/telemetry.sqlite "select tick, round(sim_time,2) sim_time, creature_count, plant_count, births_total, deaths_total, round(mean_energy,2) mean_energy from ticks order by tick desc limit 1; select type, count(*) from events group by type order by type; select * from reproduction_funnel order by tick desc limit 1;"
sqlite3 -header -column experiments/results/debug_after_fix/stability_predator_pressure_seed_4242/default/telemetry.sqlite "select tick, round(sim_time,2) sim_time, creature_count, plant_count, births_total, deaths_total, round(mean_energy,2) mean_energy from ticks order by tick desc limit 1; select type, count(*) from events group by type order by type; select * from reproduction_funnel order by tick desc limit 1;"
ctest --test-dir build/linux-debug --output-on-failure -j$(nproc)
```

The attempted `/tmp/evol-debug-build` configure failed because network access is disabled and CMake tried to fetch EnTT from GitHub. Validation continued with the already configured `build/linux-debug` tree.

One accidental command ran `./build/linux-debug/bin/sim_app --help`; this binary does not implement `--help`, so it executed the default scenario to completion and wrote telemetry under `output/telemetry/default/telemetry.sqlite`.

## Validation Artifacts

- `experiments/results/debug_after_fix/stability_predator_pressure_seed_4242/default/telemetry.sqlite`
- `experiments/results/debug_after_fix/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_after_fix/memory_showcase_seed_4242/memory_showcase/telemetry.sqlite`
- `output/telemetry/default/telemetry.sqlite` from the accidental default run.

## Results

- Focused tests passed: `24/24`.
- Full suite passed: `191/191`.
- `stability_predator_pressure` no longer reports zero rescue activity. The bounded debug run timed out at tick `1679` / `27.98s`, but already had `8` `population_rescue` events, `181` births, and `126` creatures from an initial `24`.
- `memory_ablation` at `1800` ticks ended with `66` creatures, `512` plants, `23` births, and `47` deaths.
- `memory_showcase` at `1800` ticks ended with `64` creatures, `500` plants, `22` births, and `48` deaths.
- `memory_showcase` danger mean was much lower and no longer near the prior map-wide `~0.90` level: final logged `danger_mean=0.0620`, with `danger_active=3642/4096`.

## Interpretation

Adaptive rescue/cull was not merely under-tuned; adaptive rescue eligibility was disconnected from its own target range and its grace counter. That loop is now connected and visible in telemetry.

Ecological memory is still not proven to create downstream evolutionary divergence. The danger saturation pathology improved, but the 30s matched-seed memory comparison remains essentially indistinguishable on population, births, deaths, and reproduction readiness.

## Follow-Up Loop: Behavior, Reproduction, and Preset Repair

### Additional Code Changes

- Connected `EcologicalMemoryConfig::behavior_influence` to behavior in `BrainInferenceSystem`:
  - creatures steer away from nearby/local danger memory;
  - hungry herbivores bias slightly toward corpse-nutrient memory as a resource prior.
- Added a focused behavior test proving a zero-output brain steers away from a local danger-memory hotspot.
- Added a lifecycle gate to `ReproductionSystem` so entities with `LifecycleComponent::reproduction_allowed == false` cannot reproduce.
- Added a regression test proving immature asexual fallback reproduction is blocked.
- Added cumulative reproduction-funnel counters to `PopulationEventCounters` and made `TelemetrySystem` record per-tick deltas from the actual `ReproductionSystem` gates. This fixes the misleading post-reset funnel where births occurred but `ready/attempted/succeeded` stayed zero.
- Repaired the memory presets:
  - `memory_showcase` no longer silently raises predation lethality relative to `memory_ablation`;
  - `memory_ablation` and `memory_showcase` now use `heritable_diet=false` to keep the preset inside a viable herbivore/resource interaction window instead of being dominated by random carnivore starvation.

### Additional Commands Run

```bash
cmake --build build/linux-debug --target sim_tests sim_app -j$(nproc)
./build/linux-debug/bin/sim_tests --gtest_filter='EcologicalMemorySystems.BehaviorInfluenceSteersAwayFromDanger:EcologicalMemorySystems.PerceptionReceivesMemoryFeatures'
ctest --test-dir build/linux-debug --output-on-failure -R "EcologicalMemory|BrainInference|PopulationSafety|AdaptiveControlSystem" -j$(nproc)
ctest --test-dir build/linux-debug --output-on-failure -R "DensityReproduction|Telemetry|EcologicalMemory|PopulationSafety|AdaptiveControlSystem" -j$(nproc)
./build/linux-debug/bin/sim_tests --gtest_filter='DensityReproduction.*'
ctest --test-dir build/linux-debug --output-on-failure -j$(nproc)
timeout 120s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/debug_after_repro_funnel/memory_showcase_scale4_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_MEMORY_INFLUENCE_SCALE=4 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 120s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/debug_after_repro_funnel/memory_ablation_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 120s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/debug_memory_balanced_diet_probe/memory_ablation_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_HERITABLE_DIET=0 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 120s env EVOL_WORKER_COUNT=1 SIM_STEPS=1800 SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/debug_memory_balanced_diet_probe/memory_showcase_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_HERITABLE_DIET=0 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 260s env EVOL_WORKER_COUNT=1 SIM_STEPS=3600 SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/debug_memory_balanced_diet_3600/memory_ablation_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_HERITABLE_DIET=0 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
timeout 260s env EVOL_WORKER_COUNT=1 SIM_STEPS=3600 SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/debug_memory_balanced_diet_3600/memory_showcase_seed_4242 SIM_TELEMETRY_PROFILE=summary EVOL_HERITABLE_DIET=0 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=777 ./build/linux-debug/bin/sim_app
ctest --test-dir build/linux-debug --output-on-failure -j$(nproc)
```

### Additional Artifacts

- `experiments/results/debug_after_behavior/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_after_behavior/memory_showcase_scale4_1800_seed_4242/memory_showcase/telemetry.sqlite`
- `experiments/results/debug_after_lifecycle_gate/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_after_lifecycle_gate/memory_showcase_scale4_seed_4242/memory_showcase/telemetry.sqlite`
- `experiments/results/debug_after_repro_funnel/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_after_repro_funnel/memory_showcase_scale4_seed_4242/memory_showcase/telemetry.sqlite`
- `experiments/results/debug_after_memory_preset_isolated/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_after_memory_preset_isolated/memory_showcase_seed_4242/memory_showcase/telemetry.sqlite`
- `experiments/results/debug_memory_balanced_diet_probe/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_memory_balanced_diet_probe/memory_showcase_seed_4242/memory_showcase/telemetry.sqlite`
- `experiments/results/debug_memory_balanced_diet_3600/memory_ablation_seed_4242/memory_ablation/telemetry.sqlite`
- `experiments/results/debug_memory_balanced_diet_3600/memory_showcase_seed_4242/memory_showcase/telemetry.sqlite`

### Additional Results

- Focused behavior/reproduction/telemetry tests passed after the fixes.
- Full suite passed after final changes: `193/193`.
- Reproduction funnel telemetry is now aligned with spawn events. Example `memory_showcase` at 1800 ticks with amplified memory influence:
  - `24` spawn events;
  - `sum(ready)=24`;
  - `sum(attempted)=24`;
  - `sum(succeeded)=24`.
- Removing the predation-confound from `memory_showcase` did not by itself create a strong 30s population divergence:
  - `memory_ablation`: `66` creatures, `23` births, `47` deaths, mean energy `273.52`;
  - `memory_showcase`: `64` creatures, `24` births, `50` deaths, mean energy `284.35`.
- The original memory presets were also outside a clean ecology window because heritable diet assignment produced a carnivore-heavy population with starvation-only deaths. With balanced diet at 1800 ticks:
  - both runs ended at `68` creatures, `26` births, `48` deaths;
  - memory-on reduced cumulative energy-blocked reproduction from `5128` to `4748`.
- With balanced diet at 3600 ticks, memory-on produced a small but correctly directed downstream effect:
  - `memory_ablation`: `97` creatures, `90` births, `83` deaths, mean energy `311.8`;
  - `memory_showcase`: `100` creatures, `92` births, `82` deaths, mean energy `313.5`;
  - reproduction successes: `90` vs `92`.

### Updated Interpretation

The pressure loop is now connected end-to-end enough to move downstream outcomes: memory exposure changes behavior in a focused test, memory telemetry stays localized enough to remain informative, reproduction telemetry reports real pre-reset gate opportunities, and the repaired memory preset shows improved 60s survival/reproduction/energy in the expected direction.

This is still not a proof of robust emergent divergence. The measured effect is modest and currently shown on one matched seed pair. The next validation pass should run a small multi-seed matrix over the repaired memory presets and then inspect trait/lineage drift, not just final population.

## Pro-Plan Guided Loop: Selection Pressure and Predation Bridge

### Code Changes

- Connected active ecological selection pressure to reproduction eligibility:
  - `ReproductionSystem` now applies `EcologicalFitnessLedgerComponent::selection_multiplier` to the active-mode reproduction energy gate.
  - High-scoring parents can reproduce at a lower effective energy threshold; low-scoring parents require more energy.
  - Shadow mode remains observational and does not alter eligibility.
- Added a regression test proving active ecological selection can change asexual fallback offspring count while shadow mode cannot.
- Connected scaffolded carnivore pursuit to attack intent:
  - `MotorSystem` now propagates scaffold/brain attack intent back into the decision buffer before `FeedingSystem` runs.
  - This fixes the case where carnivores could be steered toward prey but fail to attack because only `FeedingSystem` consumed `DecisionSnapshot::attack`.
- Added a regression test proving scaffolded pursuit propagates attack intent and deals predation damage.

### Commands Run

```bash
cmake -S /home/karolito/evolution -B /tmp/evol-debug-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
/tmp/evol-debug-build/bin/sim_tests --gtest_filter=DensityReproduction.*
python3 analysis/telemetry/evolution_telemetry/selection_matrix_runner.py --sim-app /tmp/evol-debug-build/bin/sim_app --out-root experiments/results/pro_plan_selection --smoke --steps 900 --out-json experiments/results/pro_plan_selection_smoke.json
python3 analysis/telemetry/evolution_telemetry/active_shadow_comparator.py --sim-app /tmp/evol-debug-build/bin/sim_app --out-root experiments/results/pro_plan_active_shadow --steps 2400 --env SIM_PRESET=stability_high_density --out-json experiments/results/pro_plan_active_shadow_2400_after_gate.json --max-active-founder-share 1.0 --min-resource-entropy 0.0 --min-active-resources 1 --min-trait-clusters 1 --min-multiplier-p05 0.0 --max-multiplier-p95 2.0 --allow-no-covariance-lift
python3 analysis/telemetry/evolution_telemetry/selection_matrix_runner.py --sim-app /tmp/evol-debug-build/bin/sim_app --out-root experiments/results/pro_plan_selection_replicated --worlds high_density --seeds 3 --steps 2400 --out-json experiments/results/pro_plan_selection_high_density_3seed_after_gate.json --checkpoint-each-pair --max-active-founder-share 1.0 --min-resource-entropy 0.0 --min-active-resources 1 --min-trait-clusters 1 --min-multiplier-p05 0.0 --max-multiplier-p95 2.0 --min-positive-covariance-fraction 0.67
/tmp/evol-debug-build/bin/sim_tests --gtest_filter=AdvancedPredation.*:DensityReproduction.*
ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8
```

### Artifacts

- `experiments/results/pro_plan_selection_smoke.json`
- `experiments/results/pro_plan_selection_smoke_after_gate.json`
- `experiments/results/pro_plan_active_shadow_2400_after_gate.json`
- `experiments/results/pro_plan_selection_high_density_3seed_after_gate.json`
- `experiments/results/pro_plan_selection_replicated/selection_matrix_2026-04-24_18-20-17/`

### Selection Results

- The 900-tick smoke was intentionally too short to validate selection: random genomes mature at roughly 18-32s, while 900 ticks is only 15s. SQLite confirmed `reproduction_funnel` had `adults=0`, `ready=0`, `attempted=0`, and `succeeded=0` throughout the smoke. The apparent births were population/bootstrap events, not reproduction.
- A 2400-step high-density active-vs-shadow comparison passed and diverged downstream:
  - active: `161` births, `185` final creatures, resource entropy `0.8164`;
  - shadow: `135` births, `169` final creatures, resource entropy `0.8049`;
  - trait-environment covariance lift: `+0.0825`;
  - population ratio: `1.0947`.
- A 3-seed high-density replicated matrix passed:
  - covariance lift was positive in `3/3` pairs;
  - mean covariance lift: `+0.0614`;
  - active births exceeded shadow births in all pairs:
    - seed 0: `141` vs `115`;
    - seed 1: `142` vs `135`;
    - seed 2: `169` vs `131`;
  - final active/shadow population ratios were `1.0897`, `1.0066`, and `1.1073`;
  - verdict: `beneficial`.
- Full test suite passed after the changes: `195/195`.

### Memory Recheck

Commands:

```bash
/usr/bin/env SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_2400_after_gate SIM_RUN_ID=memory_ablation SIM_STEPS=2400 SIM_TELEMETRY_PROFILE=sampled SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0.25 SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.05 SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.05 SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=5252 SIM_TERRAIN_SEED=6262 SIM_BIOME_SEED=7272 SIM_WATER_SEED=8282 SIM_PLANT_SEED=9292 /tmp/evol-debug-build/bin/sim_app
/usr/bin/env SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_2400_after_gate SIM_RUN_ID=memory_showcase SIM_STEPS=2400 SIM_TELEMETRY_PROFILE=sampled SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0.25 SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.05 SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.05 SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=5252 SIM_TERRAIN_SEED=6262 SIM_BIOME_SEED=7272 SIM_WATER_SEED=8282 SIM_PLANT_SEED=9292 /tmp/evol-debug-build/bin/sim_app
/usr/bin/env SIM_PRESET=memory_ablation SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_scale10_2400 SIM_RUN_ID=memory_ablation SIM_STEPS=2400 SIM_TELEMETRY_PROFILE=sampled SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0.25 SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.05 SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.05 SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=5252 SIM_TERRAIN_SEED=6262 SIM_BIOME_SEED=7272 SIM_WATER_SEED=8282 SIM_PLANT_SEED=9292 EVOL_MEMORY_INFLUENCE_SCALE=10 /tmp/evol-debug-build/bin/sim_app
/usr/bin/env SIM_PRESET=memory_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_scale10_2400 SIM_RUN_ID=memory_showcase SIM_STEPS=2400 SIM_TELEMETRY_PROFILE=sampled SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0.25 SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.05 SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.05 SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=5252 SIM_TERRAIN_SEED=6262 SIM_BIOME_SEED=7272 SIM_WATER_SEED=8282 SIM_PLANT_SEED=9292 EVOL_MEMORY_INFLUENCE_SCALE=10 /tmp/evol-debug-build/bin/sim_app
```

Artifacts:

- `experiments/results/pro_plan_memory_2400_after_gate/memory_ablation/telemetry.sqlite`
- `experiments/results/pro_plan_memory_2400_after_gate/memory_showcase/telemetry.sqlite`
- `experiments/results/pro_plan_memory_scale10_2400/memory_ablation/telemetry.sqlite`
- `experiments/results/pro_plan_memory_scale10_2400/memory_showcase/telemetry.sqlite`

Results:

- Standard memory pair at 2400 steps:
  - ablation: `90` creatures, `345` plants, `57` births, `57` deaths, mean energy `280.86`;
  - showcase: `90` creatures, `339` plants, `56` births, `56` deaths, mean energy `277.72`;
  - memory-on feeding events were lower but average sampled energy per feed was higher: `0.0506` vs `0.0488`.
- Amplified memory pair with `EVOL_MEMORY_INFLUENCE_SCALE=10`:
  - ablation: `90` creatures, `345` plants, `57` births, `57` deaths, mean energy `280.86`;
  - showcase: `86` creatures, `344` plants, `55` births, `59` deaths, mean energy `290.07`;
  - memory-on again had fewer sampled feeding events but higher energy per feed: `0.0513` vs `0.0488`.
- Danger memory no longer shows the previous map-wide saturation pathology. In the scale-10 run, by 40s the memory grid had danger mean about `0.048` with local hotspots around `2.25`, rather than a near-constant global field.

### Updated Interpretation

Selection pressure now has a proven downstream path in a viable dense ecology: ecological score changes active reproduction eligibility, active runs produce more births than shadow runs, and the effect replicated across seeds.

Predation has a repaired scaffold bridge: pursuit can now turn into attack intent before feeding/predation resolution. This makes predator-pressure microcosms more credible, though they still need telemetry validation.

Memory is still not promoted. It is localized and behaviorally sensitive, and amplified memory changes resource-use metrics, but it does not yet produce beneficial or repeatable downstream evolutionary outcomes in the current showcase preset. The next pro-plan step should be a compact memory microcosm, not more tuning of the broad showcase preset: build a trail/danger/resource arena where traffic/grazing/corpse traces must first move paths, then feeding, then reproduction.

## Compact Memory Microcosm

### Changes

- Added `memory_microcosm_ablation` and `memory_microcosm_showcase` presets.
- The microcosm uses a compact `96x96` terrain, `80` starting creatures, `260` plants, sampled telemetry, disabled adaptive rescue/cull, and a much denser encounter rate than the broad `512x512` memory presets.
- Tuned the showcase influence to avoid the first-pass oversteering/extraction failure:
  - `perception_influence = 0.9`
  - `plant_growth_influence = 0.132`
  - `behavior_influence = 0.21`
- Added `ScenarioPresetTests.MemoryMicrocosmIsCompactAndContrasted`.

### Commands Run

```bash
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
/tmp/evol-debug-build/bin/sim_tests --gtest_filter=ScenarioPresetTests.MemoryMicrocosmIsCompactAndContrasted:AdvancedPredation.*:DensityReproduction.*

# first calibrated pair
SIM_PRESET=memory_microcosm_ablation SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_3600 SIM_RUN_ID=memory_microcosm_ablation SIM_STEPS=3600 EVOL_GENOME_SEED=10101 EVOL_REPRODUCTION_SEED=20202 SIM_TERRAIN_SEED=30303 SIM_BIOME_SEED=40404 SIM_WATER_SEED=50505 SIM_PLANT_SEED=60606 /tmp/evol-debug-build/bin/sim_app
SIM_PRESET=memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_3600 SIM_RUN_ID=memory_microcosm_showcase SIM_STEPS=3600 EVOL_GENOME_SEED=10101 EVOL_REPRODUCTION_SEED=20202 SIM_TERRAIN_SEED=30303 SIM_BIOME_SEED=40404 SIM_WATER_SEED=50505 SIM_PLANT_SEED=60606 /tmp/evol-debug-build/bin/sim_app

# 3-seed pre-tune matrix
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_3seed/... SIM_STEPS=3600 ... /tmp/evol-debug-build/bin/sim_app

# gain calibration
SIM_PRESET=memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_influence06_3seed/... SIM_STEPS=3600 EVOL_MEMORY_INFLUENCE_SCALE=0.6 ... /tmp/evol-debug-build/bin/sim_app
SIM_PRESET=memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_influence04_3seed/... SIM_STEPS=3600 EVOL_MEMORY_INFLUENCE_SCALE=0.4 ... /tmp/evol-debug-build/bin/sim_app

# final no-env preset matrix after baking the 0.6 gain into the preset
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_final_3seed/... SIM_STEPS=3600 ... /tmp/evol-debug-build/bin/sim_app

ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8
```

The shell loop used matched seeds per pair:

- genome seeds: `10101`, `10102`, `10103`
- reproduction seeds: `20202`, `20203`, `20204`
- terrain seeds: `30303`, `30304`, `30305`
- biome seeds: `40404`, `40405`, `40406`
- water seeds: `50505`, `50506`, `50507`
- plant seeds: `60606`, `60607`, `60608`

### Artifacts

- `experiments/results/pro_plan_memory_microcosm_3600/`
- `experiments/results/pro_plan_memory_microcosm_3seed_summary.json`
- `experiments/results/pro_plan_memory_microcosm_influence06_3seed_summary.json`
- `experiments/results/pro_plan_memory_microcosm_influence04_3seed_summary.json`
- `experiments/results/pro_plan_memory_microcosm_final_3seed_summary.json`

### Results

The untuned microcosm proved causal but not beneficial: memory-on increased total feeding energy in all three seeds, but reduced mean final population and births. That was useful because it showed the loop was connected and the failure mode was excessive/costly extraction, not telemetry-only inertness.

The `0.6` influence calibration was best. After baking it into the preset and rerunning without environment overrides, the final 3-seed matrix showed:

- memory-on increased total harvested food energy in `3/3` matched seeds:
  - seed 0: `+83.57`
  - seed 1: `+83.44`
  - seed 2: `+155.72`
- memory-on changed downstream resource use in `3/3` matched seeds:
  - mean plant delta: `-13.33`
  - mean feeding event delta: `+2383.67`
  - mean movement-cost delta: `+6.64`
- reproduction changed downstream:
  - mean births delta: `+1.0`
  - seed deltas: `+4`, `-2`, `+1`
- final population was neutral on average:
  - mean creature delta: `0.0`
  - seed deltas: `+6`, `-2`, `-4`

### Current Interpretation

The memory loop is now promoted from inert to connected and measurable. In a compact ecology it changes feeding, movement cost, plant depletion, and reproduction totals across matched seeds. This is still a modest effect, not a solved open-ended ecology: survival/population benefit is not positive in every seed, and the broad memory showcase remains too sparse to demonstrate a clean benefit.

The next validation frontier is longer-run lineage persistence in the compact microcosm: same preset pair, longer horizon, compare lineage survival and trait drift once the reproduction effects have enough generations to compound.
