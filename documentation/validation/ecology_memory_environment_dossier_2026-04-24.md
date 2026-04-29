# Ecology / Memory Environment Dossier - 2026-04-24

## Purpose

This file is a handoff dossier for redesigning the ecological memory / environment pressure loop.

Question being answered:

> Could the weak tangible benefits from ecological memory be caused by the environment scale, density, or resource geometry rather than by the memory algorithm itself?

Short answer:

Yes. Environment scale and density are a major confound. The evidence now shows that memory effects change sign and magnitude when the same memory algorithm is run at different world sizes and densities. However, environment is not the whole problem. The memory policy is also too crude: it can increase movement cost, over-extract plants, and eventually turn local memory into near-global context in dense/longer runs.

The right next design should treat this as both:

1. an environment design problem: worlds must create repeated local encounters, revisit opportunities, and spatial gradients;
2. an algorithm design problem: memory must become a local, decision-relevant, trait-selectable signal rather than a fixed steering scaffold.

## Current Repo State

Relevant recent fixes already landed in the dirty worktree:

- Adaptive rescue/cull was fixed earlier and now has tests.
- Danger deposit was scaled down and no longer immediately saturates around `0.90` globally in normal compact runs.
- Memory features are exposed through perception/brain inputs.
- Memory behavior influence is wired into brain decision output as a scaffold:
  - danger memory steers away from nearest danger;
  - corpse nutrient memory attracts hungry herbivores toward corpse nutrient hotspots.
- Selection pressure now affects active reproduction gates through `EcologicalFitnessLedgerComponent::selection_multiplier`.
- Scaffolded predator pursuit now propagates attack intent into `DecisionBuffer`.
- Compact memory microcosm presets were added:
  - `memory_microcosm_ablation`
  - `memory_microcosm_showcase`
- Runtime experiment overrides were added:
  - `SIM_TERRAIN_SIZE`
  - `SIM_TERRAIN_WIDTH`
  - `SIM_TERRAIN_HEIGHT`
  - `SIM_INITIAL_POPULATION`
  - `SIM_INITIAL_PLANTS`

Important changed files for this latest investigation:

- `sim/src/main.cpp`
- `sim/src/scenario.cpp`
- `sim/include/evolution/sim/scenario.h`
- `sim/include/evolution/sim/components.h`
- `sim/include/evolution/sim/environment/environment_bootstrap.h`
- `sim/include/evolution/sim/environment/ecology.h`
- `sim/src/environment/environment_bootstrap.cpp`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/src/brain_inference_system.cpp`
- `sim/src/telemetry/telemetry_system.cpp`
- `tests/sim/test_scenarios.cpp`
- `documentation/validation/ecology_pressure_debug_2026-04-24.md`

## Verification

Build and tests after the environment override changes:

```bash
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8
```

Result:

- Earlier checkpoint: `196/196` tests passed.
- Current checkpoint after patch-role ecology and explicit memory traits: `200/200` tests passed.

## Continuation Update: Patch Roles + Heritable Memory Traits

After the original environment-scale evidence, the patch validation branch was deepened in three important ways.

### What changed

1. SQLite telemetry now includes memory-field summaries and plant-patch summaries:
   - `memory_grid_summaries`
   - `plant_patch_summaries`
2. Patch ecology now carries explicit patch IDs through plants and feeding events.
3. Initial patch worlds can assign deterministic plant species per patch.
4. The `memory_patch_*` scenarios now use five resource patches with roles:
   - patch `0`: grass / safe easy food
   - patch `1`: toxic fern / risky profitable food
   - patch `2`: thorn bush / risky food
   - patch `3`: fruiting shrub / high-energy slower regrowth
   - patch `4`: hard shrub / handling-cost niche
5. Ecological memory brain input expanded from raw local memory values to contrast-preserving memory features:
   - raw local traffic, grazing, danger, corpse nutrients
   - local contrast
   - gradient magnitude
   - nearest hotspot bearing and distance
6. Heritable memory response traits were added to `EcologicalTraitComponent` and telemetry:
   - `danger_memory_sensitivity`
   - `grazing_memory_avoidance`
   - `corpse_nutrient_attraction`
   - `traffic_following_bias`
   - `memory_gradient_following`
   - `exploration_when_memory_flat`
7. The heritable memory scaffold now uses these explicit traits rather than broad proxies like `sensory_acuity` and `niche_width`.
8. A dormant plant regrowth path was added earlier in this branch so depleted plants can recover before cleanup. This fixed the worst 7200-tick plant-extinction behavior.

### Current best compact validation result

Artifact:

- `experiments/results/pro_plan_patch_roles_memory_traits_3seed_3600/summary.json`

Command shape:

```bash
SIM_PRESET=memory_patch_ablation|memory_patch_heritable \
SIM_OUTPUT_DIR=experiments/results/pro_plan_patch_roles_memory_traits_3seed_3600/... \
SIM_RUN_ID=memory_patch_ablation|memory_patch_heritable \
SIM_STEPS=3600 \
SIM_TELEMETRY_PROFILE=standard \
SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0 \
SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD=1000000 \
SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD=1000000 \
SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=240 \
EVOL_GENOME_SEED=71101..71103 \
EVOL_REPRODUCTION_SEED=72202..72204 \
SIM_TERRAIN_SEED=73303..73305 \
SIM_BIOME_SEED=74404..74406 \
SIM_WATER_SEED=75505..75507 \
SIM_PLANT_SEED=76606..76608 \
/tmp/evol-debug-build/bin/sim_app
```

Mean result across 3 matched seeds:

| Metric | memory off | heritable memory | delta |
| --- | ---: | ---: | ---: |
| final creatures | `145.67` | `153.00` | `+7.33` |
| births | `131.33` | `138.00` | `+6.67` |
| deaths | `165.67` | `165.00` | `-0.67` |
| final plants | `482.67` | `462.00` | `-20.67` |
| min plants after 1200 | `341.67` | `333.00` | `-8.67` |

Matched-seed wins:

| Gate | Result |
| --- | ---: |
| births higher | `3/3` |
| final creatures higher | `2/3` |
| plants noncollapse delta nonnegative | `1/3` |

This is the clearest current positive evidence:

- Memory is no longer merely telemetry-visible.
- In a patch-role ecology, heritable memory response improves reproduction in every tested 3600-tick seed.
- Population also improves on average.
- Memory fields remain localized enough to carry contrast:
  - danger active-cell fraction around `0.21-0.33`
  - grazing active-cell fraction around `0.23-0.34`
  - grazing `p95_over_mean` around `6.96-7.43`

But it is not promotion-grade yet:

- The benefit still costs plants.
- Trait covariance is weak and mixed over only 3600 ticks.
- The result has not yet passed a 5-seed, 7200-tick gate.
- The current behavior still looks partly like more effective exploitation, not robust resource-aware ecological intelligence.

### Current rejected tweak

A depleted-patch exit rule was tested in:

- `experiments/results/pro_plan_patch_roles_depleted_exit_3seed_3600/summary.json`

It did not improve plant pressure:

| Metric delta vs off | Result |
| --- | ---: |
| final creatures | `+6.67` |
| births | `+6.67` |
| final plants | `-21.33` |
| min plants after 1200 | `-8.67` |

That rule was removed from the final code state. It is useful negative evidence: simply suppressing eating in locally depleted memory cells is not enough, probably because the condition rarely triggers or because patch-level movement/route choice is the actual lever.

### Current conclusion

The answer is now sharper than the original dossier:

> Environment scale and geometry were a major confound, and explicit patch ecology makes memory visibly useful. However, robust ecological intelligence is still not proven because the strongest current benefit increases reproduction while drawing down plants.

### 7200-tick promotion-gate result

Artifact:

- `experiments/results/pro_plan_patch_roles_memory_traits_5seed_7200/summary.json`

Command shape:

```bash
SIM_PRESET=memory_patch_ablation|memory_patch_heritable \
SIM_OUTPUT_DIR=experiments/results/pro_plan_patch_roles_memory_traits_5seed_7200/... \
SIM_RUN_ID=memory_patch_ablation|memory_patch_heritable \
SIM_STEPS=7200 \
SIM_TELEMETRY_PROFILE=standard \
SIM_TELEMETRY_FEEDING_EVENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_DEBUG_EVENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0 \
SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0 \
SIM_TELEMETRY_RARE_DAMAGE_THRESHOLD=1000000 \
SIM_TELEMETRY_RARE_COMPETITION_THRESHOLD=1000000 \
SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=360 \
EVOL_GENOME_SEED=81101..81105 \
EVOL_REPRODUCTION_SEED=82202..82206 \
SIM_TERRAIN_SEED=83303..83307 \
SIM_BIOME_SEED=84404..84408 \
SIM_WATER_SEED=85505..85509 \
SIM_PLANT_SEED=86606..86610 \
/tmp/evol-debug-build/bin/sim_app
```

Mean result across 5 matched seeds:

| Metric | memory off | heritable memory | delta |
| --- | ---: | ---: | ---: |
| final creatures | `346.60` | `363.80` | `+17.20` |
| births | `497.40` | `518.80` | `+21.40` |
| deaths | `330.80` | `335.00` | `+4.20` |
| final plants | `532.40` | `490.60` | `-41.80` |
| min plants after 1200 | `267.80` | `252.80` | `-15.00` |
| avg plants after 1200 | `481.27` | `470.56` | `-10.72` |
| max generation | `5.00` | `5.00` | `0.00` |

Matched-seed wins:

| Gate | Result |
| --- | ---: |
| births higher | `5/5` |
| final creatures higher | `4/5` |
| final plants higher | `1/5` |
| min-plants delta nonnegative | `2/5` |

This passes the first downstream behavioral/ecological gate:

- Memory causes repeatable reproduction divergence.
- The divergence persists to `7200` ticks.
- The effect appears across matched seeds, not only a lucky single run.
- The run reaches generation `5` in both modes, so this is multi-generation behavior.

It does not yet pass the full evolutionary-intelligence gate:

- Plant pressure is still worse under memory.
- Deaths are slightly higher on average.
- Mean trait covariance across final snapshots is weak:
  - `grazing_memory_avoidance` mean correlation with selection multiplier: about `+0.035`
  - `corpse_nutrient_attraction`: about `+0.073`
  - `memory_gradient_following`: about `+0.041`
  - `danger_memory_sensitivity`: about `-0.043`
- No memory trait yet shows strong repeatable covariance with offspring count, selection multiplier, or energy return.

Current evidence-based status:

> The ecology / memory / behavior / reproduction loop is now connected end-to-end and produces repeatable downstream effects. The remaining failure is no longer "memory is inert"; it is "memory improves reproduction by increasing ecological pressure, but heritable memory strategy differentiation is still weak and resource usage is not yet self-stabilizing."

Next highest-leverage work:

1. Add patch-switching and revisit telemetry:
   - feed patch sequence by entity
   - time since last patch visit
   - patch dwell time
   - patch-to-patch transition matrix
   - birth/offspring credit by patch history
2. Add mature-offspring survival as an explicit validation metric, not just births.
3. Add one negative-control run with randomized memory fields or fixed patch IDs shuffled between perception and reality.
4. Make resource-aware route choice visible before adding more scalar tuning.
5. Only after route-choice telemetry is clear, tune plant sustainability or patch-regrowth response.

## Evidence Artifacts

Primary generated artifacts:

- `experiments/results/pro_plan_memory_microcosm_final_3seed_summary.json`
- `experiments/results/pro_plan_environment_sensitivity_2seed_summary.json`
- `experiments/results/pro_plan_environment_scaled144_7200_summary.json`
- `experiments/results/pro_plan_lineage_trait_snapshot_summary.json`
- `experiments/results/pro_plan_memory_grid_log_summary.json`

Primary run directories:

- `experiments/results/pro_plan_memory_microcosm_final_3seed/`
- `experiments/results/pro_plan_environment_sensitivity_2seed/`
- `experiments/results/pro_plan_environment_scaled144_7200/`

All telemetry DBs are SQLite files under those run directories.

## Baseline Compact Memory Result

Final no-env 3-seed matrix using the baked `memory_microcosm_showcase` preset:

```bash
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase
SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_final_3seed/...
SIM_STEPS=3600
...
/tmp/evol-debug-build/bin/sim_app
```

Matched seeds:

- genome: `10101`, `10102`, `10103`
- reproduction: `20202`, `20203`, `20204`
- terrain: `30303`, `30304`, `30305`
- biome: `40404`, `40405`, `40406`
- water: `50505`, `50506`, `50507`
- plant: `60606`, `60607`, `60608`

Result:

| Metric | Memory-on mean delta |
| --- | ---: |
| final creatures | `0.0` |
| births | `+1.0` |
| final plants | `-13.33` |
| feeding events | `+2383.67` |
| harvested food energy | `+107.58` |
| movement cost | `+6.64` |

Interpretation:

- Memory is no longer inert.
- It changes feeding, plant usage, movement cost, and reproduction totals.
- The benefit is not robust enough: final population is neutral on average and not positive in every seed.
- The main observable benefit is resource extraction, not clean survival/population stability.

## Environment Sensitivity Sweep

The new runtime overrides were used to run the same memory-on/off pair across four scale/density regimes.

Common settings:

- `SIM_STEPS=3600`
- same `memory_microcosm_*` presets
- 2 matched seeds per variant
- same seed streams per variant:
  - genome: `11101`, `11102`
  - reproduction: `22202`, `22203`
  - terrain: `33303`, `33304`
  - biome: `44404`, `44405`
  - water: `55505`, `55506`
  - plant: `66606`, `66607`

Variants:

| Variant | Size | Initial creatures | Initial plants | Creature density per 10k area | Plant density per 10k area |
| --- | ---: | ---: | ---: | ---: | ---: |
| `tiny_dense` | `64x64` | `80` | `260` | `195.31` | `634.77` |
| `baseline96` | `96x96` | `80` | `260` | `86.81` | `282.12` |
| `sparse144` | `144x144` | `80` | `260` | `38.58` | `125.39` |
| `scaled144` | `144x144` | `180` | `585` | `86.81` | `282.12` |

Command shape:

```bash
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase \
SIM_OUTPUT_DIR=experiments/results/pro_plan_environment_sensitivity_2seed/... \
SIM_RUN_ID=memory_microcosm_ablation|memory_microcosm_showcase \
SIM_STEPS=3600 \
SIM_TERRAIN_SIZE=<64|96|144> \
SIM_INITIAL_POPULATION=<80|180> \
SIM_INITIAL_PLANTS=<260|585> \
EVOL_GENOME_SEED=... \
EVOL_REPRODUCTION_SEED=... \
SIM_TERRAIN_SEED=... \
SIM_BIOME_SEED=... \
SIM_WATER_SEED=... \
SIM_PLANT_SEED=... \
/tmp/evol-debug-build/bin/sim_app
```

### Sweep Results

Mean memory-on deltas, averaged across 2 matched seeds:

| Variant | final creatures | avg creatures | births | deaths | final plants | avg plants | feed events | food energy | movement cost |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `tiny_dense` | `+0.5` | `-0.56` | `-2.0` | `-2.5` | `+5.5` | `+0.92` | `-392` | `-5.18` | `-9.56` |
| `baseline96` | `+1.5` | `+0.11` | `+0.5` | `-1.0` | `+18.0` | `+0.73` | `-900` | `-112.89` | `-2.11` |
| `sparse144` | `-2.0` | `-0.45` | `-1.5` | `+0.5` | `+9.5` | `+3.89` | `-1281` | `-40.81` | `-10.46` |
| `scaled144` | `+6.0` | `+0.83` | `+5.5` | `-0.5` | `+22.0` | `+4.65` | `-855` | `-181.72` | `+10.99` |

Important interpretation:

- `sparse144` is the clearest evidence that too-large / too-sparse worlds suppress useful memory effects.
- `scaled144` restores density and produces the best population/reproduction signal:
  - `+6.0` final creatures
  - `+5.5` births
  - `-0.5` deaths
- But `scaled144` also has lower total harvested food energy on average, so memory is not simply "better foraging." It may be shifting timing, spatial use, survival, or reproduction thresholds in a way that is not captured by total feeding energy alone.
- `tiny_dense` does not reliably improve births or food; it may be too dense, causing memory to become less local and reducing the value of spatial traces.

## Longer Density-Restored Probe

Because `scaled144` was the most promising scale/density point, one longer pair was run:

```bash
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase
SIM_OUTPUT_DIR=experiments/results/pro_plan_environment_scaled144_7200/...
SIM_STEPS=7200
SIM_TERRAIN_SIZE=144
SIM_INITIAL_POPULATION=180
SIM_INITIAL_PLANTS=585
EVOL_GENOME_SEED=11102
EVOL_REPRODUCTION_SEED=22203
SIM_TERRAIN_SEED=33304
SIM_BIOME_SEED=44405
SIM_WATER_SEED=55506
SIM_PLANT_SEED=66607
/tmp/evol-debug-build/bin/sim_app
```

Result at 7200 ticks:

| Metric | off | on | delta |
| --- | ---: | ---: | ---: |
| final creatures | `233` | `282` | `+49` |
| births | `356` | `432` | `+76` |
| deaths | `303` | `330` | `+27` |
| final plants | `21` | `2` | `-19` |
| harvested food energy | `7154.18` | `6453.36` | `-700.82` |
| movement cost | `1499.17` | `2000.29` | `+501.12` |
| max generation in final snapshot | `4` | `4` | `0` |
| gen > 0 share | `0.991` | `0.996` | `+0.005` |
| effective founder lineages | `17.45` | `17.18` | `-0.28` |
| top founder share | `0.133` | `0.138` | `+0.005` |

Interpretation:

- In a density-restored larger world, memory can produce a tangible downstream population/reproduction benefit over a longer horizon.
- The mechanism is not cleanly efficient: memory-on consumed almost all plants (`2` final plants left), had much higher movement cost, and lower total harvested food energy.
- This looks like memory changes spatial ecology enough to increase reproduction, but it may do so by over-extracting resources rather than by producing stable long-run ecological intelligence.
- This is a warning sign for the next design: memory must not merely intensify exploitation; it should help creatures choose when to revisit, leave, avoid, or explore.

## Memory Field Scale Findings

Log parsing from `[MEMORY_GRID]` lines:

Artifact:

- `experiments/results/pro_plan_memory_grid_log_summary.json`

Examples:

| Run | traffic_mean | grazing_mean | danger_mean | corpse_mean | active cells |
| --- | ---: | ---: | ---: | ---: | --- |
| `tiny_dense/seed_0/showcase` | `0.0248` | `0.3780` | `0.1835` | `0.0212` | all `1024/1024` |
| `tiny_dense/seed_1/showcase` | `0.0117` | `0.1749` | `0.1443` | `0.0288` | all `1024/1024` |
| `baseline96/seed_0/showcase` | `0.0217` | `0.1175` | `0.0691` | `0.0046` | near-all `2304/2304` |
| `sparse144/seed_0/showcase` | `0.0196` | `0.0670` | `0.0294` | `0.0021` | many, not all |
| `scaled144/seed_1/showcase` | `0.0212` | `0.1513` | `0.0585` | `0.0066` | near-all `5184/5184` |
| `scaled144_7200/seed_1/showcase` | `0.1581` | `0.2125` | `0.1260` | `0.0094` | all `5184/5184` |

Interpretation:

- The old danger saturation bug (`~0.90` mean) appears fixed.
- But compact/dense and longer runs still spread memory over almost every cell.
- In those regimes memory becomes "ambient ecological history" rather than localized trail/hotspot information.
- That can explain why benefits are unstable: if the signal is everywhere, it cannot strongly differentiate better routes from worse routes.

## Lineage / Trait Evidence

Artifact:

- `experiments/results/pro_plan_lineage_trait_snapshot_summary.json`

Useful facts:

- At 3600 ticks, most final living creatures in compact runs are descendants (`generation > 0` share often around `0.85-0.90`).
- At 7200 ticks in `scaled144`, both memory-off and memory-on reach max generation `4`.
- Selection summaries are active and non-neutral:
  - p05 multipliers around `0.75-0.79`
  - p95 multiplier hits `1.35`
  - eligible count in the longer run around `119-124`
- Effective founder lineages at 7200 are similar:
  - off: `17.45`
  - on: `17.18`
- Top founder share is similar:
  - off: `0.133`
  - on: `0.138`

Interpretation:

- Reproduction is happening over several generations.
- Selection pressure is numerically active.
- But lineage differentiation is still weak at this horizon. Memory-on improves population/births in the long density-restored run, but does not yet show clear lineage specialization or founder persistence improvement.
- The current memory design is not yet producing strong trait/lineage divergence by itself.

Telemetry caveat:

- `lineage_link` event payloads currently contain child and parent genome IDs but not generation/founder lineage.
- Generation/founder analysis must use `entity_snapshots.payload_json`.
- A future telemetry improvement should add `lineage_id`, `founder_lineage`, and `generation` to `lineage_link` events.

## Direct Answer: Is Environment the Reason?

Partly yes.

The evidence supports these claims:

1. Too-large / too-sparse environments reduce memory's downstream benefit.
   - `sparse144` with unchanged `80` creatures and `260` plants had negative mean deltas for final creatures, births, and food energy.
2. Restoring density in the larger world improves downstream reproduction/population.
   - `scaled144` had the best 3600-tick population/birth signal.
   - The 7200-tick `scaled144` pair produced `+49` creatures and `+76` births for memory-on.
3. Too-small / too-dense environments can also flatten or confuse memory.
   - `tiny_dense` had all memory cells active and did not reliably improve births or food.
4. The broad `512x512` style worlds are probably too sparse unless population/resources and perception/revisit ranges scale with area.
5. The compact `96x96` world proves causal connection but is not automatically the best ecology.

But environment is not sufficient as an explanation.

The algorithm also has problems:

1. Memory influence is a fixed scaffold, not genetically selectable.
2. Memory steering is low-level and direct: avoid danger, approach corpse nutrients.
3. It does not explicitly reason about plant depletion, revisit timing, exploration/exploitation, or trail-following.
4. In dense/longer runs, memory can become map-wide, reducing locality.
5. Memory-on can increase movement cost and resource depletion.
6. The current success metric can be "more reproduction through harder exploitation," not stable ecological intelligence.

## Why Benefits Are Not Yet Clean and Tangible

Likely causes, ordered by confidence:

1. Encounter / revisitation geometry is underdesigned.
   - Memory matters only when a creature can repeatedly encounter the same spatial structure.
   - Sparse worlds suppress this.
   - Fully dense worlds make everything a hotspot.
2. Resource patches are not controlled enough.
   - Initial plant distribution and terrain seeds strongly change results.
   - Some seeds show memory improving food and births; others show the opposite.
3. Memory fields lack contrast management.
   - Active cells approach the whole grid in compact/dense and longer runs.
   - Danger is no longer catastrophically saturated, but locality still fades.
4. Memory behavior is too hand-authored.
   - It can prove the signal is connected, but it is not the right final adaptation substrate.
5. Selection horizon is still short.
   - Even 7200 ticks reached generation `4`, but founder/lineage divergence remained weak.
6. Feeding energy alone is not the right measure.
   - In the 7200 density-restored run, memory-on had lower total harvested food energy but many more births.
   - Need causal metrics for timing, threshold crossings, offspring survival, plant patch depletion, and spatial clustering.

## Design Implications

The stronger model should not design only a bigger world or only a new memory formula.

The next design should jointly specify:

1. environment scale rules;
2. memory field contrast rules;
3. genetically selectable memory sensitivity;
4. controlled patch/revisit microcosms;
5. telemetry contracts that reconstruct the causal chain.

## Recommended Design Direction

### 1. Replace "one memory showcase" with a memory scale window

Create a validation suite that sweeps:

- world area;
- creature density;
- plant density;
- memory cell size;
- memory half-life;
- diffusion;
- forage radius;
- sensory radius;
- plant patch spacing.

Acceptance should not be "memory-on wins." It should be:

- memory-on changes movement first;
- movement changes feeding/plant depletion;
- feeding changes reproduction;
- reproduction changes lineage composition over longer horizons;
- effect sign is explainable by environment, not random.

### 2. Make memory sensitivity heritable

Current memory influence is scenario-level. That proves connection, but it cannot evolve into different strategies.

Candidate heritable traits:

- danger memory sensitivity;
- corpse/resource memory attraction;
- grazing depletion avoidance;
- traffic/trail following;
- memory exploration bias;
- memory decay preference or temporal horizon.

The brain should receive memory inputs, but the scaffolded behavior influence should either:

- become genetically scaled;
- become an evolvable policy module;
- or be disabled in final evolution runs once brains can learn/use memory.

### 3. Add contrast-preserving memory normalization

Problem:

- In dense worlds, active memory cells approach all cells.
- Local hotspots become ambient noise.

Candidate fixes:

- sample local value relative to neighborhood mean;
- expose gradient direction and gradient magnitude;
- expose local percentile/z-score rather than raw normalized value;
- decay/diffuse more aggressively when active-cell coverage exceeds a threshold;
- use separate "recent" and "persistent" traces;
- cap or normalize by local occupancy rather than global `max_value` alone.

Important: do not just lower all magnitudes. The problem is contrast, not only scale.

### 4. Use patch worlds, not uniform plant scatter, for memory validation

Memory should be validated in worlds with explicit spatial structure:

- 3-5 plant patches;
- patches deplete under grazing;
- corpse nutrients create delayed blooms;
- danger hotspots make one patch risky;
- distance between patches forces exploration cost.

Expected result:

- memory-off overgrazes/revisits bad patches randomly;
- memory-on shifts routes or revisit timing;
- lineages with appropriate memory traits persist.

### 5. Separate "beneficial memory" from "more exploitation"

The 7200 `scaled144` run is promising but risky:

- `+76` births;
- `+49` final creatures;
- but plants fell to `2`;
- movement cost increased by `+501`;
- harvested food energy decreased.

This may be ecological overdrive, not stable adaptation.

The next design must include:

- plant recovery metrics;
- resource entropy / patch occupancy;
- offspring survival past maturity;
- lineage survival;
- time-to-collapse / plant crash detection;
- reciprocal transplant between memory-favorable and memory-hostile environments.

## Suggested Acceptance Criteria for the Next Design

Minimum promotion criteria for ecological memory:

1. In at least one patch microcosm, memory-on improves either births or mature offspring survival in `>= 4/5` matched seeds.
2. In the same microcosm, memory-on changes path/revisit metrics before reproduction diverges.
3. Memory-on does not reduce final plant count below a collapse threshold, unless the experiment is explicitly an overexploitation test.
4. In a sparse negative-control world, memory-on should have small or no benefit.
5. In an over-dense world, memory field contrast metrics should detect saturation/ambient-history failure.
6. At 7200+ ticks, memory-on should improve lineage persistence or trait shift, not only raw births.
7. At least one heritable memory trait should show covariance with reproductive success under memory-favorable conditions.

## Concrete Next Experiments

Run these with 5 seeds each once the stronger design exists:

### A. Density window

World sizes:

- `64`
- `96`
- `144`
- `192`

For each size:

- fixed pop/plants;
- density-restored pop/plants;
- density-restored but patch-structured plants.

### B. Memory cell size window

For a fixed density-restored world:

- `EVOL_MEMORY_CELL_SIZE=1.5`
- `2.5`
- `4.0`
- `6.0`

Measure:

- active-cell fraction;
- hotspot p95/mean ratio;
- movement path divergence;
- feeding and births.

### C. Contrast normalization ablation

Compare:

- raw normalized memory;
- local-relative memory;
- gradient memory;
- recent/persistent split.

### D. Heritable memory trait ablation

Compare:

- scenario-level fixed memory influence;
- heritable memory influence;
- memory inputs only, no scaffold.

### E. Longer lineage runs

At least:

- 7200 ticks;
- 14400 ticks if runtime allows;
- record generation distribution, effective founder lineages, top founder share, trait means, trait covariance with offspring count.

## Telemetry Gaps to Fix

1. Add generation/founder fields to `lineage_link` events.
2. Add memory contrast summary to SQLite, not only console logs:
   - mean;
   - max;
   - p95;
   - active-cell fraction;
   - hotspot p95/mean ratio.
3. Add per-creature memory sample summaries:
   - local traffic/grazing/danger/corpse;
   - gradient magnitude;
   - chosen action;
   - later feeding result.
4. Add patch/resource-region IDs for plant feeding events.
5. Add route/revisit metrics:
   - path entropy;
   - revisitation rate;
   - patch switching;
   - distance-to-nearest-hotspot before/after decision.
6. Add offspring maturity metric:
   - births are not enough;
   - count offspring surviving to selection age.

## Bottom-Line Handoff for the Stronger Model

The current system is no longer disconnected. Memory can alter downstream ecological outcomes. But it is not yet a robust evolutionary mechanism.

Evidence says the weak tangible benefit is partly environmental:

- sparse worlds hide memory effects;
- density-restored larger worlds can amplify reproduction benefit;
- tiny/dense worlds make memory too ambient;
- broad 512-style worlds are likely too sparse unless density and revisit geometry scale.

Evidence also says the algorithm needs redesign:

- fixed scenario-level memory steering is too blunt;
- memory fields need contrast-preserving normalization;
- memory sensitivity should become heritable/selectable;
- validation worlds need explicit patch/revisit/danger structure.

Recommended design target:

Build a patch-based memory ecology where memory provides local contrast about depleted, dangerous, traveled, and nutrient-rich regions; expose both raw and relative/gradient memory to brains; make memory response heritable; and validate across a density window with matched-seed ablations and lineage/trait metrics.

## Self-Contained Appendix


This appendix makes the handoff self-contained for a model or reviewer that cannot open the repository. It includes the relevant source excerpts, telemetry summaries, and command context directly inside this Markdown file. Line numbers are from the current dirty worktree snapshot and may drift later.

## Relevant Runtime Preset Selection And Experiment Overrides

Source: `sim/src/main.cpp:46-105`

```cpp
   46:     const std::string preset = std::getenv("SIM_PRESET") != nullptr ? std::getenv("SIM_PRESET") : "default";
   47:     SimulationScenario scenario = preset == "profile" ? make_profile_scenario()
   48:                                   : preset == "benchmark" ? make_benchmark_scenario()
   49:                                   : preset == "memory_ablation" ? make_memory_ablation_scenario()
   50:                                   : preset == "memory_showcase" ? make_memory_showcase_scenario()
   51:                                   : preset == "memory_microcosm_ablation" ? make_memory_microcosm_ablation_scenario()
   52:                                   : preset == "memory_microcosm_showcase" ? make_memory_microcosm_showcase_scenario()
   53:                                                                 : make_default_scenario();
   54: 
   55:     if (const char* v = std::getenv("EVOL_BASAL_SCALE"); v && *v) {
   56:         try { scenario.basal_rate_scale = std::stod(v); } catch (...) {}
   57:     }
   58:     if (const char* v = std::getenv("EVOL_PLANT_GROWTH_SCALE"); v && *v) {
   59:         try { scenario.plant_growth_scale = std::stod(v); } catch (...) {}
   60:     }
   61:     if (const char* v = std::getenv("EVOL_MAX_AGE"); v && *v) {
   62:         try { scenario.max_age_seconds = std::stod(v); } catch (...) {}
   63:     }
   64:     if (const char* v = std::getenv("EVOL_STARTING_ENERGY_FRAC"); v && *v) {
   65:         try { scenario.starting_energy_fraction = std::clamp(std::stod(v), 0.05, 1.0); } catch (...) {}
   66:     }
   67:     if (const char* v = std::getenv("EVOL_HERITABLE_DIET"); v && *v) {
   68:         scenario.heritable_diet = (std::string(v) == "1" || std::string(v) == "true");
   69:     }
   70:     if (const char* v = std::getenv("EVOL_FORAGE_RADIUS"); v && *v) {
   71:         try { scenario.forage_radius = std::stod(v); } catch (...) {}
   72:     }
   73:     if (const char* v = std::getenv("SIM_TERRAIN_SIZE"); v && *v) {
   74:         try {
   75:             const auto size = std::max<std::size_t>(8, static_cast<std::size_t>(std::stoull(v)));
   76:             scenario.environment.terrain.width_cells = size;
   77:             scenario.environment.terrain.height_cells = size;
   78:         } catch (...) {}
   79:     }
   80:     if (const char* v = std::getenv("SIM_TERRAIN_WIDTH"); v && *v) {
   81:         try {
   82:             scenario.environment.terrain.width_cells =
   83:                 std::max<std::size_t>(8, static_cast<std::size_t>(std::stoull(v)));
   84:         } catch (...) {}
   85:     }
   86:     if (const char* v = std::getenv("SIM_TERRAIN_HEIGHT"); v && *v) {
   87:         try {
   88:             scenario.environment.terrain.height_cells =
   89:                 std::max<std::size_t>(8, static_cast<std::size_t>(std::stoull(v)));
   90:         } catch (...) {}
   91:     }
   92:     if (const char* v = std::getenv("SIM_INITIAL_POPULATION"); v && *v) {
   93:         try { scenario.initial_population = static_cast<std::size_t>(std::stoull(v)); } catch (...) {}
   94:     }
   95:     if (const char* v = std::getenv("SIM_INITIAL_PLANTS"); v && *v) {
   96:         try { scenario.environment.plants.initial_count = static_cast<std::size_t>(std::stoull(v)); } catch (...) {}
   97:     }
   98:     if (const char* v = std::getenv("EVOL_NICHE_COMPETITION_ALPHA"); v && *v) {
   99:         try { scenario.niche_competition_alpha = std::max(0.0, std::stod(v)); } catch (...) {}
  100:     }
  101:     if (const char* v = std::getenv("EVOL_GENOME_SEED"); v && *v) {
  102:         try { scenario.genome_seed = std::stoull(v); } catch (...) {}
  103:     }
  104:     if (const char* v = std::getenv("EVOL_REPRODUCTION_SEED"); v && *v) {
  105:         try { scenario.reproduction_seed = std::stoull(v); } catch (...) {}
```

## Memory Microcosm Presets

Source: `sim/src/scenario.cpp:489-564`

```cpp
  489:     s.telemetry.run_id = "memory_microcosm_ablation";
  490:     s.telemetry.flush_interval_ticks = 30;
  491:     s.telemetry.entity_snapshot_interval_ticks = 50;
  492:     s.telemetry.feeding_event_sample_rate = 0.35;
  493:     s.telemetry.debug_event_sample_rate = 0.10;
  494:     s.telemetry.movement_trace_sample_rate = 0.10;
  495:     s.telemetry.brain_trace_sample_rate = 0.10;
  496: 
  497:     s.environment.terrain.width_cells = 96;
  498:     s.environment.terrain.height_cells = 96;
  499:     s.environment.terrain.cell_size = 1.25;
  500:     s.environment.terrain.elevation_scale = 8.0;
  501:     s.environment.terrain.octaves = 3;
  502:     s.environment.terrain.base_frequency = 0.010;
  503:     s.environment.soil.width_cells = 48;
  504:     s.environment.soil.height_cells = 48;
  505:     s.environment.soil.cell_size = 2.5;
  506:     s.environment.soil.baseline_nutrient = 7.0F;
  507:     s.environment.soil.regeneration_rate = 0.10F;
  508:     s.environment.plants.initial_count = 260;
  509:     s.environment.plants.min_initial_energy = 10.0;
  510:     s.environment.plants.max_initial_energy = 22.0;
  511:     s.environment.plant_spatial_cell_size = 3.0;
  512: 
  513:     s.initial_population = 80;
  514:     s.population.hard_cap = 500;
  515:     s.population.target_cap = 260;
  516:     s.population.max_carry_capacity = 360;
  517:     s.population.rescue_batch_size = 0;
  518:     s.population.plant_soft_capacity = 800;
  519:     s.population.plant_high_pressure_capacity = 1200;
  520:     s.adaptive_control.enabled = false;
  521: 
  522:     s.stats_interval_s = 2.5;
  523:     s.enable_species_index = true;
  524:     s.species_index_interval_s = 2.5;
  525:     s.heritable_diet = false;
  526:     s.basal_rate_scale = 2.25;
  527:     s.plant_growth_scale = 0.22;
  528:     s.max_age_seconds = 180.0;
  529:     s.starting_energy_fraction = 0.68;
  530:     s.forage_radius = 72.0;
  531:     s.niche_competition_alpha = 0.12;
  532:     s.motor_blend = 0.0;
  533:     s.brain_foraging = true;
  534:     s.asexual_fallback = true;
  535:     s.predation_damage_scale = 0.85;
  536:     s.predation_conversion_efficiency_scale = 1.0;
  537:     s.pursuit_timeout_scale = 1.25;
  538:     s.attack_cooldown_scale = 1.0;
  539:     s.vision_interval_ticks = 1;
  540:     s.brain_interval_ticks = 1;
  541:     s.max_perception_age_s = 0.20;
  542:     s.ecological_selection.min_selection_age_s = 8.0;
  543:     s.ecological_selection.min_feeding_events_for_score = 2;
  544:     s.ecological_selection.offspring_credit_age_s = 8.0;
  545:     s.ecological_memory.enabled = false;
  546:     return s;
  547: }
  548: 
  549: SimulationScenario make_memory_microcosm_showcase_scenario() {
  550:     SimulationScenario s = make_memory_microcosm_ablation_scenario();
  551:     s.telemetry.run_id = "memory_microcosm_showcase";
  552:     s.ecological_memory.enabled = true;
  553:     s.ecological_memory.width_cells = 0;
  554:     s.ecological_memory.height_cells = 0;
  555:     s.ecological_memory.cell_size = 2.5;
  556:     s.ecological_memory.telemetry_interval_ticks = 150;
  557:     s.ecological_memory.half_life_s = {35.0, 70.0, 45.0, 90.0};
  558:     s.ecological_memory.diffusion = {0.010, 0.008, 0.006, 0.012};
  559:     s.ecological_memory.max_value = {8.0, 10.0, 8.0, 14.0};
  560:     s.ecological_memory.perception_influence = 0.9;
  561:     s.ecological_memory.plant_growth_influence = 0.132;
  562:     s.ecological_memory.behavior_influence = 0.21;
  563:     return s;
  564: }
```

## Scenario Header Declarations

Source: `sim/include/evolution/sim/scenario.h:85-114`

```cpp
   85: /**
   86:  * @brief Preset: large-world default scenario (headless main entry).
   87:  *
   88:  * 512x512 terrain, 800 plants, 24 creatures, telemetry on, species indexing on.
   89:  * Environment overrides (EVOL_BASAL_SCALE, EVOL_PLANT_GROWTH_SCALE, etc.)
   90:  * should be applied after this preset.
   91:  */
   92: [[nodiscard]] SimulationScenario make_default_scenario();
   93: 
   94: /**
   95:  * @brief Preset: evolutionary benchmark scenario.
   96:  *
   97:  * 144x144 terrain, 300 plants, 150 creatures, no telemetry, no species index.
   98:  * Callers should set motor_blend and brain_foraging after this preset.
   99:  */
  100: [[nodiscard]] SimulationScenario make_benchmark_scenario();
  101: 
  102: /**
  103:  * @brief Preset: lightweight profiler scenario.
  104:  *
  105:  * 144x144 terrain, 250 plants, 120 creatures, no telemetry, no species index.
  106:  * Optimized for fast frame profiling.
  107:  */
  108: [[nodiscard]] SimulationScenario make_profile_scenario();
  109: [[nodiscard]] SimulationScenario make_memory_ablation_scenario();
  110: [[nodiscard]] SimulationScenario make_memory_showcase_scenario();
  111: [[nodiscard]] SimulationScenario make_memory_microcosm_ablation_scenario();
  112: [[nodiscard]] SimulationScenario make_memory_microcosm_showcase_scenario();
  113: 
  114: }  // namespace evolution::sim
```

## Brain Input Feature Counts And Memory Feature Wiring

Source: `sim/src/brain_inference_system.cpp:18-33`

```cpp
   18: 
   19: namespace {
   20: 
   21: constexpr double kImpulseClamp = 1.0;
   22: constexpr std::size_t kContextFeatureCount = 6;
   23: constexpr std::size_t kCoreProprioFeatureCount = 8;
   24: constexpr std::size_t kContactFeatureCount = 4;
   25: constexpr std::size_t kThreatFeatureCount = 1;
   26: constexpr std::size_t kPursuitFeatureCount = 2;
   27: constexpr std::size_t kAggregateFeatureCount = 16;
   28: constexpr std::size_t kMemoryFeatureCount = 11;
   29: 
   30: [[nodiscard]] double SafeDivide(double numerator, double denominator, double default_value) noexcept {
   31:     if (std::abs(denominator) < 1e-9) {
   32:         return default_value;
   33:     }
```

Source: `sim/src/brain_inference_system.cpp:280-345`

```cpp
  280:         write_feature(hunger_signal);
  281:         write_feature(age_frac);
  282:         write_feature(speed_norm);
  283:         write_feature(slope);
  284:         write_feature(soil_factor);
  285:         write_feature(density);
  286:         write_feature(on_ground ? 1.0 : 0.0);
  287: 
  288:         write_feature(contact_count_norm);
  289:         write_feature(std::clamp(contact_normal.x, -1.0, 1.0));
  290:         write_feature(std::clamp(contact_normal.z, -1.0, 1.0));
  291:         write_feature(contact_force_norm);
  292: 
  293:         write_feature(threat_signal);
  294: 
  295:         write_feature(pursuit_distance_norm);
  296:         write_feature(pursuit_bearing);
  297: 
  298:         if (perception_is_usable) {
  299:             const std::size_t active_vision = static_cast<std::size_t>(perception_snap->active_ray_count) * 3;
  300:             for (std::size_t i = 0; i < active_vision; ++i) {
  301:                 write_feature(perception_snap->vision_buffer[i]);
  302:             }
  303:             // Aggregate perceptual features (heading-relative, easy to learn)
  304:             write_feature(perception_snap->nearest_plant_bearing_rel);
  305:             write_feature(perception_snap->nearest_plant_dist_norm);
  306:             write_feature(perception_snap->plant_ray_fraction);
  307:             write_feature(perception_snap->nearest_prey_bearing_rel);
  308:             write_feature(perception_snap->nearest_prey_dist_norm);
  309:             write_feature(perception_snap->prey_ray_fraction);
  310:             write_feature(perception_snap->nearest_easy_food_dist_norm);
  311:             write_feature(perception_snap->nearest_easy_food_bearing_rel);
  312:             write_feature(perception_snap->nearest_high_energy_food_dist_norm);
  313:             write_feature(perception_snap->nearest_high_energy_food_bearing_rel);
  314:             write_feature(perception_snap->nearest_toxic_food_dist_norm);
  315:             write_feature(perception_snap->nearest_toxic_food_bearing_rel);
  316:             write_feature(perception_snap->local_food_toxicity_mean);
  317:             write_feature(perception_snap->local_food_hardness_mean);
  318:             write_feature(perception_snap->local_food_energy_mean);
  319:             write_feature(perception_snap->local_competition_pressure);
  320:             write_feature(perception_snap->memory_local_traffic);
  321:             write_feature(perception_snap->memory_local_grazing);
  322:             write_feature(perception_snap->memory_local_danger);
  323:             write_feature(perception_snap->memory_local_corpse_nutrients);
  324:             write_feature(perception_snap->memory_nearest_danger_bearing_rel);
  325:             write_feature(perception_snap->memory_nearest_danger_dist_norm);
  326:             write_feature(perception_snap->memory_nearest_corpse_bearing_rel);
  327:             write_feature(perception_snap->memory_nearest_corpse_dist_norm);
  328:         } else {
  329:             // No perception: write neutral values
  330:             for (std::size_t i = 0; i < kAggregateFeatureCount; ++i) write_feature(0.0);
  331:             for (int i = 0; i < 8; ++i) write_feature(0.0);
  332:         }
  333: 
  334:         // Memory features (last feed bearing, time since feed, last threat bearing)
  335:         if (memory != nullptr) {
  336:             write_feature(memory->last_feed_bearing);
  337:             constexpr std::uint32_t kMaxTicks = 1000;
  338:             write_feature(std::clamp(static_cast<double>(std::min(memory->ticks_since_feed, kMaxTicks)) /
  339:                                          static_cast<double>(kMaxTicks),
  340:                                      0.0,
  341:                                      1.0));
  342:             write_feature(memory->last_threat_bearing);
  343:         } else {
  344:             for (int i = 0; i < 3; ++i) write_feature(0.0);
  345:         }
```

## Memory-Based Behavioral Scaffold In Brain Inference

Source: `sim/src/brain_inference_system.cpp:539-591`

```cpp
  539:             }
  540:         }
  541: 
  542:         if (perception_is_usable) {
  543:             if (const auto* ecological_memory = world.ecological_memory();
  544:                 ecological_memory != nullptr && ecological_memory->enabled()) {
  545:                 const double influence =
  546:                     std::clamp(ecological_memory->config().behavior_influence, 0.0, 4.0);
  547:                 const auto* heading = registry.try_get<HeadingComponent>(entity);
  548:                 if (influence > 0.0 && heading != nullptr) {
  549:                     const double danger_proximity = 1.0 - perception_snap->memory_nearest_danger_dist_norm;
  550:                     const double danger_strength =
  551:                         influence * std::clamp(0.75 * perception_snap->memory_local_danger +
  552:                                                    0.25 * danger_proximity,
  553:                                                0.0,
  554:                                                1.0);
  555:                     if (danger_strength > 1e-6) {
  556:                         const Vec3 toward_danger =
  557:                             HeadingRelativeDirection(heading->forward,
  558:                                                      perception_snap->memory_nearest_danger_bearing_rel);
  559:                         impulse_x = std::clamp(impulse_x - toward_danger.x * danger_strength,
  560:                                                -kImpulseClamp,
  561:                                                kImpulseClamp);
  562:                         impulse_z = std::clamp(impulse_z - toward_danger.z * danger_strength,
  563:                                                -kImpulseClamp,
  564:                                                kImpulseClamp);
  565:                     }
  566: 
  567:                     const auto* diet = registry.try_get<DietComponent>(entity);
  568:                     if (diet != nullptr && diet->type == DietType::Herbivore && hunger_signal > 0.15) {
  569:                         const double corpse_proximity =
  570:                             1.0 - perception_snap->memory_nearest_corpse_dist_norm;
  571:                         const double corpse_strength =
  572:                             0.45 * influence * hunger_signal *
  573:                             std::clamp(0.6 * perception_snap->memory_local_corpse_nutrients +
  574:                                            0.4 * corpse_proximity,
  575:                                        0.0,
  576:                                        1.0);
  577:                         if (corpse_strength > 1e-6) {
  578:                             const Vec3 toward_corpse =
  579:                                 HeadingRelativeDirection(heading->forward,
  580:                                                          perception_snap->memory_nearest_corpse_bearing_rel);
  581:                             impulse_x = std::clamp(impulse_x + toward_corpse.x * corpse_strength,
  582:                                                    -kImpulseClamp,
  583:                                                    kImpulseClamp);
  584:                             impulse_z = std::clamp(impulse_z + toward_corpse.z * corpse_strength,
  585:                                                    -kImpulseClamp,
  586:                                                    kImpulseClamp);
  587:                         }
  588:                     }
  589:                 }
  590:             }
  591:         }
```

## Vision System Memory Sampling Into Perception Snapshot

Source: `sim/src/perception/vision_system.cpp:400-420`

```cpp
  400:             snap.contact_force_norm =
  401:                 std::clamp(contact->contact_force_magnitude / 200.0, 0.0, 1.0);
  402:         } else {
  403:             snap.contact_count_norm = 0.0;
  404:             snap.contact_normal_sum = Vec3{0.0, 0.0, 0.0};
  405:             snap.contact_force_norm = 0.0;
  406:         }
  407: 
  408:         if (ecological_memory != nullptr && ecological_memory->enabled()) {
  409:             const auto sample = ecological_memory->sample_all(transform.position, heading.forward, max_range);
  410:             const double influence = std::clamp(ecological_memory->config().perception_influence, 0.0, 4.0);
  411:             snap.memory_local_traffic = clamp01(sample.traffic * influence);
  412:             snap.memory_local_grazing = clamp01(sample.grazing * influence);
  413:             snap.memory_local_danger = clamp01(sample.danger * influence);
  414:             snap.memory_local_corpse_nutrients = clamp01(sample.corpse_nutrients * influence);
  415:             snap.memory_nearest_danger_bearing_rel = sample.nearest_danger_bearing;
  416:             snap.memory_nearest_danger_dist_norm = sample.nearest_danger_distance_norm;
  417:             snap.memory_nearest_corpse_bearing_rel = sample.nearest_corpse_bearing;
  418:             snap.memory_nearest_corpse_dist_norm = sample.nearest_corpse_distance_norm;
  419:             ecological_memory->record_perception_sample();
  420:         }
```

## Ecological Memory Config And Sample Shape

Source: `sim/include/evolution/sim/environment/ecological_memory.h:19-49`

```cpp
   19:     Count = 4,
   20: };
   21: 
   22: constexpr std::size_t kEcologicalMemoryTraceCount =
   23:     static_cast<std::size_t>(EcologicalMemoryTrace::Count);
   24: 
   25: struct EcologicalMemoryConfig {
   26:     bool enabled{false};
   27:     std::uint32_t width_cells{128};
   28:     std::uint32_t height_cells{128};
   29:     double cell_size{4.0};
   30:     std::array<double, kEcologicalMemoryTraceCount> half_life_s{45.0, 90.0, 75.0, 120.0};
   31:     std::array<double, kEcologicalMemoryTraceCount> diffusion{0.015, 0.010, 0.012, 0.018};
   32:     std::array<double, kEcologicalMemoryTraceCount> max_value{10.0, 12.0, 15.0, 20.0};
   33:     double perception_influence{1.0};
   34:     double plant_growth_influence{0.12};
   35:     double behavior_influence{0.10};
   36:     std::uint64_t telemetry_interval_ticks{300};
   37: };
   38: 
   39: struct EcologicalMemorySample {
   40:     double traffic{0.0};
   41:     double grazing{0.0};
   42:     double danger{0.0};
   43:     double corpse_nutrients{0.0};
   44:     double nearest_danger_bearing{0.0};
   45:     double nearest_danger_distance_norm{1.0};
   46:     double nearest_corpse_bearing{0.0};
   47:     double nearest_corpse_distance_norm{1.0};
   48: };
   49: 
```

## Ecological Memory Sampling And Telemetry Log Fields

Source: `sim/src/environment/ecological_memory.cpp:96-111`

```cpp
   96:     return static_cast<double>(fields_[t][index(x, z)]);
   97: }
   98: 
   99: EcologicalMemorySample EcologicalMemoryField::sample_all(const Vec3& position,
  100:                                                          const Vec3& heading,
  101:                                                          double radius) const noexcept {
  102:     EcologicalMemorySample out{};
  103:     out.traffic = clamp01(sample(EcologicalMemoryTrace::Traffic, position) /
  104:                           config_.max_value[trace_index(EcologicalMemoryTrace::Traffic)]);
  105:     out.grazing = clamp01(sample(EcologicalMemoryTrace::Grazing, position) /
  106:                           config_.max_value[trace_index(EcologicalMemoryTrace::Grazing)]);
  107:     out.danger = clamp01(sample(EcologicalMemoryTrace::Danger, position) /
  108:                          config_.max_value[trace_index(EcologicalMemoryTrace::Danger)]);
  109:     out.corpse_nutrients = clamp01(sample(EcologicalMemoryTrace::CorpseNutrients, position) /
  110:                                    config_.max_value[trace_index(EcologicalMemoryTrace::CorpseNutrients)]);
  111: 
```

Source: `sim/src/environment/ecological_memory.cpp:255-285`

```cpp
  255:     const auto& traffic = t.traces[trace_index(EcologicalMemoryTrace::Traffic)];
  256:     const auto& grazing = t.traces[trace_index(EcologicalMemoryTrace::Grazing)];
  257:     const auto& danger = t.traces[trace_index(EcologicalMemoryTrace::Danger)];
  258:     const auto& corpse = t.traces[trace_index(EcologicalMemoryTrace::CorpseNutrients)];
  259:     spdlog::info("[MEMORY] traffic mean={:.4f} max={:.4f} p95={:.4f} active={} deposited={:.4f} danger_hotspot=({:.1f},{:.1f},{:.3f}) grazing_hotspot=({:.1f},{:.1f},{:.3f}) corpse_hotspot=({:.1f},{:.1f},{:.3f}) update_ms={:.3f} samples(perception={},plant={})",
  260:                  traffic.mean,
  261:                  traffic.max,
  262:                  traffic.p95,
  263:                  traffic.active_cells,
  264:                  traffic.deposited,
  265:                  danger.hotspot.x,
  266:                  danger.hotspot.z,
  267:                  danger.max,
  268:                  grazing.hotspot.x,
  269:                  grazing.hotspot.z,
  270:                  grazing.max,
  271:                  corpse.hotspot.x,
  272:                  corpse.hotspot.z,
  273:                  corpse.max,
  274:                  t.update_ms,
  275:                  t.perception_samples,
  276:                  t.plant_samples);
  277:     spdlog::info("[MEMORY_GRID] traffic_mean={:.4f} grazing_mean={:.4f} danger_mean={:.4f} corpse_mean={:.4f} traffic_active={} grazing_active={} danger_active={} corpse_active={}",
  278:                  traffic.mean,
  279:                  grazing.mean,
  280:                  danger.mean,
  281:                  corpse.mean,
  282:                  traffic.active_cells,
  283:                  grazing.active_cells,
  284:                  danger.active_cells,
  285:                  corpse.active_cells);
```

## Plant Growth Coupling To Corpse Nutrients And Grazing Memory

Source: `sim/src/environment/plant_systems.cpp:188-199`

```cpp
  188:             regrowth_efficiency = species_registry->get(plant.species_id).traits.regrowth_efficiency;
  189:         }
  190:         double memory_multiplier = 1.0;
  191:         if (ecological_memory != nullptr && ecological_memory->enabled()) {
  192:             const double corpse = ecological_memory->sample(EcologicalMemoryTrace::CorpseNutrients, transform.position) /
  193:                                   ecological_memory->config().max_value[static_cast<std::size_t>(EcologicalMemoryTrace::CorpseNutrients)];
  194:             const double grazing = ecological_memory->sample(EcologicalMemoryTrace::Grazing, transform.position) /
  195:                                    ecological_memory->config().max_value[static_cast<std::size_t>(EcologicalMemoryTrace::Grazing)];
  196:             const double influence = std::clamp(ecological_memory->config().plant_growth_influence, 0.0, 1.0);
  197:             memory_multiplier = std::clamp(1.0 + corpse * influence - grazing * influence * 0.55, 0.55, 1.35);
  198:             ecological_memory->record_plant_sample();
  199:         }
```

## Danger Memory Deposit From Predation

Source: `sim/src/environment/feeding_system.cpp:540-550`

```cpp
  540:             });
  541:         combat->target = prey;
  542: 
  543:         const double dist_sq = planar_distance_sq(transform.position, prey_transform.position);
  544:         const double attack_reach = std::max(0.1, combat->attack_reach);
  545:         const bool in_attack_range = dist_sq <= (attack_reach * attack_reach);
  546:         if (ecological_memory != nullptr && ecological_memory->enabled()) {
  547:             const double danger_rate = in_attack_range ? 0.35 : 0.08;
  548:             ecological_memory->deposit(EcologicalMemoryTrace::Danger, prey_transform.position, danger_rate * dt);
  549:         }
  550: 
```

## Selection Multiplier Applied To Reproduction Energy Gate

Source: `sim/src/reproduction_system.cpp:54-70`

```cpp
   54:                                               entt::entity entity,
   55:                                               double threshold,
   56:                                               const EcologicalSelectionConfig& selection_config) {
   57:     if (selection_config.mode != EcologicalSelectionMode::Active) {
   58:         return threshold;
   59:     }
   60:     const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(entity);
   61:     if (ledger == nullptr || !std::isfinite(ledger->selection_multiplier)) {
   62:         return threshold;
   63:     }
   64:     const double multiplier = std::clamp(ledger->selection_multiplier,
   65:                                          selection_config.min_multiplier,
   66:                                          selection_config.max_multiplier);
   67:     return threshold / std::max(0.05, multiplier);
   68: }
   69: 
   70: [[nodiscard]] double MatureFounderShare(entt::registry& registry,
```

Source: `sim/src/reproduction_system.cpp:515-558`

```cpp
  515:                                                                     candidate_entity,
  516:                                                                     transform_candidate.position,
  517:                                                                     repro_candidate);
  518:         const double selected_threshold =
  519:             ApplySelectionEnergyGate(registry, candidate_entity, effective_threshold, selection_config);
  520:         if (repro_candidate.timer > 0.0 || metabolism_candidate.energy < selected_threshold) {
  521:             return;
  522:         }
  523: 
  524:         const auto& handle_candidate = registry.get<GenomeHandleComponent>(candidate_entity);
  525:         const auto* genome_candidate = storage_.get(handle_candidate.id);
  526:         if (genome_candidate == nullptr) {
  527:             return;
  528:         }
  529: 
  530:         double acceptance = EvaluatePreference(*genome_seeker, *genome_candidate);
  531: 
  532:         // Distance weighting: closer = higher acceptance
  533:         const double distance = std::sqrt(dist_sq);
  534:         const double distance_factor = 1.0 / (1.0 + distance * 0.2);
  535:         acceptance *= distance_factor;
  536: 
  537:         // Energy weighting: higher energy = higher acceptance
  538:         const double energy_factor = metabolism_candidate.energy / std::max(1.0, selected_threshold);
  539:         acceptance *= std::min(energy_factor, 1.5);
  540: 
  541:         // Fitness weighting: higher lifetime fitness = higher acceptance
  542:         double fitness_factor = 1.0;
  543:         if (const auto* fitness = registry.try_get<FitnessComponent>(candidate_entity)) {
  544:             fitness_factor = 1.0 + std::log1p(std::max(0.0, fitness->last_fitness)) * 0.05;
  545:         }
  546:         acceptance *= fitness_factor;
  547:         acceptance = std::clamp(acceptance, 0.0, 1.0);
  548: 
  549:         if (selection_config.mode == EcologicalSelectionMode::Active) {
  550:             if (const auto* ledger = registry.try_get<EcologicalFitnessLedgerComponent>(candidate_entity)) {
  551:                 if (founder_ids.size() > 2 &&
  552:                     founder_share(candidate_entity) > selection_config.founder_dominance_target + 0.02) {
  553:                     return;
  554:                 }
  555:                 const double credit_z =
  556:                     credit_std > 1e-9 ? (ledger->offspring_survival_credit - credit_mean) / credit_std : 0.0;
  557:                 const double share = founder_share(candidate_entity);
  558:                 const double dominance_excess =
```

## Predation Bridge From Scaffolded Pursuit To Attack Intent

Source: `sim/src/motor_system.cpp:188-235`

```cpp
  188:             attack_decision.meta.valid = true;
  189:             attack_decision.meta.fresh_this_tick = true;
  190:             attack_decision.meta.last_update_tick = context.tick_count();
  191:             attack_decision.meta.age_s = 0.0;
  192:         }
  193: 
  194:         if (auto* debug_actuation = registry.try_get<ActuationComponent>(entity)) {
  195:             debug_actuation->impulse_x = 0.0;
  196:             debug_actuation->impulse_z = 0.0;
  197:             debug_actuation->jump = false;
  198:             debug_actuation->eat = false;
  199:             debug_actuation->attack = false;
  200:             debug_actuation->update_skip = 0;
  201:         }
  202:     }
  203: }
  204: 
  205: }  // namespace evolution::sim
```

## Microcosm Regression Test

Source: `tests/sim/test_scenarios.cpp:141-157`

```cpp
  141: TEST(ScenarioPresetTests, MemoryMicrocosmIsCompactAndContrasted) {
  142:     const auto off = make_memory_microcosm_ablation_scenario();
  143:     const auto on = make_memory_microcosm_showcase_scenario();
  144: 
  145:     EXPECT_FALSE(off.ecological_memory.enabled);
  146:     EXPECT_TRUE(on.ecological_memory.enabled);
  147:     EXPECT_EQ(off.environment.terrain.width_cells, 96);
  148:     EXPECT_EQ(on.environment.terrain.width_cells, off.environment.terrain.width_cells);
  149:     EXPECT_EQ(off.initial_population, 80U);
  150:     EXPECT_EQ(on.environment.plants.initial_count, 260U);
  151:     EXPECT_FALSE(on.adaptive_control.enabled);
  152:     EXPECT_EQ(on.ecological_memory.width_cells, 0U);
  153:     EXPECT_EQ(on.ecological_memory.height_cells, 0U);
  154:     EXPECT_GT(on.ecological_memory.behavior_influence, off.ecological_memory.behavior_influence);
  155:     EXPECT_GT(on.ecological_memory.plant_growth_influence, off.ecological_memory.plant_growth_influence);
  156:     EXPECT_EQ(on.telemetry.profile, TelemetryProfile::Sampled);
  157: }
```

## Embedded Telemetry Summary Artifacts

### `experiments/results/pro_plan_memory_microcosm_final_3seed_summary.json`

```json
{
  "rows": [
    {
      "seed": 0,
      "off": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 91,
          "plants": 96,
          "births": 82,
          "deaths": 71,
          "mean_energy": 317.43228831882806
        },
        "repro": {
          "ready": 83,
          "attempted": 82,
          "succeeded": 82,
          "blocked_energy": 29065,
          "blocked_mate": 0,
          "max_adults": 39
        },
        "feed": {
          "events": 41457,
          "avg_energy": 0.04829526308400817,
          "sum_energy": 2002.176721673727
        },
        "actuation": {
          "events": 21923,
          "avg_cost": 0.00999703527253101,
          "sum_cost": 219.1650042796973
        }
      },
      "on": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 97,
          "plants": 85,
          "births": 86,
          "deaths": 69,
          "mean_energy": 304.43231694579055
        },
        "repro": {
          "ready": 86,
          "attempted": 86,
          "succeeded": 86,
          "blocked_energy": 34934,
          "blocked_mate": 0,
          "max_adults": 41
        },
        "feed": {
          "events": 45345,
          "avg_energy": 0.045997252353812544,
          "sum_energy": 2085.74540798363
        },
        "actuation": {
          "events": 22417,
          "avg_cost": 0.010891008923722951,
          "sum_cost": 244.1437470430974
        }
      },
      "delta": {
        "creatures": 6,
        "births": 4,
        "plants": -11,
        "feed_events": 3888,
        "feed_sum_energy": 83.56868630990289,
        "movement_cost": 24.978742763400078
      }
    },
    {
      "seed": 1,
      "off": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 77,
          "plants": 256,
          "births": 74,
          "deaths": 77,
          "mean_energy": 314.5482075094796
        },
        "repro": {
          "ready": 74,
          "attempted": 74,
          "succeeded": 74,
          "blocked_energy": 31275,
          "blocked_mate": 0,
          "max_adults": 34
        },
        "feed": {
          "events": 31589,
          "avg_energy": 0.04927274402796679,
          "sum_energy": 1556.4767110994428
        },
        "actuation": {
          "events": 22497,
          "avg_cost": 0.009196015561312727,
          "sum_cost": 206.88276208285242
        }
      },
      "on": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 75,
          "plants": 240,
          "births": 72,
          "deaths": 77,
          "mean_energy": 320.78726522480235
        },
        "repro": {
          "ready": 461,
          "attempted": 72,
          "succeeded": 72,
          "blocked_energy": 29156,
          "blocked_mate": 0,
          "max_adults": 35
        },
        "feed": {
          "events": 33868,
          "avg_energy": 0.0484206951213503,
          "sum_energy": 1639.912102369892
        },
        "actuation": {
          "events": 22184,
          "avg_cost": 0.00903275716866419,
          "sum_cost": 200.38268502964638
        }
      },
      "delta": {
        "creatures": -2,
        "births": -2,
        "plants": -16,
        "feed_events": 2279,
        "feed_sum_energy": 83.43539127044914,
        "movement_cost": -6.5000770532060415
      }
    },
    {
      "seed": 2,
      "off": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_2/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 86,
          "plants": 150,
          "births": 73,
          "deaths": 67,
          "mean_energy": 271.7367287163678
        },
        "repro": {
          "ready": 73,
          "attempted": 73,
          "succeeded": 73,
          "blocked_energy": 39639,
          "blocked_mate": 0,
          "max_adults": 41
        },
        "feed": {
          "events": 40773,
          "avg_energy": 0.04924440248969132,
          "sum_energy": 2007.8420227121842
        },
        "actuation": {
          "events": 22123,
          "avg_cost": 0.011080711072514389,
          "sum_cost": 245.13857105723582
        }
      },
      "on": {
        "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_2/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
        "final": {
          "tick": 3599,
          "creatures": 82,
          "plants": 137,
          "births": 74,
          "deaths": 72,
          "mean_energy": 288.63986667444186
        },
        "repro": {
          "ready": 75,
          "attempted": 74,
          "succeeded": 74,
          "blocked_energy": 38297,
          "blocked_mate": 0,
          "max_adults": 38
        },
        "feed": {
          "events": 41757,
          "avg_energy": 0.051813202749836154,
          "sum_energy": 2163.5639072249082
        },
        "actuation": {
          "events": 22265,
          "avg_cost": 0.011075036674734794,
          "sum_cost": 246.58569156297017
        }
      },
      "delta": {
        "creatures": -4,
        "births": 1,
        "plants": -13,
        "feed_events": 984,
        "feed_sum_energy": 155.72188451272405,
        "movement_cost": 1.4471205057343468
      }
    }
  ],
  "means": {
    "creatures": 0.0,
    "births": 1.0,
    "plants": -13.333333333333334,
    "feed_events": 2383.6666666666665,
    "feed_sum_energy": 107.57532069769202,
    "movement_cost": 6.641928738642794
  },
  "verdict": {
    "memory_improved_population_all_seeds": false,
    "memory_improved_births_all_seeds": false,
    "memory_improved_food_energy_all_seeds": true,
    "memory_changed_downstream_all_seeds": true
  }
}
```

### `experiments/results/pro_plan_environment_sensitivity_2seed_summary.json`

```json
{
  "variants": {
    "tiny_dense": {
      "size": 64,
      "initial_population": 80,
      "initial_plants": 260,
      "density": {
        "creatures_per_10k_area": 195.3125,
        "plants_per_10k_area": 634.765625,
        "area": 4096
      },
      "rows": [
        {
          "seed": 0,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 63,
              "plants": 194,
              "births": 55,
              "deaths": 72,
              "mean_energy": 387.7274841345768
            },
            "tick_stats": {
              "avg_creatures": 53.33166666666666,
              "min_creatures": 33,
              "max_creatures": 80,
              "avg_plants": 185.59972222222223,
              "min_plants": 148,
              "max_plants": 260,
              "avg_mean_energy": 326.2182478270854
            },
            "repro": {
              "ready": 55,
              "attempted": 55,
              "succeeded": 55,
              "blocked_energy": 25233,
              "blocked_mate": 0,
              "max_adults": 27
            },
            "feed": {
              "events": 36665,
              "avg_energy": 0.051272403948964165,
              "sum_energy": 1879.902690788771
            },
            "actuation": {
              "events": 19203,
              "avg_cost": 0.00781388007854819,
              "sum_cost": 150.04993914836086
            },
            "event_deaths": 72,
            "species_created_events": 12
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 65,
              "plants": 164,
              "births": 54,
              "deaths": 69,
              "mean_energy": 388.0740160603518
            },
            "tick_stats": {
              "avg_creatures": 52.600833333333334,
              "min_creatures": 33,
              "max_creatures": 80,
              "avg_plants": 176.35722222222222,
              "min_plants": 147,
              "max_plants": 260,
              "avg_mean_energy": 331.81264926663266
            },
            "repro": {
              "ready": 54,
              "attempted": 54,
              "succeeded": 54,
              "blocked_energy": 23016,
              "blocked_mate": 0,
              "max_adults": 28
            },
            "feed": {
              "events": 38597,
              "avg_energy": 0.052440538249874755,
              "sum_energy": 2024.047454830416
            },
            "actuation": {
              "events": 18938,
              "avg_cost": 0.007778313737958162,
              "sum_cost": 147.30570556945167
            },
            "event_deaths": 68,
            "species_created_events": 13
          },
          "delta": {
            "final_creatures": 2,
            "avg_creatures": -0.7308333333333294,
            "births": -1,
            "deaths": -3,
            "final_plants": -30,
            "avg_plants": -9.242500000000007,
            "feed_events": 1932,
            "feed_sum_energy": 144.14476404164498,
            "movement_cost": -2.7442335789091885
          }
        },
        {
          "seed": 1,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 37,
              "plants": 298,
              "births": 36,
              "deaths": 79,
              "mean_energy": 230.3890209536983
            },
            "tick_stats": {
              "avg_creatures": 42.047222222222224,
              "min_creatures": 23,
              "max_creatures": 80,
              "avg_plants": 224.09083333333334,
              "min_plants": 161,
              "max_plants": 302,
              "avg_mean_energy": 171.23834042519942
            },
            "repro": {
              "ready": 36,
              "attempted": 36,
              "succeeded": 36,
              "blocked_energy": 17812,
              "blocked_mate": 0,
              "max_adults": 20
            },
            "feed": {
              "events": 32694,
              "avg_energy": 0.0366010156503286,
              "sum_energy": 1196.633605671843
            },
            "actuation": {
              "events": 15145,
              "avg_cost": 0.0039039788206718853,
              "sum_cost": 59.125759239075705
            },
            "event_deaths": 74,
            "species_created_events": 17
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 36,
              "plants": 339,
              "births": 33,
              "deaths": 77,
              "mean_energy": 224.01206262651624
            },
            "tick_stats": {
              "avg_creatures": 41.660555555555554,
              "min_creatures": 23,
              "max_creatures": 80,
              "avg_plants": 235.16666666666666,
              "min_plants": 161,
              "max_plants": 339,
              "avg_mean_energy": 170.4429716015957
            },
            "repro": {
              "ready": 33,
              "attempted": 33,
              "succeeded": 33,
              "blocked_energy": 18841,
              "blocked_mate": 0,
              "max_adults": 20
            },
            "feed": {
              "events": 29978,
              "avg_energy": 0.034763077276964066,
              "sum_energy": 1042.1275306088287
            },
            "actuation": {
              "events": 15005,
              "avg_cost": 0.002848609126247751,
              "sum_cost": 42.743379939347506
            },
            "event_deaths": 74,
            "species_created_events": 14
          },
          "delta": {
            "final_creatures": -1,
            "avg_creatures": -0.38666666666667027,
            "births": -3,
            "deaths": -2,
            "final_plants": 41,
            "avg_plants": 11.075833333333321,
            "feed_events": -2716,
            "feed_sum_energy": -154.50607506301435,
            "movement_cost": -16.3823792997282
          }
        }
      ],
      "mean_delta": {
        "final_creatures": 0.5,
        "avg_creatures": -0.5587499999999999,
        "births": -2.0,
        "deaths": -2.5,
        "final_plants": 5.5,
        "avg_plants": 0.9166666666666572,
        "feed_events": -392.0,
        "feed_sum_energy": -5.180655510684687,
        "movement_cost": -9.563306439318694
      },
      "all_food_energy_positive": false,
      "all_births_positive": false,
      "all_final_pop_positive": false
    },
    "baseline96": {
      "size": 96,
      "initial_population": 80,
      "initial_plants": 260,
      "density": {
        "creatures_per_10k_area": 86.80555555555556,
        "plants_per_10k_area": 282.11805555555554,
        "area": 9216
      },
      "rows": [
        {
          "seed": 0,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 59,
              "plants": 250,
              "births": 50,
              "deaths": 71,
              "mean_energy": 391.52860624374256
            },
            "tick_stats": {
              "avg_creatures": 51.4525,
              "min_creatures": 32,
              "max_creatures": 80,
              "avg_plants": 213.20638888888888,
              "min_plants": 163,
              "max_plants": 275,
              "avg_mean_energy": 328.76404752129093
            },
            "repro": {
              "ready": 50,
              "attempted": 50,
              "succeeded": 50,
              "blocked_energy": 24864,
              "blocked_mate": 0,
              "max_adults": 27
            },
            "feed": {
              "events": 28746,
              "avg_energy": 0.06378896374480006,
              "sum_energy": 1833.6775518080226
            },
            "actuation": {
              "events": 18522,
              "avg_cost": 0.010195580068949038,
              "sum_cost": 188.84253403707407
            },
            "event_deaths": 71,
            "species_created_events": 12
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 57,
              "plants": 294,
              "births": 47,
              "deaths": 70,
              "mean_energy": 392.68769212859183
            },
            "tick_stats": {
              "avg_creatures": 50.86388888888889,
              "min_creatures": 31,
              "max_creatures": 80,
              "avg_plants": 221.3411111111111,
              "min_plants": 163,
              "max_plants": 296,
              "avg_mean_energy": 328.47685405032695
            },
            "repro": {
              "ready": 47,
              "attempted": 47,
              "succeeded": 47,
              "blocked_energy": 26760,
              "blocked_mate": 0,
              "max_adults": 28
            },
            "feed": {
              "events": 24468,
              "avg_energy": 0.06247093034371606,
              "sum_energy": 1528.5387236500446
            },
            "actuation": {
              "events": 18305,
              "avg_cost": 0.009963438738627439,
              "sum_cost": 182.38074611057527
            },
            "event_deaths": 70,
            "species_created_events": 13
          },
          "delta": {
            "final_creatures": -2,
            "avg_creatures": -0.5886111111111134,
            "births": -3,
            "deaths": -1,
            "final_plants": 44,
            "avg_plants": 8.134722222222223,
            "feed_events": -4278,
            "feed_sum_energy": -305.13882815797797,
            "movement_cost": -6.4617879264988005
          }
        },
        {
          "seed": 1,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 44,
              "plants": 279,
              "births": 42,
              "deaths": 78,
              "mean_energy": 210.43089479542644
            },
            "tick_stats": {
              "avg_creatures": 45.54083333333333,
              "min_creatures": 25,
              "max_creatures": 80,
              "avg_plants": 220.1561111111111,
              "min_plants": 157,
              "max_plants": 287,
              "avg_mean_energy": 162.69497176819607
            },
            "repro": {
              "ready": 42,
              "attempted": 42,
              "succeeded": 42,
              "blocked_energy": 21854,
              "blocked_mate": 0,
              "max_adults": 22
            },
            "feed": {
              "events": 37981,
              "avg_energy": 0.039246883548843196,
              "sum_energy": 1490.6358840686134
            },
            "actuation": {
              "events": 16400,
              "avg_cost": 0.0037771464025079297,
              "sum_cost": 61.945201001130044
            },
            "event_deaths": 76,
            "species_created_events": 14
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 49,
              "plants": 271,
              "births": 46,
              "deaths": 77,
              "mean_energy": 205.13432301602055
            },
            "tick_stats": {
              "avg_creatures": 46.346666666666664,
              "min_creatures": 25,
              "max_creatures": 80,
              "avg_plants": 213.49083333333334,
              "min_plants": 157,
              "max_plants": 271,
              "avg_mean_energy": 163.2431537867433
            },
            "repro": {
              "ready": 46,
              "attempted": 46,
              "succeeded": 46,
              "blocked_energy": 20046,
              "blocked_mate": 0,
              "max_adults": 22
            },
            "feed": {
              "events": 40459,
              "avg_energy": 0.03880469289917246,
              "sum_energy": 1569.9990700076187
            },
            "actuation": {
              "events": 16689,
              "avg_cost": 0.0038461490538626627,
              "sum_cost": 64.18838155991398
            },
            "event_deaths": 76,
            "species_created_events": 13
          },
          "delta": {
            "final_creatures": 5,
            "avg_creatures": 0.8058333333333323,
            "births": 4,
            "deaths": -1,
            "final_plants": -8,
            "avg_plants": -6.66527777777776,
            "feed_events": 2478,
            "feed_sum_energy": 79.36318593900523,
            "movement_cost": 2.2431805587839335
          }
        }
      ],
      "mean_delta": {
        "final_creatures": 1.5,
        "avg_creatures": 0.10861111111110944,
        "births": 0.5,
        "deaths": -1.0,
        "final_plants": 18.0,
        "avg_plants": 0.7347222222222314,
        "feed_events": -900.0,
        "feed_sum_energy": -112.88782110948637,
        "movement_cost": -2.1093036838574335
      },
      "all_food_energy_positive": false,
      "all_births_positive": false,
      "all_final_pop_positive": false
    },
    "sparse144": {
      "size": 144,
      "initial_population": 80,
      "initial_plants": 260,
      "density": {
        "creatures_per_10k_area": 38.58024691358025,
        "plants_per_10k_area": 125.38580246913581,
        "area": 20736
      },
      "rows": [
        {
          "seed": 0,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 64,
              "plants": 97,
              "births": 55,
              "deaths": 71,
              "mean_energy": 366.17743522600944
            },
            "tick_stats": {
              "avg_creatures": 53.14222222222222,
              "min_creatures": 33,
              "max_creatures": 80,
              "avg_plants": 140.4088888888889,
              "min_plants": 97,
              "max_plants": 260,
              "avg_mean_energy": 322.8416260313761
            },
            "repro": {
              "ready": 55,
              "attempted": 55,
              "succeeded": 55,
              "blocked_energy": 23721,
              "blocked_mate": 0,
              "max_adults": 28
            },
            "feed": {
              "events": 32931,
              "avg_energy": 0.05546534064727123,
              "sum_energy": 1826.529132855289
            },
            "actuation": {
              "events": 19132,
              "avg_cost": 0.014581637764906464,
              "sum_cost": 278.9758937181905
            },
            "event_deaths": 71,
            "species_created_events": 13
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 63,
              "plants": 116,
              "births": 54,
              "deaths": 71,
              "mean_energy": 367.25858975265106
            },
            "tick_stats": {
              "avg_creatures": 52.88055555555555,
              "min_creatures": 33,
              "max_creatures": 80,
              "avg_plants": 147.05388888888888,
              "min_plants": 112,
              "max_plants": 260,
              "avg_mean_energy": 323.01268743165076
            },
            "repro": {
              "ready": 54,
              "attempted": 54,
              "succeeded": 54,
              "blocked_energy": 23885,
              "blocked_mate": 0,
              "max_adults": 30
            },
            "feed": {
              "events": 30922,
              "avg_energy": 0.05548366013292296,
              "sum_energy": 1715.6657386302438
            },
            "actuation": {
              "events": 19037,
              "avg_cost": 0.013415630667152845,
              "sum_cost": 255.3933610105887
            },
            "event_deaths": 71,
            "species_created_events": 12
          },
          "delta": {
            "final_creatures": -1,
            "avg_creatures": -0.26166666666667027,
            "births": -1,
            "deaths": 0,
            "final_plants": 19,
            "avg_plants": 6.644999999999982,
            "feed_events": -2009,
            "feed_sum_energy": -110.86339422504511,
            "movement_cost": -23.582532707601786
          }
        },
        {
          "seed": 1,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 48,
              "plants": 217,
              "births": 45,
              "deaths": 77,
              "mean_energy": 197.73313288043028
            },
            "tick_stats": {
              "avg_creatures": 48.558055555555555,
              "min_creatures": 29,
              "max_creatures": 80,
              "avg_plants": 187.00333333333333,
              "min_plants": 150,
              "max_plants": 260,
              "avg_mean_energy": 157.26836880237795
            },
            "repro": {
              "ready": 45,
              "attempted": 45,
              "succeeded": 45,
              "blocked_energy": 25032,
              "blocked_mate": 0,
              "max_adults": 24
            },
            "feed": {
              "events": 34536,
              "avg_energy": 0.03932499183608334,
              "sum_energy": 1358.1279180509741
            },
            "actuation": {
              "events": 17487,
              "avg_cost": 0.0037684599355572775,
              "sum_cost": 65.89905889309011
            },
            "event_deaths": 75,
            "species_created_events": 11
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 45,
              "plants": 217,
              "births": 43,
              "deaths": 78,
              "mean_energy": 196.86148180035852
            },
            "tick_stats": {
              "avg_creatures": 47.916666666666664,
              "min_creatures": 29,
              "max_creatures": 80,
              "avg_plants": 188.145,
              "min_plants": 151,
              "max_plants": 260,
              "avg_mean_energy": 157.2407145494327
            },
            "repro": {
              "ready": 43,
              "attempted": 43,
              "succeeded": 43,
              "blocked_energy": 24076,
              "blocked_mate": 0,
              "max_adults": 23
            },
            "feed": {
              "events": 33983,
              "avg_energy": 0.040825668534554486,
              "sum_energy": 1387.378693809765
            },
            "actuation": {
              "events": 17251,
              "avg_cost": 0.003974201638304666,
              "sum_cost": 68.55895246239379
            },
            "event_deaths": 76,
            "species_created_events": 11
          },
          "delta": {
            "final_creatures": -3,
            "avg_creatures": -0.6413888888888906,
            "births": -2,
            "deaths": 1,
            "final_plants": 0,
            "avg_plants": 1.14166666666668,
            "feed_events": -553,
            "feed_sum_energy": 29.25077575879095,
            "movement_cost": 2.6598935693036765
          }
        }
      ],
      "mean_delta": {
        "final_creatures": -2.0,
        "avg_creatures": -0.4515277777777804,
        "births": -1.5,
        "deaths": 0.5,
        "final_plants": 9.5,
        "avg_plants": 3.893333333333331,
        "feed_events": -1281.0,
        "feed_sum_energy": -40.80630923312708,
        "movement_cost": -10.461319569149055
      },
      "all_food_energy_positive": false,
      "all_births_positive": false,
      "all_final_pop_positive": false
    },
    "scaled144": {
      "size": 144,
      "initial_population": 180,
      "initial_plants": 585,
      "density": {
        "creatures_per_10k_area": 86.80555555555556,
        "plants_per_10k_area": 282.11805555555554,
        "area": 20736
      },
      "rows": [
        {
          "seed": 0,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 131,
              "plants": 283,
              "births": 119,
              "deaths": 168,
              "mean_energy": 318.243018857315
            },
            "tick_stats": {
              "avg_creatures": 112.50972222222222,
              "min_creatures": 69,
              "max_creatures": 180,
              "avg_plants": 360.6822222222222,
              "min_plants": 279,
              "max_plants": 585,
              "avg_mean_energy": 269.35268085104224
            },
            "repro": {
              "ready": 120,
              "attempted": 119,
              "succeeded": 119,
              "blocked_energy": 51021,
              "blocked_mate": 0,
              "max_adults": 59
            },
            "feed": {
              "events": 77850,
              "avg_energy": 0.05252836741367348,
              "sum_energy": 4089.33340315448
            },
            "actuation": {
              "events": 40507,
              "avg_cost": 0.0075241302434901946,
              "sum_cost": 304.7799437730573
            },
            "event_deaths": 163,
            "species_created_events": 18
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 130,
              "plants": 344,
              "births": 119,
              "deaths": 169,
              "mean_energy": 320.71794140977846
            },
            "tick_stats": {
              "avg_creatures": 112.54944444444445,
              "min_creatures": 70,
              "max_creatures": 180,
              "avg_plants": 369.6175,
              "min_plants": 299,
              "max_plants": 585,
              "avg_mean_energy": 268.91459572300096
            },
            "repro": {
              "ready": 121,
              "attempted": 119,
              "succeeded": 119,
              "blocked_energy": 52982,
              "blocked_mate": 0,
              "max_adults": 61
            },
            "feed": {
              "events": 73779,
              "avg_energy": 0.050317510417666814,
              "sum_energy": 3712.37560110504
            },
            "actuation": {
              "events": 40527,
              "avg_cost": 0.008008851391586708,
              "sum_cost": 324.5747203468345
            },
            "event_deaths": 166,
            "species_created_events": 15
          },
          "delta": {
            "final_creatures": -1,
            "avg_creatures": 0.03972222222222399,
            "births": 0,
            "deaths": 1,
            "final_plants": 61,
            "avg_plants": 8.935277777777799,
            "feed_events": -4071,
            "feed_sum_energy": -376.95780204944003,
            "movement_cost": 19.7947765737772
          }
        },
        {
          "seed": 1,
          "off": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 140,
              "plants": 298,
              "births": 132,
              "deaths": 172,
              "mean_energy": 253.58377536976892
            },
            "tick_stats": {
              "avg_creatures": 119.91388888888889,
              "min_creatures": 81,
              "max_creatures": 180,
              "avg_plants": 333.93666666666667,
              "min_plants": 258,
              "max_plants": 585,
              "avg_mean_energy": 218.46998654247224
            },
            "repro": {
              "ready": 132,
              "attempted": 132,
              "succeeded": 132,
              "blocked_energy": 67198,
              "blocked_mate": 0,
              "max_adults": 71
            },
            "feed": {
              "events": 89997,
              "avg_energy": 0.0455857141696661,
              "sum_energy": 4102.57751812744
            },
            "actuation": {
              "events": 43167,
              "avg_cost": 0.0060852740405497934,
              "sum_cost": 262.6830245084129
            },
            "event_deaths": 171,
            "species_created_events": 24
          },
          "on": {
            "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
            "final": {
              "tick": 3599,
              "creatures": 153,
              "plants": 281,
              "births": 143,
              "deaths": 170,
              "mean_energy": 247.36417746082813
            },
            "tick_stats": {
              "avg_creatures": 121.53305555555555,
              "min_creatures": 81,
              "max_creatures": 180,
              "avg_plants": 334.3,
              "min_plants": 262,
              "max_plants": 585,
              "avg_mean_energy": 217.00370523653956
            },
            "repro": {
              "ready": 152,
              "attempted": 143,
              "succeeded": 143,
              "blocked_energy": 64492,
              "blocked_mate": 0,
              "max_adults": 73
            },
            "feed": {
              "events": 92358,
              "avg_energy": 0.04456684714257637,
              "sum_energy": 4116.104868394068
            },
            "actuation": {
              "events": 43757,
              "avg_cost": 0.006053080714387774,
              "sum_cost": 264.86465281946585
            },
            "event_deaths": 169,
            "species_created_events": 21
          },
          "delta": {
            "final_creatures": 13,
            "avg_creatures": 1.6191666666666578,
            "births": 11,
            "deaths": -2,
            "final_plants": -17,
            "avg_plants": 0.36333333333334394,
            "feed_events": 2361,
            "feed_sum_energy": 13.527350266627764,
            "movement_cost": 2.1816283110529184
          }
        }
      ],
      "mean_delta": {
        "final_creatures": 6.0,
        "avg_creatures": 0.8294444444444409,
        "births": 5.5,
        "deaths": -0.5,
        "final_plants": 22.0,
        "avg_plants": 4.649305555555571,
        "feed_events": -855.0,
        "feed_sum_energy": -181.71522589140613,
        "movement_cost": 10.988202442415059
      },
      "all_food_energy_positive": false,
      "all_births_positive": false,
      "all_final_pop_positive": false
    }
  },
  "notes": []
}
```

### `experiments/results/pro_plan_environment_scaled144_7200_summary.json`

```json
{
  "off": {
    "db": "experiments/results/pro_plan_environment_scaled144_7200/scaled144/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final": {
      "tick": 7199,
      "creatures": 233,
      "plants": 21,
      "births": 356,
      "deaths": 303,
      "mean_energy": 298.6611946351222
    },
    "feed": {
      "events": 169381,
      "avg_energy": 0.042237184670397956,
      "sum_energy": 7154.176576656677
    },
    "actuation": {
      "events": 109819,
      "sum_cost": 1499.1676357102697
    },
    "snapshot": {
      "tick": 7150,
      "alive": 233,
      "generation_counts": {
        "4": 35,
        "3": 105,
        "2": 73,
        "1": 18,
        "0": 2
      },
      "gen_gt0_share": 0.9914163090128756,
      "max_generation": 4,
      "effective_founder_lineages": 17.450658952105414,
      "top_founder_share": 0.13304721030042918
    },
    "last_selection_summary": {
      "bucket_counts": [
        98,
        0,
        4,
        10,
        0,
        1,
        0,
        11
      ],
      "eligible_count": 124,
      "mode": "active",
      "multiplier_p05": 0.7749449531049155,
      "multiplier_p50": 0.9998798634568327,
      "multiplier_p95": 1.35,
      "score_mean": 0.010603390225433511,
      "score_std": 3.1883003388580655
    }
  },
  "on": {
    "db": "experiments/results/pro_plan_environment_scaled144_7200/scaled144/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final": {
      "tick": 7199,
      "creatures": 282,
      "plants": 2,
      "births": 432,
      "deaths": 330,
      "mean_energy": 290.3859850081297
    },
    "feed": {
      "events": 161089,
      "avg_energy": 0.04006083911742036,
      "sum_energy": 6453.360512586129
    },
    "actuation": {
      "events": 121696,
      "sum_cost": 2000.2882111469662
    },
    "snapshot": {
      "tick": 7150,
      "alive": 283,
      "generation_counts": {
        "3": 130,
        "4": 64,
        "2": 73,
        "1": 15,
        "0": 1
      },
      "gen_gt0_share": 0.9964664310954063,
      "max_generation": 4,
      "effective_founder_lineages": 17.17542354707269,
      "top_founder_share": 0.13780918727915195
    },
    "last_selection_summary": {
      "bucket_counts": [
        75,
        0,
        10,
        12,
        0,
        0,
        12,
        10
      ],
      "eligible_count": 119,
      "mode": "active",
      "multiplier_p05": 0.7533820551355659,
      "multiplier_p50": 1.0090749287753924,
      "multiplier_p95": 1.35,
      "score_mean": 0.061378912038552495,
      "score_std": 2.7627751607334203
    }
  },
  "delta": {
    "creatures": 49,
    "births": 76,
    "plants": -19,
    "feed_sum_energy": -700.8160640705482,
    "movement_cost": 501.1205754366965,
    "effective_founders": -0.27523540503272415,
    "top_founder_share": 0.004761976978722771
  }
}
```

### `experiments/results/pro_plan_lineage_trait_snapshot_summary.json`

```json
{
  "final3/seed_0/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 90,
    "founder_lineages_alive": 28,
    "effective_founder_lineages": 18.750000000000004,
    "top_founder_share": 0.1111111111111111,
    "generation_counts": {
      "2": 25,
      "1": 53,
      "0": 12
    },
    "generation_gt0_share": 0.8666666666666667,
    "trait_means": {
      "movement_efficiency": 1.0895147420135864,
      "sensory_acuity": 1.1387742827402219,
      "gut_efficiency": 0.73237112596232,
      "reach": 1.3025385836114494,
      "detox_capacity": 0.38591369008983983,
      "bite_force": 1.3293021953975164,
      "niche_width": 1.0033347497188827
    },
    "offspring_count_mean_snapshot": 0.044444444444444446,
    "selection_multiplier_mean_snapshot": 1.0037276839373745,
    "last_selection_summary": {
      "bucket_counts": [
        2,
        0,
        0,
        13,
        0,
        7,
        9,
        13
      ],
      "eligible_count": 44,
      "mode": "active",
      "multiplier_p05": 0.7454652439993171,
      "multiplier_p50": 0.9744445174014887,
      "multiplier_p95": 1.35,
      "score_mean": 0.057636483999357384,
      "score_std": 10.820714446290722
    },
    "lineage_link_events": {
      "count": 82,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "final3/seed_0/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 94,
    "founder_lineages_alive": 28,
    "effective_founder_lineages": 19.548672566371675,
    "top_founder_share": 0.10638297872340426,
    "generation_counts": {
      "2": 26,
      "1": 54,
      "0": 14
    },
    "generation_gt0_share": 0.851063829787234,
    "trait_means": {
      "movement_efficiency": 1.0902588116955587,
      "sensory_acuity": 1.1385886247931638,
      "gut_efficiency": 0.7356968156737314,
      "reach": 1.2961178513188318,
      "detox_capacity": 0.3724748337362723,
      "bite_force": 1.2984054354980517,
      "niche_width": 1.0045256827998386
    },
    "offspring_count_mean_snapshot": 0.06382978723404255,
    "selection_multiplier_mean_snapshot": 1.0036410068850397,
    "last_selection_summary": {
      "bucket_counts": [
        4,
        0,
        0,
        8,
        0,
        6,
        12,
        11
      ],
      "eligible_count": 41,
      "mode": "active",
      "multiplier_p05": 0.7789741999811913,
      "multiplier_p50": 1.000792417415733,
      "multiplier_p95": 1.35,
      "score_mean": 0.05783438693895576,
      "score_std": 12.598979021604997
    },
    "lineage_link_events": {
      "count": 86,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "final3/seed_1/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 76,
    "founder_lineages_alive": 30,
    "effective_founder_lineages": 22.562500000000007,
    "top_founder_share": 0.10526315789473684,
    "generation_counts": {
      "2": 17,
      "1": 49,
      "0": 10
    },
    "generation_gt0_share": 0.868421052631579,
    "trait_means": {
      "movement_efficiency": 1.0761493690991921,
      "sensory_acuity": 1.1492743313077254,
      "gut_efficiency": 0.7381811522991071,
      "reach": 1.341448234333411,
      "detox_capacity": 0.5251860933596276,
      "bite_force": 1.372358267451514,
      "niche_width": 0.9991683967625005
    },
    "offspring_count_mean_snapshot": 0.05263157894736842,
    "selection_multiplier_mean_snapshot": 0.996705573489484,
    "last_selection_summary": {
      "bucket_counts": [
        8,
        0,
        0,
        5,
        0,
        1,
        15,
        3
      ],
      "eligible_count": 32,
      "mode": "active",
      "multiplier_p05": 0.808349826218024,
      "multiplier_p50": 0.9703262872355743,
      "multiplier_p95": 1.2632744173979025,
      "score_mean": 0.0164253526319907,
      "score_std": 17.117697010069662
    },
    "lineage_link_events": {
      "count": 74,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "final3/seed_1/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 75,
    "founder_lineages_alive": 30,
    "effective_founder_lineages": 23.535564853556476,
    "top_founder_share": 0.09333333333333334,
    "generation_counts": {
      "2": 16,
      "1": 49,
      "0": 10
    },
    "generation_gt0_share": 0.8666666666666667,
    "trait_means": {
      "movement_efficiency": 1.0750092534948172,
      "sensory_acuity": 1.1487400307099027,
      "gut_efficiency": 0.7354334718855021,
      "reach": 1.3408499162147438,
      "detox_capacity": 0.5153070034648873,
      "bite_force": 1.3751023686971513,
      "niche_width": 0.9993263445915648
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 0.9985747157625013,
    "last_selection_summary": {
      "bucket_counts": [
        14,
        0,
        0,
        1,
        0,
        1,
        12,
        4
      ],
      "eligible_count": 32,
      "mode": "active",
      "multiplier_p05": 0.7605657880640418,
      "multiplier_p50": 0.9870730842311717,
      "multiplier_p95": 1.2251918013554914,
      "score_mean": 0.014970179012069141,
      "score_std": 16.546865726833456
    },
    "lineage_link_events": {
      "count": 72,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "final3/seed_2/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_2/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 87,
    "founder_lineages_alive": 29,
    "effective_founder_lineages": 19.76240208877286,
    "top_founder_share": 0.12643678160919541,
    "generation_counts": {
      "2": 21,
      "1": 50,
      "0": 16
    },
    "generation_gt0_share": 0.8160919540229885,
    "trait_means": {
      "movement_efficiency": 1.0879070395770225,
      "sensory_acuity": 1.1470433671104499,
      "gut_efficiency": 0.7702722821156953,
      "reach": 1.3006358332880603,
      "detox_capacity": 0.5934431790159739,
      "bite_force": 1.3476497784520287,
      "niche_width": 1.0037279134153398
    },
    "offspring_count_mean_snapshot": 0.04597701149425287,
    "selection_multiplier_mean_snapshot": 1.0082302069920508,
    "last_selection_summary": {
      "bucket_counts": [
        22,
        0,
        0,
        11,
        0,
        1,
        8,
        5
      ],
      "eligible_count": 47,
      "mode": "active",
      "multiplier_p05": 0.7412226446066871,
      "multiplier_p50": 0.9619444455076381,
      "multiplier_p95": 1.35,
      "score_mean": 0.04827503899723595,
      "score_std": 7.109016223724814
    },
    "lineage_link_events": {
      "count": 73,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "final3/seed_2/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_memory_microcosm_final_3seed/seed_2/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 84,
    "founder_lineages_alive": 28,
    "effective_founder_lineages": 19.932203389830494,
    "top_founder_share": 0.11904761904761904,
    "generation_counts": {
      "2": 21,
      "1": 49,
      "0": 14
    },
    "generation_gt0_share": 0.8333333333333334,
    "trait_means": {
      "movement_efficiency": 1.0893087442049485,
      "sensory_acuity": 1.1469082170370075,
      "gut_efficiency": 0.7695970907134156,
      "reach": 1.3096227598474128,
      "detox_capacity": 0.5906229655657949,
      "bite_force": 1.3613547836849471,
      "niche_width": 1.0037517713786293
    },
    "offspring_count_mean_snapshot": 0.047619047619047616,
    "selection_multiplier_mean_snapshot": 1.0119530442641573,
    "last_selection_summary": {
      "bucket_counts": [
        24,
        0,
        0,
        9,
        0,
        1,
        15,
        3
      ],
      "eligible_count": 52,
      "mode": "active",
      "multiplier_p05": 0.6959342529753181,
      "multiplier_p50": 0.9914904046348858,
      "multiplier_p95": 1.35,
      "score_mean": 0.04220593502085345,
      "score_std": 6.600428985542923
    },
    "lineage_link_events": {
      "count": 74,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/tiny_dense/seed_0/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 64,
    "founder_lineages_alive": 23,
    "effective_founder_lineages": 18.788990825688074,
    "top_founder_share": 0.09375,
    "generation_counts": {
      "1": 45,
      "2": 8,
      "0": 11
    },
    "generation_gt0_share": 0.828125,
    "trait_means": {
      "movement_efficiency": 1.0545619140408649,
      "sensory_acuity": 1.1496794717945162,
      "gut_efficiency": 0.7264277556247246,
      "reach": 1.4362466210336418,
      "detox_capacity": 0.3927637004153654,
      "bite_force": 1.6176306669346376,
      "niche_width": 1.0084551740344598
    },
    "offspring_count_mean_snapshot": 0.03125,
    "selection_multiplier_mean_snapshot": 0.9927062432889666,
    "last_selection_summary": {
      "bucket_counts": [
        13,
        0,
        1,
        4,
        0,
        1,
        13,
        5
      ],
      "eligible_count": 37,
      "mode": "active",
      "multiplier_p05": 0.7230993099542999,
      "multiplier_p50": 0.9328759389267314,
      "multiplier_p95": 1.35,
      "score_mean": 0.029038632520414092,
      "score_std": 19.60439950413083
    },
    "lineage_link_events": {
      "count": 55,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/tiny_dense/seed_0/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 65,
    "founder_lineages_alive": 22,
    "effective_founder_lineages": 18.13304721030043,
    "top_founder_share": 0.09230769230769231,
    "generation_counts": {
      "1": 46,
      "2": 7,
      "0": 12
    },
    "generation_gt0_share": 0.8153846153846154,
    "trait_means": {
      "movement_efficiency": 1.0527163126321375,
      "sensory_acuity": 1.1485752062705852,
      "gut_efficiency": 0.7284270036328708,
      "reach": 1.4528345513332346,
      "detox_capacity": 0.3863696144879071,
      "bite_force": 1.6541889959931229,
      "niche_width": 1.0082615365296315
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 0.9991767358543897,
    "last_selection_summary": {
      "bucket_counts": [
        4,
        0,
        1,
        7,
        0,
        8,
        13,
        6
      ],
      "eligible_count": 39,
      "mode": "active",
      "multiplier_p05": 0.7848451885195658,
      "multiplier_p50": 0.9492664388707102,
      "multiplier_p95": 1.35,
      "score_mean": 0.028897859208569923,
      "score_std": 17.904153576116236
    },
    "lineage_link_events": {
      "count": 54,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/tiny_dense/seed_1/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 37,
    "founder_lineages_alive": 16,
    "effective_founder_lineages": 11.314049586776855,
    "top_founder_share": 0.13513513513513514,
    "generation_counts": {
      "2": 4,
      "1": 29,
      "0": 4
    },
    "generation_gt0_share": 0.8918918918918919,
    "trait_means": {
      "movement_efficiency": 1.092929918181644,
      "sensory_acuity": 1.135960287016791,
      "gut_efficiency": 0.7040636792467109,
      "reach": 1.183292073031535,
      "detox_capacity": 0.4130918577842141,
      "bite_force": 1.0903605825947345,
      "niche_width": 1.002708183287996
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0086539989106935,
    "last_selection_summary": {
      "bucket_counts": [
        5,
        0,
        0,
        4,
        0,
        0,
        0,
        1
      ],
      "eligible_count": 10,
      "mode": "active",
      "multiplier_p05": 0.8094053160022454,
      "multiplier_p50": 0.9801069529402852,
      "multiplier_p95": 1.1421399157627858,
      "score_mean": 0.12522078416633034,
      "score_std": 8.959716492675984
    },
    "lineage_link_events": {
      "count": 36,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/tiny_dense/seed_1/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 35,
    "founder_lineages_alive": 16,
    "effective_founder_lineages": 12.12871287128713,
    "top_founder_share": 0.14285714285714285,
    "generation_counts": {
      "1": 28,
      "0": 4,
      "2": 3
    },
    "generation_gt0_share": 0.8857142857142857,
    "trait_means": {
      "movement_efficiency": 1.097811647905644,
      "sensory_acuity": 1.1365541875702998,
      "gut_efficiency": 0.6971580708175351,
      "reach": 1.1919674794886796,
      "detox_capacity": 0.4018738223814265,
      "bite_force": 1.084875949337014,
      "niche_width": 1.0008712901548416
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0091598127658299,
    "last_selection_summary": {
      "bucket_counts": [
        5,
        0,
        0,
        5,
        0,
        0,
        0,
        4
      ],
      "eligible_count": 14,
      "mode": "active",
      "multiplier_p05": 0.6991973400236118,
      "multiplier_p50": 1.0290711915282131,
      "multiplier_p95": 1.2138815530975082,
      "score_mean": 0.078455610643559,
      "score_std": 10.806307424741666
    },
    "lineage_link_events": {
      "count": 33,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/baseline96/seed_0/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 58,
    "founder_lineages_alive": 22,
    "effective_founder_lineages": 18.483516483516485,
    "top_founder_share": 0.06896551724137931,
    "generation_counts": {
      "1": 41,
      "2": 7,
      "0": 10
    },
    "generation_gt0_share": 0.8275862068965517,
    "trait_means": {
      "movement_efficiency": 1.0504014623695062,
      "sensory_acuity": 1.1482646781719965,
      "gut_efficiency": 0.7302624021922458,
      "reach": 1.4633221074347864,
      "detox_capacity": 0.41204245318124244,
      "bite_force": 1.6612729692968928,
      "niche_width": 1.0075241720278567
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 0.9949474989684246,
    "last_selection_summary": {
      "bucket_counts": [
        15,
        0,
        0,
        5,
        0,
        2,
        9,
        5
      ],
      "eligible_count": 36,
      "mode": "active",
      "multiplier_p05": 0.7611237776406425,
      "multiplier_p50": 0.9503765967938442,
      "multiplier_p95": 1.35,
      "score_mean": 0.016816396105446288,
      "score_std": 29.74946510269814
    },
    "lineage_link_events": {
      "count": 50,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/baseline96/seed_0/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 58,
    "founder_lineages_alive": 22,
    "effective_founder_lineages": 18.282608695652172,
    "top_founder_share": 0.08620689655172414,
    "generation_counts": {
      "1": 41,
      "2": 5,
      "0": 12
    },
    "generation_gt0_share": 0.7931034482758621,
    "trait_means": {
      "movement_efficiency": 1.0553351075129394,
      "sensory_acuity": 1.1487121839358887,
      "gut_efficiency": 0.7348235511516281,
      "reach": 1.4637371897825906,
      "detox_capacity": 0.38679879406691053,
      "bite_force": 1.6707998014494363,
      "niche_width": 1.009467723549212
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0011722952378492,
    "last_selection_summary": {
      "bucket_counts": [
        3,
        0,
        0,
        5,
        0,
        5,
        8,
        5
      ],
      "eligible_count": 26,
      "mode": "active",
      "multiplier_p05": 0.7885986268140431,
      "multiplier_p50": 0.8955909304792535,
      "multiplier_p95": 1.35,
      "score_mean": 0.02569586415562316,
      "score_std": 31.13995619992626
    },
    "lineage_link_events": {
      "count": 47,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/baseline96/seed_1/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 45,
    "founder_lineages_alive": 17,
    "effective_founder_lineages": 12.89808917197452,
    "top_founder_share": 0.1111111111111111,
    "generation_counts": {
      "2": 9,
      "1": 31,
      "0": 5
    },
    "generation_gt0_share": 0.8888888888888888,
    "trait_means": {
      "movement_efficiency": 1.1020161320179744,
      "sensory_acuity": 1.1363105476564832,
      "gut_efficiency": 0.7125879860549231,
      "reach": 1.1575376180575954,
      "detox_capacity": 0.416684379532721,
      "bite_force": 1.0337142135761679,
      "niche_width": 1.0034165081475337
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0214726886881482,
    "last_selection_summary": {
      "bucket_counts": [
        8,
        0,
        0,
        3,
        0,
        0,
        0,
        4
      ],
      "eligible_count": 15,
      "mode": "active",
      "multiplier_p05": 0.65,
      "multiplier_p50": 1.1002414604722848,
      "multiplier_p95": 1.35,
      "score_mean": 0.12741076674685595,
      "score_std": 22.06714644154935
    },
    "lineage_link_events": {
      "count": 42,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/baseline96/seed_1/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 49,
    "founder_lineages_alive": 18,
    "effective_founder_lineages": 14.040935672514623,
    "top_founder_share": 0.12244897959183673,
    "generation_counts": {
      "2": 9,
      "1": 36,
      "0": 4
    },
    "generation_gt0_share": 0.9183673469387755,
    "trait_means": {
      "movement_efficiency": 1.1052191272927308,
      "sensory_acuity": 1.137346993356335,
      "gut_efficiency": 0.7130640103609883,
      "reach": 1.1303936911359123,
      "detox_capacity": 0.43398172403414315,
      "bite_force": 1.0004424831826164,
      "niche_width": 1.0025998086798638
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0222931843377088,
    "last_selection_summary": {
      "bucket_counts": [
        10,
        0,
        0,
        5,
        0,
        0,
        0,
        4
      ],
      "eligible_count": 19,
      "mode": "active",
      "multiplier_p05": 0.6935370182474122,
      "multiplier_p50": 1.0636093626089493,
      "multiplier_p95": 1.35,
      "score_mean": 0.14652790819377,
      "score_std": 12.677093142462667
    },
    "lineage_link_events": {
      "count": 46,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/sparse144/seed_0/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 63,
    "founder_lineages_alive": 24,
    "effective_founder_lineages": 18.990430622009576,
    "top_founder_share": 0.07936507936507936,
    "generation_counts": {
      "1": 45,
      "2": 9,
      "0": 9
    },
    "generation_gt0_share": 0.8571428571428571,
    "trait_means": {
      "movement_efficiency": 1.0538877779920044,
      "sensory_acuity": 1.148857604615272,
      "gut_efficiency": 0.7295418854030497,
      "reach": 1.4291866578291803,
      "detox_capacity": 0.39399018988054213,
      "bite_force": 1.6091692175966739,
      "niche_width": 1.0083820331918194
    },
    "offspring_count_mean_snapshot": 0.031746031746031744,
    "selection_multiplier_mean_snapshot": 0.9917674595705064,
    "last_selection_summary": {
      "bucket_counts": [
        3,
        0,
        0,
        9,
        0,
        10,
        6,
        9
      ],
      "eligible_count": 37,
      "mode": "active",
      "multiplier_p05": 0.7414261697711262,
      "multiplier_p50": 0.9308390379038917,
      "multiplier_p95": 1.35,
      "score_mean": 0.017856526443462185,
      "score_std": 22.139680222029693
    },
    "lineage_link_events": {
      "count": 55,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/sparse144/seed_0/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 63,
    "founder_lineages_alive": 23,
    "effective_founder_lineages": 18.290322580645167,
    "top_founder_share": 0.09523809523809523,
    "generation_counts": {
      "2": 9,
      "1": 44,
      "0": 10
    },
    "generation_gt0_share": 0.8412698412698413,
    "trait_means": {
      "movement_efficiency": 1.0540633220363138,
      "sensory_acuity": 1.1485326225984662,
      "gut_efficiency": 0.7292619884086904,
      "reach": 1.4430079734337233,
      "detox_capacity": 0.39275293118477334,
      "bite_force": 1.6321119901960879,
      "niche_width": 1.008543465638863
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 0.9892895689470566,
    "last_selection_summary": {
      "bucket_counts": [
        5,
        0,
        0,
        6,
        0,
        4,
        11,
        12
      ],
      "eligible_count": 38,
      "mode": "active",
      "multiplier_p05": 0.783468806308582,
      "multiplier_p50": 0.9302230649900196,
      "multiplier_p95": 1.35,
      "score_mean": 0.027944075768539182,
      "score_std": 21.54633582535406
    },
    "lineage_link_events": {
      "count": 54,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/sparse144/seed_1/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 48,
    "founder_lineages_alive": 17,
    "effective_founder_lineages": 13.395348837209303,
    "top_founder_share": 0.125,
    "generation_counts": {
      "2": 6,
      "1": 36,
      "0": 6
    },
    "generation_gt0_share": 0.875,
    "trait_means": {
      "movement_efficiency": 1.0979478244716498,
      "sensory_acuity": 1.136528707941373,
      "gut_efficiency": 0.707250000009807,
      "reach": 1.1533275168295953,
      "detox_capacity": 0.4337276639018813,
      "bite_force": 1.0328220011387017,
      "niche_width": 1.0015043258283765
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.0240101283598333,
    "last_selection_summary": {
      "bucket_counts": [
        4,
        0,
        0,
        6,
        0,
        0,
        3,
        6
      ],
      "eligible_count": 19,
      "mode": "active",
      "multiplier_p05": 0.65,
      "multiplier_p50": 1.1137718273749542,
      "multiplier_p95": 1.35,
      "score_mean": 0.09980249138654565,
      "score_std": 52.35017154709818
    },
    "lineage_link_events": {
      "count": 45,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/sparse144/seed_1/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 46,
    "founder_lineages_alive": 18,
    "effective_founder_lineages": 14.106666666666664,
    "top_founder_share": 0.10869565217391304,
    "generation_counts": {
      "2": 5,
      "1": 36,
      "0": 5
    },
    "generation_gt0_share": 0.8913043478260869,
    "trait_means": {
      "movement_efficiency": 1.1007799601950863,
      "sensory_acuity": 1.137005302750546,
      "gut_efficiency": 0.7087615936170586,
      "reach": 1.1447079150735042,
      "detox_capacity": 0.42333650245706034,
      "bite_force": 1.014588019701692,
      "niche_width": 1.002822444749031
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 1.020374950926232,
    "last_selection_summary": {
      "bucket_counts": [
        5,
        0,
        0,
        6,
        0,
        0,
        5,
        3
      ],
      "eligible_count": 19,
      "mode": "active",
      "multiplier_p05": 0.65,
      "multiplier_p50": 1.0582843072885637,
      "multiplier_p95": 1.3001607028204398,
      "score_mean": 0.10382190390675014,
      "score_std": 38.7745574232
    },
    "lineage_link_events": {
      "count": 43,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/scaled144/seed_0/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_0/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 130,
    "founder_lineages_alive": 48,
    "effective_founder_lineages": 35.95744680851062,
    "top_founder_share": 0.06923076923076923,
    "generation_counts": {
      "2": 23,
      "1": 88,
      "0": 19
    },
    "generation_gt0_share": 0.8538461538461538,
    "trait_means": {
      "movement_efficiency": 1.08155793883234,
      "sensory_acuity": 1.1439373916616808,
      "gut_efficiency": 0.7231343131942393,
      "reach": 1.3569552413517465,
      "detox_capacity": 0.3674276012637939,
      "bite_force": 1.4272124176570573,
      "niche_width": 1.00355895012763
    },
    "offspring_count_mean_snapshot": 0.0,
    "selection_multiplier_mean_snapshot": 0.9990182481461111,
    "last_selection_summary": {
      "bucket_counts": [
        10,
        0,
        0,
        13,
        0,
        5,
        24,
        15
      ],
      "eligible_count": 67,
      "mode": "active",
      "multiplier_p05": 0.7842907661014744,
      "multiplier_p50": 0.950621999054943,
      "multiplier_p95": 1.35,
      "score_mean": 0.04878521238654018,
      "score_std": 20.14072648232082
    },
    "lineage_link_events": {
      "count": 119,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/scaled144/seed_0/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_0/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 128,
    "founder_lineages_alive": 48,
    "effective_founder_lineages": 34.27615062761506,
    "top_founder_share": 0.0703125,
    "generation_counts": {
      "2": 23,
      "1": 87,
      "0": 18
    },
    "generation_gt0_share": 0.859375,
    "trait_means": {
      "movement_efficiency": 1.0807318780059347,
      "sensory_acuity": 1.1448377302987502,
      "gut_efficiency": 0.7239401276598277,
      "reach": 1.3546853744040714,
      "detox_capacity": 0.3742613518012252,
      "bite_force": 1.4220433063359088,
      "niche_width": 1.0034192969086824
    },
    "offspring_count_mean_snapshot": 0.03125,
    "selection_multiplier_mean_snapshot": 0.9991625696988629,
    "last_selection_summary": {
      "bucket_counts": [
        14,
        0,
        1,
        11,
        0,
        4,
        23,
        16
      ],
      "eligible_count": 69,
      "mode": "active",
      "multiplier_p05": 0.7853135119951661,
      "multiplier_p50": 0.9562099370816085,
      "multiplier_p95": 1.35,
      "score_mean": 0.024184078131532376,
      "score_std": 15.621750132024449
    },
    "lineage_link_events": {
      "count": 119,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/scaled144/seed_1/memory_microcosm_ablation": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_1/memory_microcosm_ablation/memory_microcosm_ablation/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 138,
    "founder_lineages_alive": 49,
    "effective_founder_lineages": 36.906976744186025,
    "top_founder_share": 0.050724637681159424,
    "generation_counts": {
      "2": 33,
      "1": 90,
      "0": 15
    },
    "generation_gt0_share": 0.8913043478260869,
    "trait_means": {
      "movement_efficiency": 1.0925291733471079,
      "sensory_acuity": 1.1410166975899014,
      "gut_efficiency": 0.7110279291088549,
      "reach": 1.2298524171859027,
      "detox_capacity": 0.5179332386409647,
      "bite_force": 1.1745263703216025,
      "niche_width": 0.9962378006012365
    },
    "offspring_count_mean_snapshot": 0.014492753623188406,
    "selection_multiplier_mean_snapshot": 0.9966238684328877,
    "last_selection_summary": {
      "bucket_counts": [
        23,
        0,
        0,
        18,
        0,
        2,
        9,
        14
      ],
      "eligible_count": 66,
      "mode": "active",
      "multiplier_p05": 0.7261129853436736,
      "multiplier_p50": 0.9545646269875995,
      "multiplier_p95": 1.35,
      "score_mean": 0.05146051067485478,
      "score_std": 15.32374690694139
    },
    "lineage_link_events": {
      "count": 132,
      "avg_generation": 0,
      "max_generation": 0
    }
  },
  "env2/scaled144/seed_1/memory_microcosm_showcase": {
    "db": "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_1/memory_microcosm_showcase/memory_microcosm_showcase/telemetry.sqlite",
    "final_snapshot_tick": 3550,
    "alive_snapshot_count": 151,
    "founder_lineages_alive": 50,
    "effective_founder_lineages": 36.48159999999998,
    "top_founder_share": 0.052980132450331126,
    "generation_counts": {
      "2": 41,
      "1": 95,
      "0": 15
    },
    "generation_gt0_share": 0.9006622516556292,
    "trait_means": {
      "movement_efficiency": 1.0936960098869746,
      "sensory_acuity": 1.1401823532660271,
      "gut_efficiency": 0.7074057384961571,
      "reach": 1.225843261469477,
      "detox_capacity": 0.5067792184978421,
      "bite_force": 1.1482888745564497,
      "niche_width": 0.996223314114352
    },
    "offspring_count_mean_snapshot": 0.013245033112582781,
    "selection_multiplier_mean_snapshot": 1.007377243637362,
    "last_selection_summary": {
      "bucket_counts": [
        23,
        0,
        0,
        14,
        0,
        0,
        10,
        27
      ],
      "eligible_count": 74,
      "mode": "active",
      "multiplier_p05": 0.7903986763332499,
      "multiplier_p50": 0.9833292880534711,
      "multiplier_p95": 1.35,
      "score_mean": 0.07099461968882785,
      "score_std": 25.53148515509195
    },
    "lineage_link_events": {
      "count": 143,
      "avg_generation": 0,
      "max_generation": 0
    }
  }
}
```

### `experiments/results/pro_plan_memory_grid_log_summary.json`

```json
{
  "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_0/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0248,
    "grazing_mean": 0.378,
    "danger_mean": 0.1835,
    "corpse_mean": 0.0212,
    "traffic_active": 1024,
    "grazing_active": 1024,
    "danger_active": 1024,
    "corpse_active": 1024
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/tiny_dense/seed_1/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0117,
    "grazing_mean": 0.1749,
    "danger_mean": 0.1443,
    "corpse_mean": 0.0288,
    "traffic_active": 1024,
    "grazing_active": 1024,
    "danger_active": 1024,
    "corpse_active": 1024
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_0/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0196,
    "grazing_mean": 0.067,
    "danger_mean": 0.0294,
    "corpse_mean": 0.0021,
    "traffic_active": 5136,
    "grazing_active": 5116,
    "danger_active": 4356,
    "corpse_active": 4871
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/sparse144/seed_1/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0073,
    "grazing_mean": 0.0551,
    "danger_mean": 0.0361,
    "corpse_mean": 0.0057,
    "traffic_active": 5147,
    "grazing_active": 5168,
    "danger_active": 3986,
    "corpse_active": 4798
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_0/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0223,
    "grazing_mean": 0.1392,
    "danger_mean": 0.0719,
    "corpse_mean": 0.0056,
    "traffic_active": 5184,
    "grazing_active": 5184,
    "danger_active": 5033,
    "corpse_active": 5179
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/scaled144/seed_1/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0212,
    "grazing_mean": 0.1513,
    "danger_mean": 0.0585,
    "corpse_mean": 0.0066,
    "traffic_active": 5182,
    "grazing_active": 5184,
    "danger_active": 4847,
    "corpse_active": 5184
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_0/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0217,
    "grazing_mean": 0.1175,
    "danger_mean": 0.0691,
    "corpse_mean": 0.0046,
    "traffic_active": 2304,
    "grazing_active": 2304,
    "danger_active": 2267,
    "corpse_active": 2290
  },
  "experiments/results/pro_plan_environment_sensitivity_2seed/baseline96/seed_1/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.0136,
    "grazing_mean": 0.1274,
    "danger_mean": 0.0671,
    "corpse_mean": 0.0057,
    "traffic_active": 2199,
    "grazing_active": 2298,
    "danger_active": 2124,
    "corpse_active": 2259
  },
  "experiments/results/pro_plan_environment_scaled144_7200/scaled144/seed_1/memory_microcosm_showcase/run.log": {
    "traffic_mean": 0.1581,
    "grazing_mean": 0.2125,
    "danger_mean": 0.126,
    "corpse_mean": 0.0094,
    "traffic_active": 5184,
    "grazing_active": 5184,
    "danger_active": 5184,
    "corpse_active": 5184
  }
}
```

## Embedded Command Context


These are the exact command shapes used for the most important evidence. The full per-run DBs live under `experiments/results/`, but the summary JSON above is embedded for a codebase-free handoff.

```bash
# Build and full test verification
cmake --build /tmp/evol-debug-build --target sim_app sim_tests -j 8
ctest --test-dir /tmp/evol-debug-build --output-on-failure -j 8

# Final compact memory matrix, 3 matched seeds, 3600 ticks
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_memory_microcosm_final_3seed/... SIM_RUN_ID=memory_microcosm_ablation|memory_microcosm_showcase SIM_STEPS=3600 EVOL_GENOME_SEED=10101..10103 EVOL_REPRODUCTION_SEED=20202..20204 SIM_TERRAIN_SEED=30303..30305 SIM_BIOME_SEED=40404..40406 SIM_WATER_SEED=50505..50507 SIM_PLANT_SEED=60606..60608 /tmp/evol-debug-build/bin/sim_app

# Environment sensitivity matrix, 2 matched seeds, 3600 ticks
# Variants:
# tiny_dense:  size=64,  pop=80,  plants=260
# baseline96:  size=96,  pop=80,  plants=260
# sparse144:   size=144, pop=80,  plants=260
# scaled144:   size=144, pop=180, plants=585
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_environment_sensitivity_2seed/... SIM_RUN_ID=memory_microcosm_ablation|memory_microcosm_showcase SIM_STEPS=3600 SIM_TERRAIN_SIZE=<64|96|144> SIM_INITIAL_POPULATION=<80|180> SIM_INITIAL_PLANTS=<260|585> EVOL_GENOME_SEED=11101..11102 EVOL_REPRODUCTION_SEED=22202..22203 SIM_TERRAIN_SEED=33303..33304 SIM_BIOME_SEED=44404..44405 SIM_WATER_SEED=55505..55506 SIM_PLANT_SEED=66606..66607 /tmp/evol-debug-build/bin/sim_app

# Longer density-restored probe, 7200 ticks
SIM_PRESET=memory_microcosm_ablation|memory_microcosm_showcase SIM_OUTPUT_DIR=experiments/results/pro_plan_environment_scaled144_7200/... SIM_RUN_ID=memory_microcosm_ablation|memory_microcosm_showcase SIM_STEPS=7200 SIM_TERRAIN_SIZE=144 SIM_INITIAL_POPULATION=180 SIM_INITIAL_PLANTS=585 EVOL_GENOME_SEED=11102 EVOL_REPRODUCTION_SEED=22203 SIM_TERRAIN_SEED=33304 SIM_BIOME_SEED=44405 SIM_WATER_SEED=55506 SIM_PLANT_SEED=66607 /tmp/evol-debug-build/bin/sim_app
```
