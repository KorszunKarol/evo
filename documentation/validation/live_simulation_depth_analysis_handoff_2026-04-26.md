# Live Simulation Depth Analysis Handoff - 2026-04-26

## Mission

The next phase should be hands-on live analysis, not another speculative feature push.

The core question is:

> When the simulation is actually running, what is happening, what is not happening, and where does the system still feel shallow?

The next agent should run simulations, inspect telemetry, watch population/resource dynamics, compare matched seeds, and identify the real bottlenecks in emergence. Do not assume the next best move is another brain architecture, hydration tweak, or movement rewrite until the live system shows where behavior is thin.

## Current Project State

This checkout is very dirty and contains several overlapping recent efforts:

- Hydration and plant-water ecology are implemented.
- Ecological memory and brain matrix tooling exist.
- A first `locomotion_v1` movement foundation is implemented.
- Movement validation exists but is not yet decisive.
- Disk pressure was fixed enough to continue long runs: root filesystem had been 100% full, now roughly 26 GB free after clearing old `/tmp` scratch artifacts.

Do not revert unrelated dirty work. Many files changed before this phase. Treat the working tree as a shared research branch.

## Recent Movement Work

Implemented or partially implemented:

- `MovementModel::LegacyImpulse` and `MovementModel::LocomotionV1`.
- Body-relative movement outputs:
  - `turn`
  - `throttle`
  - `brake`
  - `strafe`
  - `desired_speed`
- New locomotion components:
  - `LocomotionIntentComponent`
  - `LocomotionTraitsComponent`
  - `LocomotionStateComponent`
- Terrain and water movement effects:
  - slope penalty
  - water drag/swim factor
  - locomotion effort cost
- Brain/perception additions:
  - water bearing/distance/confidence inputs
  - water gradient and shoreline affordance inputs
  - locomotion command telemetry
- Positive-control water movement scaffold:
  - `EVOL_WATER_MOVEMENT_SCAFFOLD=off|soft|full`
- Runtime selection:
  - `EVOL_MOVEMENT_MODEL=legacy|locomotion_v1`
- Batch harness:
  - `experiments/movement_ecology_matrix.py`
- Existing tiny smoke output:
  - `experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_smoke/summary.json`
  - `experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_smoke/reports/findings.md`

The constrained smoke result was `HOLD`, not a success:

- Locomotion stayed viable.
- Water scaffold slightly increased water alignment.
- No meaningful drinking/dehydration difference appeared because the run was too short.
- Longer validation was blocked first by disk pressure, then interrupted during rebuild.

## Known Validation Before Interruption

These checks had passed earlier after the locomotion implementation:

```bash
python3 -m py_compile experiments/movement_ecology_matrix.py
cmake --build build/linux-debug --target sim_tests sim_app -j 4
ctest --test-dir build/linux-debug -R "(LocomotionSystem|WaterEcology|VisionSystem|TelemetrySystem|RuntimeContracts|ScenarioPresetTests|PhysicsWorldBounds|ContactSense)" --output-on-failure
```

The focused CTest run passed `41/41`.

After that, `EVOL_LOG_LEVEL` was added to `sim/src/main.cpp` and the movement matrix was configured to use `EVOL_LOG_LEVEL=error`. A recovered rebuild was started but interrupted. Before running long experiments, rebuild and rerun the focused tests.

## Important Changed Files For This Phase

Movement and locomotion:

- `sim/include/evolution/sim/components.h`
- `sim/include/evolution/sim/frame_ai_state.h`
- `sim/include/evolution/sim/scenario.h`
- `sim/include/evolution/sim/motor_system.h`
- `sim/src/motor_system.cpp`
- `sim/src/brain_inference_system.cpp`
- `sim/include/evolution/sim/brain_inference_system.h`
- `sim/src/perception/vision_system.cpp`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/src/genetics/genome_storage.cpp`

Runtime and scenario wiring:

- `sim/src/main.cpp`
- `sim/src/scenario.cpp`

Telemetry and validation:

- `sim/include/evolution/sim/telemetry_system.h`
- `sim/src/telemetry/telemetry_system.cpp`
- `experiments/movement_ecology_matrix.py`
- `analysis/telemetry/README.md`
- `tests/sim/test_locomotion_system.cpp`
- `CMakeLists.txt`

## First Action For Next Agent

Start by checking the current live state:

```bash
pgrep -af "cmake --build|ninja|sim_app|movement_ecology_matrix" || true
df -h / /tmp /home/karolito/evolution
git status --short
```

Then rebuild:

```bash
cmake --build build/linux-debug --target sim_tests sim_app -j 4
```

Then run focused tests:

```bash
ctest --test-dir build/linux-debug -R "(LocomotionSystem|WaterEcology|VisionSystem|TelemetrySystem|RuntimeContracts|ScenarioPresetTests|PhysicsWorldBounds|ContactSense)" --output-on-failure
```

If those pass, run the next live-analysis matrix.

## Recommended Live Analysis Runs

### 1. Movement/Water Positive-Control Matrix

Use the existing harness, but do not over-trust a tiny smoke. Run at least 2-3 seeds and enough ticks for hydration to matter.

Suggested first pass:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
python3 experiments/movement_ecology_matrix.py \
  --out-dir experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live \
  --ticks 1200 \
  --seeds 3 \
  --force
```

If runtime is too slow, use:

```bash
EVOL_SIM_APP=build/linux-debug/bin/sim_app \
python3 experiments/movement_ecology_matrix.py \
  --out-dir experiments/results/movement_ecology/20260426_locomotion_v1_water_affordance_live_short \
  --ticks 720 \
  --seeds 3 \
  --force
```

Read:

- `summary.json`
- `reports/findings.md`
- per-run `telemetry.sqlite`
- per-run `sim.log`

Do not treat `HOLD` as failure of movement itself. It may mean hydration pressure is too weak, water distribution too forgiving, or telemetry is not measuring the relevant behavior.

### 2. One Live Run With High Observability

Run a single seed with richer telemetry and inspect the SQLite directly.

Example:

```bash
SIM_PRESET=water_ecology \
SIM_OUTPUT_DIR=experiments/results/live_forensics/water_locomotion_seed1 \
SIM_RUN_ID=water_locomotion_seed1 \
SIM_STEPS=1800 \
EVOL_GENOME_SEED=10001 \
EVOL_REPRODUCTION_SEED=20001 \
SIM_TERRAIN_SEED=30001 \
SIM_WATER_SEED=40001 \
SIM_PLANT_SEED=50001 \
EVOL_MOVEMENT_MODEL=locomotion_v1 \
EVOL_WATER_MOVEMENT_SCAFFOLD=full \
EVOL_FORAGING_SCAFFOLD=input_only \
EVOL_HYDRATION_ENABLED=1 \
EVOL_PLANT_WATER_ENABLED=1 \
EVOL_VISION_INTERVAL_TICKS=6 \
EVOL_BRAIN_INTERVAL_TICKS=3 \
SIM_TELEMETRY_PROFILE=sampled \
SIM_TELEMETRY_BRAIN_SAMPLE_RATE=0.10 \
SIM_TELEMETRY_MOVEMENT_SAMPLE_RATE=0.25 \
EVOL_LOG_LEVEL=error \
build/linux-debug/bin/sim_app
```

Then inspect:

```bash
sqlite3 experiments/results/live_forensics/water_locomotion_seed1/water_locomotion_seed1/telemetry.sqlite \
  "select tick, creature_count, plant_count, births_total, deaths_total from ticks order by tick desc limit 20;"
```

Also inspect payload fields from:

- `events where type='tick_snapshot'`
- `events where type='brain_output'`
- `events where type='actuation_applied'`
- `events where type='drink_event'`
- `events where type='entity_death'`
- `system_timings`

## What To Diagnose

The goal is to identify the simulation's actual shallowness. Suggested diagnostic questions:

### Ecology

- Do creatures meaningfully deplete food, or are plants too abundant/forgiving?
- Do plants regrow in a way that creates spatial gradients, or is food effectively everywhere?
- Does hydration create a real tradeoff, or is water pressure too weak to alter movement?
- Are water sources spatially meaningful, or are most creatures already close enough?
- Are deaths clustered by cause and location, or diffuse and uninformative?

### Movement

- Are creatures actually translating across the map, or mostly jittering locally?
- Does `locomotion_v1` produce enough displacement to discover water/food patches?
- Is `speed_fraction` too low?
- Is `stuck_time_s` rising?
- Does braking/turning dominate forward movement?
- Is water alignment high because creatures seek water, or because geometry/sensors are biased?

### Perception

- Are water bearings stable and useful, or mostly zero/noisy?
- Is vision cadence too slow or too expensive?
- Are plant/food bearings meaningful enough for brains to exploit?
- Are sensors saturated, making all states look similar?

### Brain/Decision

- Are brain outputs changing with thirst/energy, or staying near a constant policy?
- Does the scaffold have a measurable effect on final commands?
- Does `input_only` already align with water by accident?
- Are raw commands too weak after conversion into locomotion?

### Performance

- Which systems dominate `system_timings`?
- Does movement itself stay cheap compared with vision/feeding/brain/physics?
- Are telemetry writes becoming a bottleneck?
- Does sampled telemetry keep DB size manageable for long runs?

## Signs Of Real Depth

Look for these before adding new mechanics:

- Matched-seed runs diverge meaningfully when a pressure is enabled.
- Creatures redistribute spatially toward/away from resources.
- Death causes and locations reveal ecological structure.
- Resource gradients persist long enough for behavior to matter.
- Movement creates exploration, not just local jitter.
- Different scaffolds or sensors change behavior without hard-coding outcomes.
- Population, births, deaths, and resource levels respond coherently.

## Signs Of Shallow System Behavior

If these appear, diagnose before expanding:

- No drinking events despite hydration being enabled.
- No dehydration deaths even under stress.
- Water scaffold affects telemetry fields but not survival/resource use.
- Creatures die mainly from generic energy loss without spatial pattern.
- Plants remain abundant and uniformly accessible.
- Movement cost exists but does not change ecological outcomes.
- Brains output near-constant motor commands.
- Long runs only differ by random drift, not by system pressure.

## Likely Next Fixes Depending On Evidence

Do not apply these blindly. Use live telemetry first.

If hydration never matters:

- Increase thirst pressure in a dedicated stress scenario.
- Move initial creatures farther from water.
- Reduce passive hydration safety.
- Verify water-source geometry and drink radius.

If movement is too local:

- Increase forward drive range or reduce movement costs.
- Tune drag/traction.
- Check physics damping and velocity caps.
- Add displacement/path-length telemetry.

If resources are too forgiving:

- Reduce initial plant density in stress scenarios.
- Make plant-water stress affect regrowth more strongly.
- Add patchier plant distributions.
- Inspect plant biomass and local depletion maps.

If brains are constant/noisy:

- Add brain-output distribution reports.
- Compare raw and final commands.
- Check whether input scaling saturates.
- Run fixed scripted positive controls only as diagnostics, not as product behavior.

If performance blocks live analysis:

- Lower telemetry sample rates.
- Increase perception/brain cadence.
- Use `EVOL_LOG_LEVEL=error`.
- Keep SQLite runs short but matched.
- Summarize and delete failed partial runs.

## Acceptance Criteria For This Phase

The phase is complete when the next agent can answer:

1. What are creatures actually doing spatially over time?
2. Which ecological pressures are currently real versus nominal?
3. Which system is the main shallow bottleneck: movement, perception, resources, hydration, brain outputs, reproduction, or performance?
4. What one change should be made next, with telemetry evidence?
5. Which generated runs support that conclusion?

The expected output should be a short forensic report in `documentation/validation/`, with exact run paths, summary tables, and a recommendation. Do not end with only "tests passed"; this phase is about understanding the live simulation.

