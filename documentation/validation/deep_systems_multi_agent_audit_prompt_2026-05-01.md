# Deep Systems Multi-Agent Audit Prompt

You are a lead validation agent working in `/home/karolito/evolution-sim` on branch `work/sim`.

Your job is to go deep into the simulation architecture and find the next real blockers to open-ended autonomous ecology. You may spawn sub-agents. Use them aggressively for subsystem-specific exploration, but verify important claims yourself against code, tests, and telemetry.

Do not make broad code changes unless you find a clear, evidence-backed bug or a tiny instrumentation fix that directly improves the audit. The main deliverable is a rigorous subsystem audit report with concrete bugs, missing selection pressures, telemetry gaps, and next implementation priorities.

## Project Intent

This is not a small demo. It is a deterministic, performance-first, open-ended evolution sandbox. The goal is emergent behavior from real constraints: movement, feeding, reproduction, ecology, morphology, sensing, memory, predation, species dynamics, and selection pressure.

Do not treat nonzero births, nonzero telemetry, or short-term survival as success. A system is healthy only if agents are controlling themselves in ways that affect ecology and reproduction.

Core philosophy:

- Prefer emergent mechanisms over scripted outcomes.
- Preserve determinism.
- Verify behavior with telemetry and matched runs, not just unit tests.
- Keep performance visible.
- Do not hide warnings behind green summaries.
- Preserve dirty working tree changes. Do not revert unrelated files.
- Do not commit unless explicitly asked.

## Current State You Must Start From

Preflight:

```bash
cd /home/karolito/evolution-sim
pwd
git branch --show-current
git status --short
df -h /home/karolito/evolution-sim
```

Expected branch: `work/sim`.

The tree is dirty from an active patch ecology/autonomous strategy sprint. Preserve all dirty changes.

Recent confirmed validation:

- Build passed:
  `cmake --build --preset linux-release --target sim_tests sim_app -j 2`
- Full tests passed:
  `ctest --test-dir build/linux-release --output-on-failure`
- Current full suite count after latest changes: `248/248`.
- Targeted reproduction/scenario/telemetry tests passed: `31/31`.

Important recent code changes already made:

- Movement cost is wired into ecological fitness accounting.
- `patch_autonomous_strategy_validation` and `patch_autonomous_strategy_no_scaffold` exist.
- `foraging_scaffold=off` and `input_only` now diverge correctly; the old bug where both presets were byte-identical was fixed.
- Autonomous validation presets now require `min_successful_feeds_for_reproduction = 5`.
- New env override exists:
  `EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS`.
- `reproduction_funnel` has a new `blocked_feeding` column.

Key current verdict:

The reserve-reproduction exploit is now blocked in the autonomous validation preset, but autonomous strategy is not yet robustly validated. The new gate makes the failure more honest: births now require feeding evidence, and energy-ready non-feeders show up as `blocked_feeding`.

## Must-Read Context

Read these before drawing conclusions:

```text
AGENTS.md
documentation/validation/autonomous_strategy_deep_telemetry_forensic_report_2026-05-01.md
documentation/validation/autonomous_strategy_unlimited_agent_findings_2026-05-01.md
documentation/validation/autonomous_strategy_unlimited_agent_campaign_prompt_2026-05-01.md
documentation/modules/scenario.md
documentation/modules/brain.md
documentation/modules/reproduction.md
documentation/modules/telemetry.md
documentation/modules/species_index.md
documentation/validation/live_simulation_depth_forensics_2026-04-26.md
documentation/validation/water_food_tradeoff_validation_2026-04-26.md
```

Important source files to inspect:

```text
sim/include/evolution/sim/components.h
sim/include/evolution/sim/scenario.h
sim/include/evolution/sim/reproduction_system.h
sim/include/evolution/sim/telemetry_system.h
sim/include/evolution/sim/environment/feeding_system.h
sim/include/evolution/sim/environment/plant_systems.h
sim/include/evolution/sim/environment/patch_ecology.h
sim/include/evolution/sim/environment/water_ecology_system.h
sim/include/evolution/sim/brain_inference_system.h
sim/include/evolution/sim/motor_system.h
sim/src/scenario.cpp
sim/src/scenario_registry.cpp
sim/src/scenario_resolution.cpp
sim/src/reproduction_system.cpp
sim/src/environment/feeding_system.cpp
sim/src/environment/plant_systems.cpp
sim/src/environment/patch_ecology.cpp
sim/src/environment/water_ecology_system.cpp
sim/src/brain_inference_system.cpp
sim/src/motor_system.cpp
sim/src/metabolism_system.cpp
sim/src/evolution_pressure_system.cpp
sim/src/lifecycle_update_system.cpp
sim/src/species_index_system.cpp
sim/src/population_monitor.cpp
sim/src/telemetry/telemetry_system.cpp
```

Relevant tests:

```text
tests/sim/test_density_reproduction.cpp
tests/sim/test_reproduction_determinism.cpp
tests/sim/test_ecological_memory.cpp
tests/sim/test_evolution_pressure.cpp
tests/sim/test_scenarios.cpp
tests/sim/test_scenario_resolution.cpp
tests/sim/test_scenario_bootstrap_feeding.cpp
tests/sim/test_advanced_predation.cpp
tests/sim/test_water_ecology.cpp
tests/sim/ecology/test_patch_ecology.cpp
tests/sim/test_telemetry.cpp
```

## Key Artifacts

Latest post-feed-gate telemetry probe:

```text
output/autonomous_strategy_validation/min_feed_gate_20260501_233219
```

Run DBs:

```text
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_off_A_3000/minfeed_off_A_3000/telemetry.sqlite
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_input_only_A_3000/minfeed_input_only_A_3000/telemetry.sqlite
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_full_override_A_3000/minfeed_full_override_A_3000/telemetry.sqlite
```

Patch reports and logs:

```text
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_off_A_3000/patch_ecology_report.md
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_input_only_A_3000/patch_ecology_report.md
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_full_override_A_3000/patch_ecology_report.md
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_off_A_3000/run.log
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_input_only_A_3000/run.log
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/minfeed_full_override_A_3000/run.log
```

Latest post-feed-gate summary:

| Mode | Final creatures | Plants | Births | Matured | Feeding events | Parent feeds before birth | `blocked_feeding` sum | Anomalies |
|---|---:|---:|---:|---:|---:|---|---:|---|
| `off` | 39 | 631 | 24 | 9 | 13,617 | min 8, avg 242.83, max 917 | 6,798 | `patch_report_memory_saturation` warning |
| `input_only` | 40 | 630 | 24 | 10 | 17,018 | min 8, avg 361.58, max 1063 | 6,847 | none |
| `full_override` | 53 | 352 | 36 | 12 | 90,896 | min 197, avg 1257.03, max 2321 | 6,488 | none |

Interpretation:

- The old reserve-only reproduction exploit appears blocked in this probe.
- Every birth had at least 5 parent feeding events before reproduction.
- `off` and `input_only` still look weak compared to `full_override`.
- Plant depletion is much heavier in `full_override`.
- Boundary camping and patch navigation remain suspicious.

Useful SQL to reproduce the parent-feed evidence:

```sql
with births as (
  select tick as birth_tick,
         cast(json_extract(payload_json,'$.parent_a') as integer) as parent_id,
         entity_id as child_id
  from events where type='entity_spawn'
), parent_feeds as (
  select b.birth_tick,b.parent_id,b.child_id,count(f.id) as feeds_before_birth
  from births b left join events f
    on f.type='feeding_event' and f.entity_id=b.parent_id and f.tick<=b.birth_tick
  group by b.birth_tick,b.parent_id,b.child_id
)
select count(*) as births,
       min(feeds_before_birth) as min_parent_feeds,
       round(avg(feeds_before_birth),2) as avg_parent_feeds,
       max(feeds_before_birth) as max_parent_feeds,
       sum(case when feeds_before_birth<5 then 1 else 0 end) as births_below_gate
from parent_feeds;
```

Useful SQL to inspect reproduction funnel:

```sql
select sum(blocked_feeding) as sum_blocked_feeding,
       max(blocked_feeding) as max_blocked_feeding,
       sum(attempted) as attempts,
       sum(succeeded) as successes
from reproduction_funnel;
```

Useful SQL to inspect event types:

```sql
select type,count(*) as n,min(tick) as first_tick,max(tick) as last_tick
from events
group by type
order by n desc;
```

## Lead-Agent Mission

Run a deep systems audit to answer:

1. What are the next true blockers to autonomous ecological behavior?
2. Which subsystem bugs or mismatches make agents look alive while not actually controlling themselves?
3. Which selection pressures are missing or too weak?
4. Which telemetry signals are misleading or insufficient?
5. Which mechanics should be implemented next, and in what order, if the goal is emergent patch strategy rather than scripted foraging?

You must produce a final Markdown report at:

```text
documentation/validation/deep_systems_multi_agent_audit_report_2026-05-01.md
```

## Required Sub-Agent Plan

Spawn sub-agents for independent subsystem audits. Give each sub-agent exact files, DB paths, and questions. Ask each one to return:

- bugs found
- suspicious code paths
- telemetry evidence
- missing tests
- high-ROI fixes
- suggested validation query or run
- confidence level

Do not let sub-agents all do the same broad search. Give them disjoint focus areas.

### Sub-Agent A: Plants, Patch Ecology, Resource Regrowth

Focus:

```text
sim/src/environment/plant_systems.cpp
sim/src/environment/patch_ecology.cpp
sim/include/evolution/sim/environment/plant_systems.h
sim/include/evolution/sim/environment/patch_ecology.h
tests/sim/ecology/test_patch_ecology.cpp
tests/sim/test_plant_species_mapping.cpp
tests/sim/test_scenario_bootstrap_feeding.cpp
```

Questions:

- Are plant patches spatially reachable and stable enough for autonomous agents?
- Does regrowth create useful gradients, or does it create dead zones plus isolated plant islands?
- Does `full_override` deplete plants because steering is too strong, patch capacity too low, or plant defenses/regrowth too weak?
- Are patch stages, biomass, seed banks, corpse nutrients, and grazing pressure internally consistent?
- Are plant summary tables good enough to diagnose resource availability vs reachability?
- Are there bugs in patch id mapping, boundary patch handling, stage transitions, or plant seeding?

Telemetry to inspect:

```text
patch_snapshots
patch_events
plant_patch_summaries
entity_snapshots
events where type='feeding_event'
```

### Sub-Agent B: Feeding, Metabolism, Energy Accounting

Focus:

```text
sim/src/environment/feeding_system.cpp
sim/src/metabolism_system.cpp
sim/src/evolution_pressure_system.cpp
sim/include/evolution/sim/components.h
tests/sim/test_evolution_pressure.cpp
tests/sim/test_scenario_bootstrap_feeding.cpp
```

Questions:

- Is energy too easy to accumulate during the initial feast?
- Is starvation too slow relative to learning/evolution time?
- Are movement costs, water costs, slope costs, feeding gains, and basal metabolism all visible to selection?
- Are feeding events recorded for all real successful feeds?
- Does `successful_feeds` mean enough to gate reproduction, or should reproduction require recent feeding, net energy gain, or patch-use competence?
- Are there loopholes where creatures gain ecological credit or reproduction eligibility without real foraging?

Telemetry to inspect:

```text
events feeding_event payload_json
entity_snapshots energy/age/position
selection_summary
reproduction_funnel
system_timings for feeding and metabolism
```

### Sub-Agent C: Reproduction, Lineage, Selection Pressure

Focus:

```text
sim/src/reproduction_system.cpp
sim/src/lifecycle_update_system.cpp
sim/src/evolution_pressure_system.cpp
sim/src/species_index_system.cpp
sim/include/evolution/sim/reproduction_system.h
sim/include/evolution/sim/population_monitor.h
tests/sim/test_density_reproduction.cpp
tests/sim/test_reproduction_determinism.cpp
tests/sim/test_population_dynamics_e2e.cpp
```

Questions:

- Is the new feeding-experience reproduction gate sufficient, or should it be recent-feeding/net-return based?
- Does asexual fallback still dominate too much?
- Are offspring investment, inherited starting energy, cooldowns, and lifecycle maturity creating good selection pressure?
- Are mate-finding and sexual reproduction effectively unused?
- Does founder diversity selection fight or mask ecological selection?
- Are `offspring_matured` and lineage telemetry enough to connect parent behavior to offspring survival?

Telemetry to inspect:

```text
events entity_spawn, lineage_link, offspring_matured
reproduction_funnel
entity_snapshots
species_created/species_extinct events
```

### Sub-Agent D: Brain, Sensors, Patch Memory, Decision Signals

Focus:

```text
sim/src/brain_inference_system.cpp
sim/include/evolution/sim/brain_inference_system.h
sim/src/genetics/phenotype_builder.cpp
sim/include/evolution/sim/components.h
tests/sim/test_ecological_memory.cpp
documentation/modules/brain.md
```

Questions:

- Do patch sensors provide actionable local gradients, or mostly invalid/noisy IDs?
- Does `input_only` expose food signals that are unreachable or misleading?
- Are brain inputs normalized consistently?
- Are patch memory and option persistence actually consumed in a way evolution can exploit?
- Are decisions refreshed at a cadence that preserves control quality?
- Is scaffold removal truly clean, or are there still hidden procedural hints?
- What minimal new sensory/actuation contract would make autonomous patch navigation learnable?

Telemetry to inspect:

```text
brain_traces
brain_prediction_samples
brain_option_events
patch_memory_events
entity_snapshots
events feeding_event
```

### Sub-Agent E: Movement, Physics, Boundaries, Spatial Indexes

Focus:

```text
sim/src/motor_system.cpp
sim/src/physics_system.cpp
sim/src/environment/creature_spatial_index.cpp
sim/src/environment/plant_spatial_index.cpp
tests/sim/test_locomotion_system.cpp
tests/sim/test_physics_world_bounds.cpp
tests/sim/test_creature_spatial_index.cpp
tests/sim/test_plant_spatial_index.cpp
```

Questions:

- Why do creatures drift to boundaries and fail to return?
- Does world-bound clamping destroy heading/velocity in a way that causes boundary camping?
- Do edge positions produce invalid patch IDs or broken sensor fields?
- Does LocomotionV1 expose enough turning/reversal control for recovery from edges?
- Are movement costs strong enough to select efficient movement but not so strong that exploration dies?
- Are spatial queries near boundaries correct?

Telemetry to inspect:

```text
entity_snapshots x,z,vx,vz
brain_traces impulse/throttle/turn/eat fields
events actuation_applied
system_timings physics and motor
```

### Sub-Agent F: Predation, Risk, Multi-Trophic Pressure

Focus:

```text
sim/src/environment/feeding_system.cpp
sim/src/brain_inference_system.cpp
tests/sim/test_advanced_predation.cpp
tests/sim/test_scenarios.cpp
```

Questions:

- Is predation active in the autonomous patch validation preset, or effectively absent?
- Are all deaths still starvation?
- Would predation create useful movement/patch pressure, or is it currently too disconnected?
- Do carnivore traits, attack intent, pursuit scaffold, and feeding conversion create real ecology?
- Are danger/corpse patch signals connected to behavior and selection?
- Are predator/prey dynamics measured well enough?

Telemetry to inspect:

```text
events entity_death payload_json
events feeding_event where is_carnivore=true
patch_events danger/corpse impacts
brain_traces attack/pursuit fields
species summaries if available
```

### Sub-Agent G: Telemetry, Reports, Gates, False Positives

Focus:

```text
sim/src/telemetry/telemetry_system.cpp
analysis/telemetry/evolution_telemetry/patch_ecology.py
analysis/telemetry/evolution_telemetry/patch_validation_matrix.py
analysis/telemetry/evolution_telemetry/run_quality_loop.py
tests/sim/test_telemetry.cpp
documentation/modules/telemetry.md
```

Questions:

- Are anomaly gates still too simplistic after the feeding-experience gate?
- What critical/major warnings are valid vs false positives?
- Does telemetry let us distinguish real autonomous foraging from inherited reserves?
- Are event sampling defaults hiding important behavior?
- Does the patch ecology report include enough per-entity biographies?
- Which new tables or payload fields would most improve forensic power?

Telemetry to inspect:

```text
runs
ticks
events
entity_snapshots
brain_traces
brain_option_events
patch_memory_events
reproduction_funnel
system_timings
anomalies
```

### Sub-Agent H: Performance and Determinism

Focus:

```text
sim/src/scheduler.cpp
sim/src/simulation_app.cpp
sim/src/telemetry/telemetry_system.cpp
sim/src/environment/feeding_system.cpp
sim/src/environment/patch_ecology.cpp
sim/src/brain_inference_system.cpp
tests/sim/test_integration_system_ordering.cpp
tests/sim/test_performance_cadence.cpp
tests/sim/test_runtime_contracts.cpp
```

Questions:

- Which systems dominate p95/p99 in the validation runs?
- Are forensic telemetry runs too expensive for routine use?
- Are patch ecology, feeding, brain inference, physics, and telemetry still within target budgets?
- Are deterministic assumptions threatened by any parallelism, unordered iteration, random sampling, or telemetry side effect?
- What cheap performance counters should be added before the next feature?

Telemetry to inspect:

```text
system_timings
system_job_metrics
runtime_metrics
ticks wall_ms
```

## Suggested Fresh Matched Runs

Run only if disk allows. If disk is tight, preserve `summary.json`, `report.md`, `patch_ecology_report.*`, and SQLite query outputs before deleting generated heavy DBs.

### 1. Current 3000-tick scaffold comparison

```bash
BASE=output/autonomous_strategy_validation/deep_systems_audit_$(date +%Y%m%d_%H%M%S)
mkdir -p "$BASE"
for MODE in off input_only soft_hint full_override; do
  RUN_ID="audit_${MODE}_A_3000"
  OUT="$BASE/$RUN_ID"
  mkdir -p "$OUT"
  SIM_PRESET=patch_autonomous_strategy_validation \
  EVOL_FORAGING_SCAFFOLD="$MODE" \
  EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=4343 \
  SIM_TERRAIN_SEED=4444 SIM_PLANT_SEED=4545 \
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
    --telemetry-dir "$OUT" --run-id "$RUN_ID" \
    --out-json "$OUT/patch_ecology_report.json" \
    --out-md "$OUT/patch_ecology_report.md" || true
done
echo "$BASE"
```

### 2. Feeding gate ablation

Compare `EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS=0`, `5`, and maybe `20` under `off` and `input_only`. The goal is to understand whether the gate creates useful selection pressure or merely suppresses births.

### 3. Boundary rescue diagnostics

Run matched short probes that vary only one of:

- world-bound reflection/clamping behavior, if configurable
- `EVOL_FORAGING_SCAFFOLD`
- movement model
- patch sensor on/off
- personal patch memory on/off

Do not treat a run as successful because creatures survive. Inspect whether creatures return from edges to plant patches and whether later-generation creatures feed.

## Required Analysis Queries

Every subsystem report should include actual SQL or code snippets used.

### Population and core events

```sql
select max(tick) as final_tick,
       (select creature_count from ticks order by tick desc limit 1) as final_creatures,
       (select plant_count from ticks order by tick desc limit 1) as final_plants,
       max(births_total) as births_total,
       max(deaths_total) as deaths_total
from ticks;

select type,count(*) as n,min(tick) as first_tick,max(tick) as last_tick
from events
group by type
order by n desc;
```

### Feeding over time

```sql
select (tick/300)*300 as bucket,
       count(*) as feeds,
       count(distinct entity_id) as feeders,
       sum(json_extract(payload_json,'$.energy_transferred')) as energy_transferred
from events
where type='feeding_event'
group by bucket
order by bucket;
```

### Later generation feeding

```sql
with spawns as (
  select entity_id as child_id,
         tick as birth_tick,
         json_extract(payload_json,'$.generation') as generation
  from events where type='entity_spawn'
)
select generation,
       count(*) as born,
       sum(case when exists (
         select 1 from events f
         where f.type='feeding_event'
           and f.entity_id=spawns.child_id
           and f.tick > spawns.birth_tick
       ) then 1 else 0 end) as children_that_fed
from spawns
group by generation
order by generation;
```

### Boundary camping

Adjust world max if the scenario differs. For the current 214.5-ish domain:

```sql
with latest as (
  select max(tick) as tick from entity_snapshots where kind='creature'
), snap as (
  select * from entity_snapshots
  where kind='creature' and alive=1 and tick=(select tick from latest)
)
select count(*) as alive,
       sum(case when x < 5 or x > 210 or z < 5 or z > 210 then 1 else 0 end) as edge_count,
       1.0 * sum(case when x < 5 or x > 210 or z < 5 or z > 210 then 1 else 0 end) / count(*) as edge_fraction,
       avg(energy) as mean_energy
from snap;
```

### Parent feeding before births

```sql
with births as (
  select tick as birth_tick,
         cast(json_extract(payload_json,'$.parent_a') as integer) as parent_id,
         entity_id as child_id
  from events where type='entity_spawn'
), parent_feeds as (
  select b.birth_tick,b.parent_id,b.child_id,count(f.id) as feeds_before_birth
  from births b left join events f
    on f.type='feeding_event' and f.entity_id=b.parent_id and f.tick<=b.birth_tick
  group by b.birth_tick,b.parent_id,b.child_id
)
select count(*) as births,
       min(feeds_before_birth) as min_parent_feeds,
       round(avg(feeds_before_birth),2) as avg_parent_feeds,
       max(feeds_before_birth) as max_parent_feeds,
       sum(case when feeds_before_birth<5 then 1 else 0 end) as births_below_gate
from parent_feeds;
```

### Timings

```sql
select system_name,
       count(*) as n,
       avg(duration_ms) as avg_ms,
       max(duration_ms) as max_ms
from system_timings
group by system_name
order by avg_ms desc;
```

If percentile functions are not available in SQLite, export or use Python for p50/p95/p99.

## What Counts As A Good Finding

A good finding is not "maybe this could be better." It should have at least one of:

- code path evidence
- telemetry evidence
- matched-run contrast
- failed or missing test that should exist
- deterministic reproduction steps
- clear impact on autonomous ecology

Rank findings by:

1. Blocks autonomous control.
2. Creates false ecological success.
3. Breaks or weakens selection pressure.
4. Makes telemetry misleading.
5. Causes performance or determinism risk.
6. Is an implementation cleanup with no immediate behavioral consequence.

## Candidate Hypotheses To Test

Do not assume these are true; test them.

1. Boundary camping is now the biggest blocker after reserve reproduction.
2. `input_only` may expose food signals that are not locally actionable, causing worse patch overlap than `off`.
3. Initial feast energy is still too large and masks weak autonomous control, even with the feed gate.
4. Reproduction should maybe require recent successful feeding or net ecological return, not only lifetime successful feeds.
5. Asexual fallback may still dominate and reduce mate-finding/speciation pressure.
6. Predation is probably too weak or absent in autonomous validation, leaving starvation as the only major death mode.
7. Patch memory may record events without creating reliable navigation targets.
8. `full_override` demonstrates reachable ecology but also shows plant depletion pressure may be too intense.
9. Telemetry still needs per-entity biographies in the standard patch report.
10. Performance may become limiting if forensic telemetry is required for every serious validation.

## Final Report Requirements

Write:

```text
documentation/validation/deep_systems_multi_agent_audit_report_2026-05-01.md
```

The report must include:

- exact branch and git status summary
- exact commands run
- exact artifact paths
- sub-agent assignments and their conclusions
- bugs found, with file/line references
- telemetry evidence, with SQL snippets
- run matrix if fresh runs were performed
- explicit "what is mechanically working"
- explicit "what is not robustly validated"
- ranked next implementation priorities
- tests or validation gates that should be added next
- performance concerns, if any
- honest warnings, especially boundary camping, memory saturation, feeding collapse, or plant depletion

Do not end with vague suggestions. End with the top 3 concrete next actions and why.

## Important Tone And Standard

Be skeptical. This simulation can look alive while behaviorally dead.

The goal is to find the shortest path to real autonomous ecological agency:

1. creatures find and exploit resources without hardcoded foraging,
2. movement costs and risks matter,
3. feeding competence affects reproduction,
4. offspring survival validates parent strategy,
5. species and patch dynamics respond to those strategies,
6. the validation matrix can catch regressions.

If you find that the system is still shallow, say so clearly. If a subsystem is healthy, prove it with telemetry.
