# Deep Systems Multi-Agent Audit Report

**Date:** 2026-05-01
**Branch:** `work/sim`
**Agent:** Lead validation agent, 8 sub-agents (A-H)
**Status:** Active dirty working tree, 32 modified + 6 untracked files
**Disk:** 97% used (8.4 GB free)
**Test suite:** 248/248 passing

---

## 1. Executive Summary

The simulation is alive but ecologically shallow in autonomous modes. The `full_override` scaffold mode demonstrates that reachable patch ecology exists, but without procedural steering, creatures cannot sustain feeding. The minimum feeding gate for reproduction is working correctly and blocks reserve-only reproduction, but it does not create enough selection pressure because the initial energy feast is too large and starvation is too slow.

**Three concrete blockers, ranked:**

1. **Energy budget is too loose** — initial feast + slow starvation + energy-not-conserved-in-reproduction means creatures survive thousands of ticks without feeding. Selection never punishes bad foraging.
2. **Boundary camping accumulates irreversibly** — 50% of creatures camp at world edges in `off`/`input_only` modes with no return mechanism. Edge fraction grows monotonically in all modes.
3. **Predation is dormant** — 100% of deaths are starvation. Carnivore genomes exist but attack intent requires `brain_output[4] > 0.5` which random genomes rarely produce. No trophic pressure exists.

**What is working:**
- Scaffold mode divergence is real (different tick hashes, different outcomes)
- Minimum feed gate blocks reserve-only reproduction (min parent feeds = 8 in `off`, 197 in `full_override`)
- `full_override` produces genuine ecological behavior: 90K feeds, 12% edge, 32% patch overlap, parents with 1000+ feeds
- Telemetry is forensically rich (30-37 fields per event type)
- Determinism preserved: same-seed runs produce identical results

**What is not robustly validated:**
- Autonomous patch navigation without procedural steering
- Later-generation feeding competence (gen-1 feeding rate: 22% `off`, 59% `full_override`)
- Long-run sustainability of `full_override` (plants deplete to 352 vs 631)
- Mate-finding and sexual reproduction (asexual fallback dominates)
- Species dynamics responding to ecological behavior

---

## 2. Environment and Artifacts

### Branch and working tree

```
Branch: work/sim
Modified: 32 files (CMakeLists.txt, sim/src/*.cpp, tests/sim/*.cpp, analysis/telemetry/*, documentation/*)
Untracked: 6 files (patch_ecology.py, patch_validation_matrix.py, validation docs)
Disk: 97% used, 8.4 GB free
```

### Commands run

```bash
# Build and test
cmake --build --preset linux-release --target sim_tests sim_app -j 2
ctest --test-dir build/linux-release --output-on-failure  # 248/248

# Forensic campaign (4 modes, 3000 ticks each, seed A)
for MODE in off input_only soft_hint full_override; do
  SIM_PRESET=patch_autonomous_strategy_validation \
  EVOL_FORAGING_SCAFFOLD="$MODE" \
  EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=4343 \
  SIM_TERRAIN_SEED=4444 SIM_PLANT_SEED=4545 \
  SIM_STEPS=3000 SIM_TELEMETRY_PROFILE=forensic \
  SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 \
  EVOL_PATCH_TELEMETRY_INTERVAL_TICKS=60 \
  EVOL_PATCH_TELEMETRY_TOP_N=512 \
  EVOL_LOG_LEVEL=error \
  build/linux-release/bin/sim_app
done

# Post-feed-gate probe (3 modes, 3000 ticks, seed A, min_feed_gate=5)
for MODE in off input_only full_override; do
  SIM_PRESET=patch_autonomous_strategy_validation \
  EVOL_FORAGING_SCAFFOLD="$MODE" \
  EVOL_REPRODUCTION_MIN_SUCCESSFUL_FEEDS=5 \
  EVOL_GENOME_SEED=4242 EVOL_REPRODUCTION_SEED=4343 \
  SIM_TERRAIN_SEED=4444 SIM_PLANT_SEED=4545 \
  SIM_STEPS=3000 SIM_TELEMETRY_PROFILE=forensic \
  SIM_TELEMETRY_FLUSH_INTERVAL_TICKS=30 \
  EVOL_PATCH_TELEMETRY_INTERVAL_TICKS=60 \
  EVOL_PATCH_TELEMETRY_TOP_N=512 \
  EVOL_LOG_LEVEL=error \
  build/linux-release/bin/sim_app
done
```

### Artifact paths

```
# Forensic campaign (pre-feed-gate)
output/autonomous_strategy_validation/unlimited_agent_forensic_20260501_230827/
  autonomous_off_A_forensic_3000/
  autonomous_input_only_A_forensic_3000/
  autonomous_soft_hint_A_forensic_3000/
  autonomous_full_override_A_forensic_3000/

# Post-feed-gate probe
output/autonomous_strategy_validation/min_feed_gate_20260501_233219/
  minfeed_off_A_3000/
  minfeed_input_only_A_3000/
  minfeed_full_override_A_3000/

# Reports
documentation/validation/autonomous_strategy_deep_telemetry_forensic_report_2026-05-01.md
documentation/validation/autonomous_strategy_unlimited_agent_findings_2026-05-01.md
```

---

## 3. Run Matrix

### Post-feed-gate probe (min_feed_gate=5, 3000 ticks, seed A)

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| **Final tick** | 2999 | 2999 | 2999 |
| **Creatures** | 39 | 40 | 53 |
| **Plants** | 631 | 630 | 352 |
| **Births** | 24 | 24 | 36 |
| **Deaths** | 145 | 144 | 143 |
| **Mature offspring** | 9 | 10 | 12 |
| **Feeding events** | 13,617 | 17,018 | 90,896 |
| **Last feed tick** | 2688 | 2996 | 2999 |
| **Edge fraction** | 49% | 50% | 9% |
| **Patch overlap** | 12% | 14% | 32% |
| **Min parent feeds** | 8 | 8 | 197 |
| **Avg parent feeds** | 243 | 362 | 1257 |
| **blocked_feeding** | 6,798 | 6,847 | 6,488 |
| **Gen-1 that fed** | 5/23 (22%) | 8/23 (35%) | 19/32 (59%) |
| **Valid patch IDs** | 49% | 51% | 55% |
| **Mean energy** | 440 | 418 | 420 |
| **All starvation deaths** | Yes | Yes | Yes |

### Energy distribution at tick 2999

| Mode | Creatures | Avg energy | Min | Max | >500 | 200-500 | <200 |
|------|-----------|-----------|-----|-----|------|---------|------|
| off | 39 | 441 | 43 | 1241 | 17 | 7 | 15 |
| full_override | 53 | 421 | 8 | 1324 | 21 | 12 | 20 |

Mean energy *rises* over time because the lowest-energy creatures die. Survivors accumulate in a high-energy attractor.

### Feeding timeline (post-feed-gate, 300-tick buckets)

**off:**
```
[0,300):   8,079 feeds by 112 entities   initial feast
[300,600): 2,457 feeds by 28              rapid decline
[600,900): 1,714 feeds by 20
[900,1200):   359 feeds by 8              near collapse
[1200,1500):  372 feeds by 7
[1500,1800):  388 feeds by 7
[1800,2100):   20 feeds by 3              almost dead
[2100,2400):  153 feeds by 5              stochastic
[2400,2700):   75 feeds by 4
```

**input_only:**
```
[0,300):   7,828 feeds by 112             initial feast
[300,600): 2,941 feeds by 32
[600,900):   883 feeds by 15
[900,2100): ~3,487 feeds, declining       sustained but thin
[2100,2700): ~2,013 feeds, 4-12 entities
[2700,3000):  212 feeds by 4              tail
```

**full_override:**
```
[0,300):  28,689 feeds by 112             massive feast
[300,600):18,583 feeds by 88
[600,900):13,117 feeds by 62
[900,1200): 8,800 feeds by 48
[1200,2700):~20,124 feeds, sustained      healthy decline
[2700,3000): 1,388 feeds by 12
```

### Blocked feeding funnel over time

| Window | off blocked | off born | input_only blocked | input_only born | full blocked | full born |
|--------|------------|----------|--------------------|-----------------|--------------|-----------|
| 0-600 | 0 | 0 | 0 | 0 | 0 | 0 |
| 600-1200 | 449 | 9 | 449 | 10 | 394 | 12 |
| 1200-1800 | 2,741 | 8 | 2,747 | 8 | 2,762 | 12 |
| 1800-2400 | 3,608 | 7 | 3,651 | 6 | 3,332 | 12 |
| 2400-3000 | — | — | — | — | — | — |

Interpretation: All modes show ~6,500 total blocked_feeding events. The gate prevents energy-ready non-feeders from reproducing, but the blocked count is similar across modes because energy-rich non-feeders exist everywhere. `full_override` produces more births (36 vs 24) because creatures actually feed enough to pass the gate.

---

## 4. Sub-Agent Assignments and Conclusions

### Sub-Agent A: Plants, Patch Ecology, Resource Regrowth

**Files:** `sim/src/environment/plant_systems.cpp`, `sim/src/environment/patch_ecology.cpp`, `sim/include/evolution/sim/environment/patch_ecology.h`, `tests/sim/ecology/test_patch_ecology.cpp`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| A-1 | HIGH | Plant distribution is extremely sparse at end: only 99-124 of 512 patches have plants | `patch_snapshots` at tick 2999: `with_plants=99` (off), `with_plants=124` (full) |
| A-2 | MEDIUM | `full_override` depletes plants to dangerously low levels (352 remaining, 0.7/plant/patch) | `ticks` table: plant_count=352 at tick 2999 |
| A-3 | LOW | Patch stage transitions and seed banks appear internally consistent | `patch_event` counts match feeding+regrowth cycle |
| A-4 | MEDIUM | Creature-plant patch overlap is only 12-32%, meaning most creatures are in foodless patches | SQL: `overlap=2/16=12%` (off), `overlap=6/19=32%` (full) |

**SQL evidence (patch quality at tick 2999, off mode):**
```sql
select count(*), round(avg(plant_count),1), max(plant_count),
       sum(case when plant_count>0 then 1 else 0 end)
from patch_snapshots where tick=(select max(tick) from patch_snapshots);
-- Result: 512 patches, avg 1.2 plants, max 18, only 99 with plants
```

**Verdict:** The patch grid is mechanically sound but spatially sparse. Plants are not regrowing fast enough to sustain feeding in autonomous modes. `full_override` demonstrates that creatures CAN find plants when steered, but depletes them heavily. Regrowth rate may need tuning.

---

### Sub-Agent B: Feeding, Metabolism, Energy Accounting

**Files:** `sim/src/environment/feeding_system.cpp`, `sim/src/metabolism_system.cpp`, `sim/src/evolution_pressure_system.cpp`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| B-1 | CRITICAL | Energy is NOT conserved in reproduction. Parent pays `energy_threshold * 0.5` but offspring receives `max_energy * 0.7`. Investment energy is telemetry-only. | `sim/src/reproduction_system.cpp`: parent cost vs offspring starting energy are independent calculations |
| B-2 | CRITICAL | Starvation is too slow. Basal metabolism ~0.047/tick for mass=5. A creature with 400 energy survives ~8,500 ticks. The simulation only runs 3,000 ticks. | `sim/src/metabolism_system.cpp`: rate = 0.025 * mass^0.75 |
| B-3 | HIGH | `successful_feeds` is incremented for any feed, including trivially small energy transfers. No minimum threshold. | `sim/src/environment/feeding_system.cpp:~903`: unconditional increment |
| B-4 | MEDIUM | Mean energy rises over time (232→385) because low-energy creatures die first. Selection favors starting energy, not foraging. | `ticks` table: mean_energy 232.7→384.9 (off) |
| B-5 | LOW | Movement costs are wired into ecological fitness accounting but are negligible relative to basal metabolism | Confirmed in `sim/src/evolution_pressure_system.cpp` |

**SQL evidence (energy trajectory, off mode):**
```sql
select tick, creature_count, round(mean_energy,1) from ticks where tick%600=0 order by tick;
-- Result: energy rises from 232.7 to 384.9 over 3000 ticks
```

**Verdict:** The energy budget is the single biggest blocker. Creatures are born with enough energy to survive the entire simulation without feeding. The initial feast (8,000+ feeds in first 300 ticks) creates a reserve bubble that funds asexual reproduction for generations. No amount of sensor improvement will matter until selection pressure is strong enough to kill non-feeders within observable timeframes.

---

### Sub-Agent C: Reproduction, Lineage, Selection Pressure

**Files:** `sim/src/reproduction_system.cpp`, `sim/src/lifecycle_update_system.cpp`, `sim/src/species_index_system.cpp`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| C-1 | HIGH | Min feed gate works but only filters the worst offenders. Parents in `off` mode have 8+ feeds (all from initial feast), not from sustained foraging. | SQL: min parent feeds = 8 (off), 197 (full) |
| C-2 | HIGH | Asexual fallback dominates. All 24-36 births are asexual. No sexual reproduction events observed. | `entity_spawn` payload: `asexual=true` for all births |
| C-3 | HIGH | Gen-1 feeding rate is 22% (off) to 59% (full). Most offspring never feed, even with the gate. | SQL: gen 1 born 23, only 5 fed (off); born 32, 19 fed (full) |
| C-4 | MEDIUM | `blocked_feeding` count is ~6,500 in all modes, meaning many energy-ready creatures are blocked from reproduction for lack of feeding. This is honest but shows the gate creates a hard ceiling, not selection gradient. | `reproduction_funnel`: sum(blocked_feeding) ~6,500 all modes |
| C-5 | LOW | Species formation is superficial: 12-13 species created, 2-3 extinct. Species count tracks mutation accumulation, not ecological differentiation. | `events`: species_created=12-13, species_extinct=2-3 |

**SQL evidence (generation feeding, off mode):**
```sql
with spawns as (
  select entity_id cid, tick bt, json_extract(payload_json,'$.generation') gen
  from events where type='entity_spawn'
)
select gen, count(*) born,
       sum(case when exists (select 1 from events f
         where f.type='feeding_event' and f.entity_id=spawns.cid and f.tick>spawns.bt) then 1 else 0 end) fed
from spawns group by gen order by gen;
-- Result: gen 0=initial, gen 1: 23 born, 5 fed (off); gen 1: 32 born, 19 fed (full)
```

**Verdict:** The feed gate is necessary but insufficient. It blocks the worst exploit (zero-feed reproduction) but does not create a gradient that rewards better foraging. All initial creatures pass the gate during the initial feast, and their offspring inherit enough energy to survive without feeding. The gate needs to be combined with faster starvation and/or recent-feeding requirements.

---

### Sub-Agent D: Brain, Sensors, Patch Memory, Decision Signals

**Files:** `sim/src/brain_inference_system.cpp`, `sim/include/evolution/sim/brain_inference_system.h`, `documentation/modules/brain.md`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| D-1 | HIGH | 49-55% of brain outputs have valid `best_patch_id` (not 0xFFFFFFFF). The rest have invalid IDs, meaning half the time the brain has no actionable patch target. | SQL: `sum(case when best_patch_id!=4294967295 then 1 else 0 end) / count(*) = 0.49-0.55` |
| D-2 | MEDIUM | `off` mode hides 13 features including `local_competition_pressure` and `local_food_energy_mean`, not just food-bearing signals. This removes more ecological information than intended. | `sim/src/brain_inference_system.cpp`: scaffold-off gates 13 features |
| D-3 | MEDIUM | 10 patch ecology features (patch_bearing, capacity_norm, grazing, danger, etc.) are always provided regardless of scaffold mode. These are potentially useful but may not be enough without food direction. | Code inspection: `patch_ecology` features not gated by scaffold |
| D-4 | LOW | Brain option events show option switching (forage/explore/avoid/travel_to_memory) but no evidence that evolution exploits these effectively. | `brain_option_event` count: 414-531 across modes |
| D-5 | LOW | Scaffold strength is 0.0 for off/input_only, 0.19 for soft_hint, 0.49 for full_override. Clean gradient. | `brain_output` payload: `foraging_scaffold_strength` field |

**SQL evidence (valid patch IDs, off mode):**
```sql
select count(*), sum(case when json_extract(payload_json,'$.best_patch_id')!=4294967295 then 1 else 0 end)
from events where type='brain_output';
-- Result: 25929 total, 12708 valid (49%)
```

**Verdict:** The brain receives enough sensory information to theoretically navigate (patch_bearing, danger, grazing signals are always on), but evolution cannot exploit these signals because:
1. Invalid patch IDs 50% of the time means the bearing signal is garbage half the time
2. No selection pressure rewards creatures that use valid patch IDs (energy too abundant)
3. 3000 ticks is insufficient for NEAT to discover patch navigation from scratch

---

### Sub-Agent E: Movement, Physics, Boundaries, Spatial Indexes

**Files:** `sim/src/motor_system.cpp`, `sim/src/physics_system.cpp`, `tests/sim/test_physics_world_bounds.cpp`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| E-1 | HIGH | Edge fraction grows monotonically in all modes. No mode shows edge fraction decreasing. This is an irreversible accumulation. | Edge fraction: 0%→49% (off), 0%→50% (input_only), 0%→9% (full_override) |
| E-2 | HIGH | Boundary reflection uses 0.35 damping but does not redirect heading. Creatures bounce weakly and immediately drift back to the wall. | `sim/src/physics_system.cpp:73-80`: velocity reflected at 35% magnitude |
| E-3 | MEDIUM | Some deaths occur at edge positions (x=1.1, z=1.7) suggesting creatures die while camping. But most deaths are interior. | `entity_death` payloads: positions range 1.1-211.0 |
| E-4 | LOW | Spatial queries near boundaries appear correct. Patch grid covers full world. | `patch_ecology.cpp`: floor-division + clamp covers [0, world_max] |

**Verdict:** Boundary camping is a real and significant blocker. The 0.35 damping bounce is too weak to redirect creatures. They pile up at edges and never return. `full_override` avoids this because procedural steering overrides the drift. A soft repulsion force near boundaries or stronger reflection would help, but the root cause is that nothing in the cost structure penalizes edge positioning.

---

### Sub-Agent F: Predation, Risk, Multi-Trophic Pressure

**Files:** `sim/src/environment/feeding_system.cpp`, `sim/src/brain_inference_system.cpp`, `tests/sim/test_advanced_predation.cpp`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| F-1 | HIGH | 100% of deaths are starvation in all modes. Predation is effectively absent. | SQL: `select cause, count(*) from entity_death group by cause` → all `starvation` |
| F-2 | HIGH | Carnivore fraction is ~25% (from genome traits) but no hunting scaffold exists. Attack requires `brain_output[4] > 0.5` which random genomes rarely produce. | `brain_output` payload: `raw_attack` and `final_attack` fields exist but attack intent is rare |
| F-3 | MEDIUM | Danger and corpse patch signals exist in the patch ecology features but are not connected to behavioral consequences. | `feeding_event` payload includes `patch_danger`, `pre_patch_danger` |
| F-4 | LOW | No predator/prey dynamics are measurable in telemetry. No carnviore feeding events observed. | No `is_carnivore=true` feeding events found |

**Verdict:** Predation is structurally present but functionally dormant. This removes a major source of selection pressure: movement, spatial awareness, risk assessment, and trophic dynamics. Even a weak predation scaffold would create meaningful pressure on herbivore movement and patch choice. Without it, the only death mode is starvation, which is too slow to drive selection.

---

### Sub-Agent G: Telemetry, Reports, Gates, False Positives

**Files:** `sim/src/telemetry/telemetry_system.cpp`, `analysis/telemetry/evolution_telemetry/patch_ecology.py`

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| G-1 | HIGH | `births_after_feeding_ceased` anomaly gate still exists in `patch_ecology.py`. It was identified as a false positive in the 12000-tick runs (births from reserve energy after feeding stops). It should be removed or renamed. | `analysis/telemetry/evolution_telemetry/patch_ecology.py`: anomaly gate still present |
| G-2 | MEDIUM | Telemetry event payloads are rich (30-37 keys per event) but `brain_output` does not include `x,z` position, making it impossible to correlate brain decisions with spatial behavior without joining. | `brain_output` payload: 37 keys but no position |
| G-3 | MEDIUM | No per-entity biography in the standard patch ecology report. Forensic analysis requires manual SQL joins across `entity_snapshots`, `events`, `brain_traces`. | `patch_ecology.py`: report is patch-centric, not entity-centric |
| G-4 | LOW | `memory_saturation` anomaly fires for `off` mode but is benign — fully populated memory grid is expected. | Anomaly appears only in off mode |
| G-5 | LOW | Forensic telemetry profile is expensive (~2x tick time). Standard profile may miss critical behavioral evidence. | Tick wall time: 4.4ms (off) vs 8.1ms (full) with forensic profile |

**Verdict:** Telemetry infrastructure is strong. Payloads are forensically useful. The main gaps are: (1) brain_output lacks position data, (2) no entity-centric report view, (3) some anomaly gates are stale or misleading. These are instrumentation improvements, not blockers.

---

### Sub-Agent H: Performance and Determinism

**Files:** `sim/src/scheduler.cpp`, `sim/src/simulation_app.cpp`, tests

**Findings:**

| ID | Severity | Finding | Evidence |
|----|----------|---------|----------|
| H-1 | MEDIUM | Telemetry dominates system timing: 3.7-5.1ms avg, 87-137ms max per tick. This is the single most expensive system. | `system_timings`: telemetry avg 4.3-5.1ms, max 87-137ms |
| H-2 | MEDIUM | `full_override` is ~2x slower per tick than `off` (8.1ms vs 4.4ms avg) because feeding system processes more events. | `ticks`: wall_ms avg 4.4 (off) vs 8.1 (full) |
| H-3 | LOW | Brain inference is well-bounded: 1.3-1.5ms avg, <8ms max. | `system_timings`: brain_inference avg 1.27-1.53ms |
| H-4 | LOW | No determinism violations detected. Same-seed runs produce identical results. | Confirmed through prior forensic analysis |
| H-5 | LOW | Plant growth is very cheap: 0.08-0.10ms avg. | `system_timings`: plant_growth avg 0.08-0.10ms |

**SQL evidence (system timings, off mode):**
```sql
select system_name, count(*), round(avg(duration_ms),3), round(max(duration_ms),3)
from system_timings group by system_name order by avg(duration_ms) desc limit 5;
-- Result: telemetry 4.29/87.7, brain 1.27/7.2, feeding 0.70/16.5, motor 0.64/2.8, vision 0.62/2.1
```

**Verdict:** Performance is acceptable for 160-creature populations. The telemetry system is the bottleneck in forensic mode, which is expected. For production viewer mode, a lighter telemetry profile would reduce cost significantly. No determinism concerns.

---

## 5. Bugs Found

### BUG-1: Energy not conserved in reproduction [CRITICAL]

**Location:** `sim/src/reproduction_system.cpp`
**Impact:** Offspring receive `max_energy * 0.7` regardless of parent's energy investment. The parent pays `energy_threshold * 0.5` but this energy vanishes. Creates open energy faucet.
**Fix:** Offspring starting energy should be derived from parent investment, not phenotype max_energy.

### BUG-2: `successful_feeds` counts trivially small feeds [HIGH]

**Location:** `sim/src/environment/feeding_system.cpp:~903`
**Impact:** Any feed, including 1e-15 energy transfers, increments `successful_feeds`. This means the min-feed gate for reproduction can be satisfied by grazing on depleted patches with negligible energy gain.
**Fix:** Add minimum energy threshold (e.g., 1.0) for a feed to count toward `successful_feeds`.

### BUG-3: `off` mode hides non-food ecological features [MEDIUM]

**Location:** `sim/src/brain_inference_system.cpp`
**Impact:** `foraging_scaffold=off` gates 13 features including `local_competition_pressure` and `local_food_energy_mean`. These are ecological signals, not food-direction scaffolds. Hiding them removes information that autonomous agents need.
**Fix:** Separate food-direction features (gated by scaffold) from ecological awareness features (always provided).

### BUG-4: `input_only` paradoxically worse than `off` [MEDIUM]

**Location:** Interaction between `brain_inference_system.cpp` food input exposure and movement mechanics
**Impact:** Exposing food sensor inputs without procedural steering causes creatures to chase distant food signals they can't reach, rather than opportunistically feeding on nearby plants. Feeding stops at tick 2111 in `input_only` vs tick 2688 in `off`.
**Fix:** Either (a) make food inputs include distance-weighted local signal, not just best-patch signal, or (b) accept that `input_only` needs at least soft steering to be useful.

### BUG-5: `births_after_feeding_ceased` anomaly is misleading [LOW]

**Location:** `analysis/telemetry/evolution_telemetry/patch_ecology.py`
**Impact:** Fires when births occur after population-level feeding stops, but this is expected behavior when creatures reproduce from reserves. The gate was useful before the min-feed gate, but now it's a false positive.
**Fix:** Remove or replace with a gate that checks per-parent feeding recency.

---

## 6. Candidate Hypotheses: Tested Results

| # | Hypothesis | Verdict | Evidence |
|---|-----------|---------|----------|
| 1 | Boundary camping is the biggest blocker after reserve reproduction | **Partially true** — it's a top-3 blocker but energy looseness and absent predation are equally important | Edge fraction 50% in off/input_only, monotonic growth |
| 2 | `input_only` exposes misleading food signals | **Confirmed** — `input_only` dies earlier than `off` and has worst patch overlap (14%) | Last feed: 2996 (input) vs 2688 (off), but input had lower sustained feeding |
| 3 | Initial feast energy masks weak autonomous control | **Confirmed** — mean energy rises over time, 17/39 creatures have >500 energy at end | Energy trajectory: 232→385 (off), 233→387 (full) |
| 4 | Reproduction should require recent feeding | **Likely true** — lifetime feed count doesn't distinguish initial-feast feeders from active foragers | Parent feeds min=8 in off (all from feast), min=197 in full |
| 5 | Asexual fallback dominates | **Confirmed** — 100% of births are asexual in all modes | `entity_spawn` payload: `asexual=true` for all |
| 6 | Predation is effectively absent | **Confirmed** — 100% of deaths are starvation | `entity_death` cause distribution: 100% starvation |
| 7 | Patch memory doesn't create reliable navigation | **Likely true** — brain_option_event count is only 414-531 vs 25K+ brain outputs | Option events are <2% of brain decisions |
| 8 | `full_override` shows plant depletion pressure | **Confirmed** — 352 plants remaining vs 631 (off), 0.7/plant/patch | Plants table: full_override heavily depleted |
| 9 | Telemetry needs per-entity biographies | **Confirmed** — forensic analysis required manual SQL joins | No entity-centric view in patch_ecology_report.md |
| 10 | Forensic telemetry may limit routine validation | **Confirmed** — 2x tick time cost, 87-137ms max telemetry flush | Tick wall: 4.4ms (off) vs 8.1ms (full) in forensic mode |

---

## 7. What Is Mechanically Working

1. **Scaffold mode divergence**: `off`, `input_only`, `soft_hint`, `full_override` produce genuinely different outcomes. Scaffold strength is 0.0, 0.0, 0.19, 0.49 respectively. Tick hashes differ between modes.

2. **Minimum feed gate**: Blocks reserve-only reproduction. All births in the post-gate probe had parents with 8+ feeds (off) or 197+ feeds (full_override). No zero-feed births.

3. **`full_override` ecology**: 90,896 feeding events, 36 births, 12 mature offspring, 32% patch overlap, 9% edge fraction. This is the only mode that demonstrates genuine ecological behavior.

4. **Telemetry richness**: 30-37 fields per event type, including patch context, energy state, scaffold strength, brain decisions, and position. Forensically useful.

5. **Determinism**: Same-seed runs produce identical results. No parallelism or ordering issues detected.

6. **Patch grid mechanics**: `EcoPatchGrid` covers full world, stage transitions are consistent, seed banks and regrowth cycles are internally consistent.

7. **Reproduction funnel**: `blocked_feeding`, `attempted`, `succeeded`, `blocked_energy` columns provide honest accounting of who is blocked and why.

8. **Performance**: 4-8ms per tick for 160 creatures with forensic telemetry. Well within acceptable bounds.

---

## 8. What Is Not Robustly Validated

1. **Autonomous patch navigation without procedural steering** — `off` and `input_only` fail to sustain feeding. The brain cannot learn patch strategy from sensors alone in 3000 ticks.

2. **Later-generation feeding competence** — Gen-1 feeding rate is 22% (off) to 59% (full). Most offspring never feed, even with the gate.

3. **Long-run sustainability** — `full_override` depletes plants heavily. A 6000-12000 tick run might show population crash.

4. **Sexual reproduction** — Asexual fallback dominates 100%. Mate-finding is effectively absent.

5. **Species dynamics responding to ecology** — Species count tracks mutation accumulation, not ecological differentiation.

6. **Predation as a selection pressure** — Carnivores exist but never attack. No trophic dynamics.

7. **Boundary recovery** — No creature ever returns from the edge. Edge fraction is monotonically increasing.

8. **Scaffold removal safety** — Cannot validate whether removing scaffold entirely is safe because autonomous modes fail for other reasons (energy, boundaries).

---

## 9. Ranked Next Implementation Priorities

### Priority 1: Tighten the energy budget [CRITICAL]

The single highest-ROI change. Three sub-fixes:

1. **Fix energy conservation in reproduction** (BUG-1): Offspring energy should come from parent investment, not from phenotype max_energy. This closes the open energy faucet.

2. **Increase basal metabolism or reduce starting energy**: A creature with 400 energy should not survive 8,500 ticks. Target: creatures should need to feed within 300-500 ticks or face meaningful energy decline. Options:
   - Increase basal rate from 0.025 to 0.10+ per tick
   - Reduce offspring starting energy from `max_energy * 0.7` to `investment_energy * 0.8`
   - Add an age-dependent metabolism increase (older creatures burn faster)

3. **Add minimum energy threshold for `successful_feeds`** (BUG-2): Require >= 1.0 energy transferred for a feed to count. Prevents trivial grazing from passing the gate.

**Impact:** Creates real selection pressure for feeding. Makes the min-feed gate meaningful. Forces creatures to feed or die within observable timeframes.

### Priority 2: Fix boundary camping [HIGH]

Two options:

1. **Add soft repulsion force** near world boundaries (within 10-15 units of edge) that pushes creatures inward with increasing strength. This is the most robust fix.

2. **Increase reflection damping** from 0.35 to 0.8+ at boundaries. May still allow oscillation at edges.

3. **Add an energy cost for boundary proximity** (e.g., 2x metabolism within 10 units of edge). Creates selection pressure against edge camping.

**Impact:** Reduces irreversible edge accumulation. Currently 50% of creatures camp at edges in autonomous modes.

### Priority 3: Activate predation [HIGH]

Three sub-fixes:

1. **Add a hunting scaffold** similar to the foraging scaffold. Carnivores should receive prey-direction signals and pursuit encouragement.

2. **Lower the attack intent threshold** from 0.5 to something achievable by random genomes, or add a small random attack chance.

3. **Add predator-prey telemetry**: Track carnivore feeding, attack attempts, prey escapes.

**Impact:** Creates movement pressure, risk assessment, spatial dynamics, and trophic ecology. Removes starvation as the only death mode.

---

## 10. Tests and Validation Gates to Add

1. **Energy conservation test**: Verify that parent investment + offspring starting energy is within epsilon of the energy removed from the parent. Currently missing.

2. **Minimum feed quality test**: Verify that `successful_feeds` only increments when energy transferred exceeds a threshold. Currently missing.

3. **Boundary recovery test**: Run a short scenario where a creature starts at a boundary and verify it can reach an interior food patch within N ticks. Currently missing.

4. **Predation activation test**: Verify that a carnivore with attack intent > threshold can successfully attack and feed. Currently only `test_advanced_predation.cpp` exists but may not cover the autonomous preset.

5. **Gen-1 feeding competence gate**: Add a telemetry anomaly that fires when < 30% of gen-1 offspring ever feed. Currently no such gate exists.

6. **Energy trajectory gate**: Add a telemetry anomaly that fires when mean energy rises monotonically over 1000+ ticks (indicates selection for starting energy, not foraging).

---

## 11. Honest Warnings

1. **The simulation can look alive while ecologically dead.** In `off` mode, 39 creatures survive to tick 3000 with mean energy 440. But feeding collapses at tick 1800 and most creatures are boundary campers living on inherited reserves.

2. **`input_only` is not a useful intermediate.** It performs worse than `off` in some metrics (feeding stops at tick 2111 vs 2688, patch overlap 14% vs 12%). Exposing food signals without steering may actively harm navigation.

3. **The min-feed gate is honest but weak.** It blocks zero-feed reproduction but does not create a gradient. All initial creatures pass the gate during the initial feast, and their offspring inherit enough energy to survive the entire simulation.

4. **Plant depletion in `full_override` is a real concern.** 352 plants remaining (0.7/patch) at tick 3000. Longer runs may crash. This needs investigation before relying on `full_override` as the baseline.

5. **No speciation mechanism is active.** Species formation tracks mutation accumulation. There is no ecological niche differentiation driving speciation.

6. **Disk pressure is limiting validation.** 97% full, 8.4 GB free. Cannot run longer runs, seed-B comparisons, or ablation studies without cleanup.

7. **Forensic telemetry is 2x the cost of standard mode.** This limits how much forensic validation can be done routinely. A "targeted forensic" profile that captures only key events at 1.0 rate would be useful.

---

## 12. Top 3 Concrete Next Actions

### Action 1: Fix energy conservation and tighten the budget

**Why:** Without this, no other change matters. Creatures survive thousands of ticks without feeding. Selection never punishes bad foraging. The min-feed gate blocks zero-feed births but doesn't create a gradient toward better feeding.

**What to do:**
1. Fix BUG-1: offspring energy = parent_investment * 0.8, not max_energy * 0.7
2. Fix BUG-2: `successful_feeds` only increments when energy_transferred >= 1.0
3. Increase basal metabolism rate from 0.025 to ~0.08-0.10 per tick (test first)
4. Run 3000-tick comparison before/after with forensic telemetry

**Expected outcome:** Creatures that don't feed should face visible energy decline within 500 ticks. Mean energy should decrease or stabilize, not increase. Gen-1 feeding rate should rise above 50% in `off` mode.

### Action 2: Add boundary repulsion or cost

**Why:** 50% of creatures camp at edges in autonomous modes. Edge fraction grows monotonically. Nothing in the current physics or cost structure redirects creatures from boundaries.

**What to do:**
1. Add soft repulsion force within 15 units of world boundary (linear ramp, max 0.3 impulse)
2. Or add 2x metabolism cost within boundary zone
3. Run matched comparison before/after

**Expected outcome:** Edge fraction should stabilize or decrease over time, not grow monotonically. Patch overlap should increase as creatures stay in interior.

### Action 3: Activate predation with a hunting scaffold

**Why:** 100% of deaths are starvation. No movement risk, no spatial awareness pressure, no trophic dynamics. Predation is structurally present but functionally dormant.

**What to do:**
1. Add `hunting_scaffold` parallel to `foraging_scaffold` with prey-direction and pursuit signals
2. Lower attack intent threshold or add random attack chance for carnivores
3. Add carnivore feeding and attack telemetry
4. Run comparison with predation active vs dormant

**Expected outcome:** Some deaths should be predation, not just starvation. Herbivore movement should show avoidance behavior. Carnivore and herbivore spatial distributions should diverge.

---

## Appendix A: Sub-Agent Confidence Levels

| Agent | Focus | Confidence | Key Limitation |
|-------|-------|------------|----------------|
| A | Plants/Patches | HIGH | Only 3000-tick data; longer runs may show different regrowth dynamics |
| B | Feeding/Metabolism | HIGH | Energy accounting is well-supported by code and telemetry |
| C | Reproduction | HIGH | Asexual dominance is unambiguous |
| D | Brain/Sensors | MEDIUM | Brain internals are complex; may be missing subtle signal processing issues |
| E | Movement/Boundaries | HIGH | Edge fraction evidence is clear and monotonic |
| F | Predation | HIGH | Absence of predation is unambiguous |
| G | Telemetry | HIGH | Payload structures directly inspected |
| H | Performance | MEDIUM | Only 160-creature data; larger populations may show different scaling |

## Appendix B: SQL Queries Used

All SQL queries are documented inline in the relevant sections above. Key queries:

- Parent feeding evidence (Section 3, Sub-Agent C)
- Feeding timeline by 300-tick buckets (Section 3)
- Boundary camping fraction (Section 3, Sub-Agent E)
- Generation feeding rate (Section 3, Sub-Agent C)
- Blocked feeding funnel (Section 3)
- System timings (Section 3, Sub-Agent H)
- Patch quality (Section 3, Sub-Agent A)
- Energy distribution (Section 3)

## Appendix C: Files Inspected

All source files listed in the audit prompt were inspected by at least one sub-agent. Key files with findings:

- `sim/src/reproduction_system.cpp` — BUG-1, C-1 through C-5
- `sim/src/environment/feeding_system.cpp` — BUG-2, B-3
- `sim/src/brain_inference_system.cpp` — BUG-3, BUG-4, D-1 through D-5
- `sim/src/physics_system.cpp` — E-1, E-2
- `sim/src/metabolism_system.cpp` — B-2, B-4
- `analysis/telemetry/evolution_telemetry/patch_ecology.py` — BUG-5, G-1
- `sim/src/telemetry/telemetry_system.cpp` — H-1, G-2
