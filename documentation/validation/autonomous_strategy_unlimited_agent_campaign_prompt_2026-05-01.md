# Unlimited-Agent Prompt: Autonomous Patch Strategy Telemetry Campaign

You are a second analysis agent working in:

```text
/home/karolito/evolution-sim
branch: work/sim
date context: 2026-05-01
```

You have permission to spend a lot of context on log/telemetry forensics. Your job is not to implement a feature first. Your job is to run a rigorous telemetry campaign and report what the creatures are actually doing, especially around autonomous foraging, boundary camping, patch navigation, and scaffold/no-scaffold behavior.

Do not commit. Do not revert dirty tracked files. Do not delete generated artifacts unless disk pressure is severe, and if you delete anything, preserve `summary.json`, `report.md`, `patch_ecology_report.json`, `patch_ecology_report.md`, and any scripts you wrote.

## Current State

The recent sprint added:

- Movement cost feeding into ecological fitness accounting.
- New presets:
  - `patch_autonomous_strategy_validation`
  - `patch_autonomous_strategy_no_scaffold`
- A first forensic report:
  - `documentation/validation/autonomous_strategy_deep_telemetry_forensic_report_2026-05-01.md`
- A first prompt:
  - `documentation/validation/autonomous_strategy_deep_telemetry_prompt_2026-05-01.md`

Important code paths:

```text
sim/src/brain_inference_system.cpp
sim/src/motor_system.cpp
sim/src/environment/feeding_system.cpp
sim/src/environment/plant_systems.cpp
sim/src/environment/patch_ecology.cpp
sim/src/evolution_pressure_system.cpp
sim/src/scenario.cpp
sim/src/scenario_resolution.cpp
sim/src/scenario_registry.cpp
tests/sim/test_ecological_memory.cpp
tests/sim/test_evolution_pressure.cpp
tests/sim/test_scenarios.cpp
```

Before your campaign, verify the live tree:

```bash
cd /home/karolito/evolution-sim
pwd
git branch --show-current
git status --short
df -h .
```

Expect a dirty working tree. Preserve it.

## Very Important Recent Finding

The first deep forensic report found that the original 12000-tick InputOnly and no-scaffold runs were byte-for-byte identical even though `brain_foraging` and `foraging_scaffold` differed. It concluded that the no-scaffold validation was invalid.

After that report, the main agent patched the scaffold semantics:

- `ForagingScaffoldMode::Off` now removes easy aggregate plant-foraging inputs.
- `Off` and `InputOnly` no longer get hidden procedural patch-drive steering.
- `SoftHint` and `FullOverride` can still inject procedural steering.
- Full unit suite passed: `247/247`.

Run this to inspect the relevant diff:

```bash
git diff -- sim/src/brain_inference_system.cpp tests/sim/test_ecological_memory.cpp
```

Post-fix short probe artifacts:

```text
output/autonomous_strategy_validation/autonomous_strategy_post_scaffold_fix_20260501_225923/patch_autonomous_strategy_validation
output/autonomous_strategy_validation/autonomous_strategy_post_scaffold_fix_20260501_225923/patch_autonomous_strategy_no_scaffold
```

Post-fix short probe summary:

```text
InputOnly 3000 ticks:
  final tick 2999
  final creatures 54
  final plants 584
  births 40
  deaths 146
  matured offspring 12
  feeding events 16524
  last feeding tick 2999
  report passed, warning: memory_saturation
  sampled edge fraction at tick 2940: 22%

No-scaffold 3000 ticks:
  final tick 2999
  final creatures 55
  final plants 565
  births 41
  deaths 146
  matured offspring 12
  feeding events 16109
  last feeding tick 2391
  report passed, warning: memory_saturation
  sampled edge fraction at tick 2940: 46%

Tick hashes now differ:
  InputOnly:   1948e2946377af98a879ea8452e9d88969b40abf39d25183f963575c7b986197
  No-scaffold: ad00a94041ca3ea98de37016f07dc1a209c1b7ecf434c7d7517331a3beee30dc
```

This means the scaffold/no-scaffold toggle now has an effect, but the truly no-scaffold path is still suspicious: feeding stops early, edge clustering is much worse, and mature offspring may be reserve-driven rather than autonomous strategy.

## Goal

Answer, with evidence:

1. Can the no-scaffold preset actually sustain autonomous feeding, patch navigation, and mature offspring after the scaffold fix?
2. What exactly causes boundary camping?
3. Are creatures failing because of locomotion, brain outputs, patch sensors, patch memory, plant distribution, feeding access, or reproduction economics?
4. Which minimal simulation setting changes improve behavior without adding fake intelligence?
5. What should the main agent implement next?

Do not accept aggregate birth counts as success. A run with mature offspring but no feeding, boundary camping, and invalid patch navigation is not validated.

## Maximum Telemetry Settings

Use the built-in forensic profile for deep runs:

```bash
SIM_TELEMETRY_PROFILE=forensic
```

In code, `TelemetryProfile::Forensic` resolves to:

- tick metrics always
- system timings always
- event mode always
- entity snapshots every 10 ticks
- plant snapshot sample rate 1.0
- debug event sample rate 1.0
- feeding event sample rate 1.0
- brain trace sample rate 1.0
- movement trace sample rate 1.0

Also set:

```bash
SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30
EVOL_PATCH_TELEMETRY_INTERVAL_TICKS=60
EVOL_PATCH_TELEMETRY_TOP_N=512
EVOL_LOG_LEVEL=error
```

Forensic DBs can get large. Start with 1500-3000 tick runs. Only run longer after you know what you need.

## Required Build/Test Preflight

```bash
cmake --build --preset linux-release --target sim_tests sim_app -j 2
ctest --test-dir build/linux-release --output-on-failure -R "EcologicalMemorySystems.ForagingScaffoldModesSeparateHintFromOverride|LocomotionSystem.InputOnlyDoesNotApplyHiddenPlantSteeringInLocomotionV1|ScenarioPresetTests.PatchEcologyValidationPresetsEncodeContrasts|EvolutionPressureSystem.MovementCostReducesEcologicalReturn"
```

If these fail, stop and report the failure. Do not run a large telemetry campaign on a broken binary.

## Campaign Part A: Post-Fix Forensic Baseline Matrix

Run a matrix with matched seeds and maximum telemetry:

Dimensions:

- scaffold modes:
  - `off`
  - `input_only`
  - `soft_hint`
  - `full_override`
- seeds:
  - seed set A: genome 4242, reproduction 4343, terrain 4444, plant 4545
  - seed set B: genome 5252, reproduction 5353, terrain 5454, plant 5555
- steps:
  - start with `SIM_STEPS=3000`

Use `patch_autonomous_strategy_validation` as the base preset and override `EVOL_FORAGING_SCAFFOLD`.

Run script:

```bash
BASE=output/autonomous_strategy_validation/unlimited_agent_forensic_$(date +%Y%m%d_%H%M%S)
mkdir -p "$BASE"

for MODE in off input_only soft_hint full_override; do
  for SEEDSET in A B; do
    if [ "$SEEDSET" = "A" ]; then
      GENOME=4242; REPRO=4343; TERRAIN=4444; PLANT=4545
    else
      GENOME=5252; REPRO=5353; TERRAIN=5454; PLANT=5555
    fi

    RUN_ID="autonomous_${MODE}_${SEEDSET}_forensic_3000"
    OUT="$BASE/$RUN_ID"
    mkdir -p "$OUT"

    SIM_PRESET=patch_autonomous_strategy_validation \
    EVOL_FORAGING_SCAFFOLD="$MODE" \
    EVOL_MOVEMENT_MODEL=locomotion_v1 \
    EVOL_PATCH_MEMORY=1 \
    EVOL_PATCH_SENSORS=1 \
    EVOL_OPTION_PERSISTENCE=1 \
    EVOL_GENOME_SEED="$GENOME" \
    EVOL_REPRODUCTION_SEED="$REPRO" \
    SIM_TERRAIN_SEED="$TERRAIN" \
    SIM_PLANT_SEED="$PLANT" \
    SIM_STEPS=3000 \
    SIM_OUTPUT_DIR="$OUT" \
    SIM_RUN_ID="$RUN_ID" \
    SIM_TELEMETRY_PROFILE=forensic \
    SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 \
    EVOL_PATCH_TELEMETRY_INTERVAL_TICKS=60 \
    EVOL_PATCH_TELEMETRY_TOP_N=512 \
    EVOL_LOG_LEVEL=error \
    build/linux-release/bin/sim_app > "$OUT/run.log" 2>&1
    echo $? > "$OUT/exit_code.txt"

    PYTHONPATH=analysis/telemetry python3 -m evolution_telemetry patch-ecology-report \
      --telemetry-dir "$OUT" \
      --run-id "$RUN_ID" \
      --out-json "$OUT/patch_ecology_report.json" \
      --out-md "$OUT/patch_ecology_report.md" || true
  done
done

echo "$BASE"
```

If disk is tight, run only seed A first. If a run fails catastrophically, keep the artifact and continue to the next mode.

## Campaign Part B: Boundary-Camping Diagnostics

On every DB, compute:

- final creature count
- final plant count
- births, deaths, mature offspring
- feeding events total
- last feeding tick
- edge fraction over time
- mean distance to nearest boundary over time
- creature/plant patch overlap
- invalid `best_patch_id` / `current_patch_id` rate
- patch memory update rate over time
- fraction of brain decisions with `final_eat=true`
- fraction with `desired_speed > 0.5`
- fraction with high turn/brake/strafe near boundaries
- movement cost per creature and by boundary/interior
- deaths by cause and position

Use Python; do not rely only on report JSON.

Starter analysis script:

```bash
python3 - <<'PY'
import json, math, sqlite3, pathlib, statistics, collections

BASE = pathlib.Path("REPLACE_WITH_BASE_OUTPUT_DIR")
DBS = sorted(BASE.glob("*/**/telemetry.sqlite"))

WORLD_MAX = 214.5
EDGE = 5.0
INVALID_PATCH = 4294967295

def q(con, sql, args=()):
    return con.execute(sql, args).fetchall()

def pct(n, d):
    return None if d == 0 else n / d

for db in DBS:
    con = sqlite3.connect(db)
    con.row_factory = sqlite3.Row
    run_id = db.parent.name
    print("\\n==", run_id, "==")
    print("integrity", con.execute("pragma integrity_check").fetchone()[0])
    print("final", con.execute(
        "select max(tick) tick, creature_count, plant_count, births_total, deaths_total, mean_energy "
        "from ticks order by tick desc limit 1").fetchone())
    print("events", q(con, "select type,count(*) c from events group by type order by type"))
    print("anomalies", q(con, "select code,severity,count(*) c from anomalies group by code,severity"))

    # Edge fraction by entity snapshot tick.
    print("edge_fraction_by_snapshot_tick")
    for row in q(con, """
        select tick, count(*) n,
               sum(case when x < ? or x > ? or z < ? or z > ? then 1 else 0 end) edge,
               avg(energy) energy
        from entity_snapshots
        where kind='creature' and alive=1
        group by tick
        order by tick
    """, (EDGE, WORLD_MAX-EDGE, EDGE, WORLD_MAX-EDGE)):
        if row["tick"] % 300 == 0:
            print(row["tick"], row["n"], row["edge"], pct(row["edge"], row["n"]), row["energy"])

    # Brain output windows.
    print("brain_windows")
    max_tick = con.execute("select max(tick) from ticks").fetchone()[0] or 0
    for lo in range(0, max_tick + 1, 300):
        hi = lo + 300
        total = eat = valid_best = valid_current = fast = 0
        desired = []
        forage = []
        for (payload,) in con.execute(
            "select payload_json from events where type='brain_output' and tick>=? and tick<?",
            (lo, hi),
        ):
            p = json.loads(payload)
            if "final_eat" not in p:
                continue
            total += 1
            eat += int(bool(p.get("final_eat")))
            valid_best += int(p.get("best_patch_id", INVALID_PATCH) != INVALID_PATCH)
            valid_current += int(p.get("current_patch_id", INVALID_PATCH) != INVALID_PATCH)
            ds = float(p.get("desired_speed", 0.0))
            desired.append(ds)
            fast += int(ds > 0.5)
            forage.append(float(p.get("forage_option", 0.0)))
        if total:
            print(lo, hi, {
                "n": total,
                "eat_frac": eat / total,
                "valid_best_frac": valid_best / total,
                "valid_current_frac": valid_current / total,
                "fast_frac": fast / total,
                "desired_mean": statistics.mean(desired),
                "forage_mean": statistics.mean(forage),
            })

    # Feeding timeline and unique feeders.
    print("feeding_windows")
    for lo in range(0, max_tick + 1, 300):
        hi = lo + 300
        row = con.execute("""
          select count(*) feeds,
                 count(distinct entity_id) feeders,
                 sum(json_extract(payload_json,'$.energy_transferred')) energy
          from events
          where type='feeding_event' and tick>=? and tick<?
        """, (lo, hi)).fetchone()
        print(lo, hi, dict(row))

    # Patch overlap. Adjust column names if schema differs.
    print("patch_overlap_by_snapshot_tick")
    for tick_row in q(con, "select distinct tick from patch_snapshots order by tick"):
        tick = tick_row["tick"]
        if tick % 300 != 0:
            continue
        rows = q(con, "select patch_id, plant_count, creature_density from patch_snapshots where tick=?", (tick,))
        creature_patches = {r["patch_id"] for r in rows if r["creature_density"] > 0}
        plant_patches = {r["patch_id"] for r in rows if r["plant_count"] > 0}
        overlap = creature_patches & plant_patches
        print(tick, {
            "creature_patches": len(creature_patches),
            "plant_patches": len(plant_patches),
            "overlap": len(overlap),
            "creature_patch_overlap_frac": pct(len(overlap), len(creature_patches)),
        })
PY
```

Replace `REPLACE_WITH_BASE_OUTPUT_DIR` with the campaign output path.

## Campaign Part C: Targeted Setting Variants

After Part A, run only the most informative variants. Do not run all if the first matrix already explains the failure.

Use forensic mode, one seed first, `SIM_STEPS=3000`.

### Variant 1: Larger plant patches

Hypothesis: patch separation is caused by too-small plant islands and early depletion.

```bash
SIM_PLANT_PATCH_RADIUS=22
SIM_INITIAL_PLANTS=700
```

### Variant 2: More/finer patches

Hypothesis: patch sensors are too coarse or target patches are too far.

```bash
EVOL_PATCH_CELL_SIZE=4.0
SIM_PLANT_PATCH_COUNT=10
SIM_PLANT_PATCH_RADIUS=12
```

### Variant 3: Memory influence reduced

Hypothesis: memory saturation/gradient influence pushes creatures into bad boundary equilibria.

```bash
EVOL_MEMORY_INFLUENCE_SCALE=0.5
```

Also test:

```bash
EVOL_MEMORY_ENABLED=0
```

### Variant 4: Patch sensors off

Hypothesis: patch sensor/path signal is misleading compared with raw vision.

```bash
EVOL_PATCH_SENSORS=0
```

### Variant 5: No asexual reserve crutch

Hypothesis: mature offspring are mostly reserve-driven asexual reproduction, not autonomous ecology. If there is an env override for asexual fallback, use it. If no override exists, inspect code and report that the scenario cannot currently disable it from env.

Search:

```bash
rg -n "asexual_fallback|set_asexual|EVOL_.*ASEX|SIM_.*ASEX" sim src tests
```

### Variant 6: SoftHint as scaffolded control

Hypothesis: procedural patch guidance rescues navigation and establishes an upper bound.

```bash
EVOL_FORAGING_SCAFFOLD=soft_hint
```

Compare against:

```bash
EVOL_FORAGING_SCAFFOLD=off
EVOL_FORAGING_SCAFFOLD=input_only
EVOL_FORAGING_SCAFFOLD=full_override
```

## Campaign Part D: Individual-Creature Biographies

For each run, select:

- top 5 feeders
- top 5 reproducers / late parents
- 5 boundary campers
- 5 interior survivors
- 5 starvation deaths
- 5 creatures with valid patch memories
- 5 creatures with invalid patch IDs but high hunger

For each entity, reconstruct timeline:

- entity snapshots: position, velocity, energy, age
- brain outputs: final eat, desired speed, impulse, option state, patch ids/scores
- movement/actuation events: speed, force, movement cost, stuck time, water alignment
- feeding events: target plant, patch id, energy transferred, access, distance
- patch memory events: slot updates, expected food/risk, visit count
- reproduction events if any
- death event if any

Deliver a readable “creature biography” table. We need to understand actual behavior, not only aggregate metrics.

## Specific Bugs/Hypotheses To Test

### H1: World-boundary clamp creates sticky edge attractors

Inspect `sim/src/physics_system.cpp`. The physics clamps x/z and reverses velocity with damping. Determine whether locomotion keeps applying into the wall, causing creatures to stay near edges. Use movement traces near boundaries to see if impulses point outward or inward.

Metrics:

- fraction of decisions near edge with impulse pointing further out
- post-clamp velocity sign
- `stuck_time_s`
- mean speed at edge vs interior

### H2: No-scaffold still has hidden guidance

After the recent patch, verify by comparing `off`, `input_only`, `soft_hint`, and `full_override`.

Evidence expected:

- `off` and `input_only` should no longer be byte-identical if input exposure matters.
- `soft_hint`/`full_override` should show nonzero `foraging_scaffold_strength`.
- `off` and `input_only` should have zero `foraging_scaffold_strength`.

SQL:

```sql
select avg(json_extract(payload_json,'$.foraging_scaffold_strength')),
       max(json_extract(payload_json,'$.foraging_scaffold_strength'))
from events
where type='brain_output';
```

### H3: Patch memory does not bootstrap navigation

Check whether creatures who have fed in a patch later travel back to it or leave depleted patches.

Metrics:

- probability of returning to a known patch after `ticks_since_feed > N`
- patch memory expected food vs actual future food
- current patch transitions per creature
- whether `travel_to_memory_option` correlates with movement toward best memory patch

### H4: Patch sensors target biomass but not actual accessible plants

`EcoPatchGrid::best_patch_near` scores patch biomass/growth, not necessarily reachable plant entities. Check whether best patch IDs correspond to plant-rich patches in `plant_patch_summaries`, and whether creatures can physically reach them.

Metrics:

- best patch score vs actual plant count/energy
- best patch distance vs movement direction
- best patch valid fraction over time
- feeding success after valid best patch appears

### H5: Reproduction masks behavioral failure

Mature offspring counts may be reserve-spending, not sustainable behavior.

Metrics:

- parent last feed tick before birth
- parent lifetime feeding count
- parent energy before/after birth
- mature offspring lineage feed histories
- births after last feeding should be classified by parent reserve, not treated as automatic critical.

## Required Deliverable

Write:

```text
documentation/validation/autonomous_strategy_unlimited_agent_findings_2026-05-01.md
```

The report must include:

1. Exact artifact paths.
2. Commands run.
3. Disk usage of generated artifacts.
4. Matrix table across modes/seeds:
   - final tick
   - creatures
   - plants
   - births
   - deaths
   - mature offspring
   - feeding events
   - last feeding tick
   - edge fraction
   - valid best patch fraction
   - patch overlap fraction
   - memory saturation/anomalies
   - `patch_resources` and `patch_impact_resolve` p95/p99
5. Per-entity biographies.
6. Verdict:
   - autonomous strategy validated?
   - input-only strategy validated?
   - no-scaffold strategy validated?
   - boundary camping root cause?
   - report-gate false positives?
7. Ranked next implementation recommendations.

Be blunt. If the simulation is alive but behaviorally dead, say that. If a result is only reserve-driven reproduction, say that. If a setting change improves navigation without fake intelligence, show the evidence.

## Acceptance Bar For A Good Answer

A good report does not say “births happened, therefore success.”

A good report proves or refutes:

- sustained feeding after early depletion
- movement from depleted patches to plant-rich patches
- nontrivial patch-memory use
- reduced boundary clustering
- mature offspring whose parents had real feeding histories
- divergence between scaffold modes after the patch

If no run passes these, state that autonomous patch strategy remains unvalidated and recommend the smallest next implementation change that would make agents controllable by their own sensors.

