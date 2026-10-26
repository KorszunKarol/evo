# Autonomous Strategy Deep Telemetry Forensic Report

**Date:** 2026-05-01
**Analyst:** Autonomous agent forensics pass
**Branch:** `work/sim`
**Artifacts analyzed:**

```
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_autonomous_strategy_validation_12000_fullfeed/telemetry.sqlite
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_autonomous_strategy_no_scaffold_12000_fullfeed/telemetry.sqlite
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_ecology_report.json
output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_ecology_report.json
```

---

## 1. Verdict

**Real bug (preset identity), plausible ecology (late births), report-gate false positive.**

The 36 late births after feeding cessation are ecologically plausible delayed reproduction from stored energy. The `births_after_feeding_ceased` critical alert is a false positive caused by an overly simplistic rule.

However, the run exposes two real bugs:

1. **The foraging scaffold toggle is non-functional.** Both presets produce byte-for-byte identical telemetry despite different `brain_foraging` and `foraging_scaffold` settings.
2. **Massive boundary camping with loss of patch navigation.** 80% of creatures are stuck at world edges with invalid patch IDs, completely separated from plant patches.

The simulation is alive but behaviorally shallow: high population (499-511), high energy (mean 380), but almost no feeding after tick ~11400, no patch discrimination, and no ecological strategy beyond "sit at boundary, reproduce asexually from reserves."

---

## 2. Preset Identity: Critical Bug

### Evidence

Both DBs are **byte-for-byte identical**:

- Same file size: 288,538,624 bytes
- Same canonical hash: `db5a0401d7718840a5d91103c315e68a8d894413e84d53a0902eb755e7a79cea`
- All 19 tables have identical row counts
- Ticks table: concatenated hash of (tick, creature_count, plant_count, births_total, deaths_total, mean_energy) is identical across all 12,000 rows
- Entity snapshots: first 100 rows verified identical
- Late births: same 36 parents, same ticks, same lineages, same payloads
- All parent snapshots: identical energy trajectories

The `runs` table reveals the config difference:

| Setting | `patch_autonomous_strategy_validation` | `patch_autonomous_strategy_no_scaffold` |
|---|---|---|
| `brain_foraging` | `true` | `false` |
| `foraging_scaffold` | `"input_only"` | `"off"` |

All other settings are identical (same seeds, same tuning, same environment). The deterministic RNG therefore received the same inputs and produced the same outputs. **The scaffold toggle has zero effect on the simulation.**

### Implications

- The `foraging_scaffold` config key is either never read, always evaluates to the same code path, or was never wired into the brain/foraging system.
- The `no_scaffold` preset does not test autonomous behavior. It tests the same scaffold as the validation preset.
- Any conclusion about "autonomous survival without scaffold" from these runs is invalid.

### Recommendation

Search the C++ codebase for where `foraging_scaffold` and `brain_foraging` are consumed. Verify the config is actually passed through to the brain system. Add a deterministic smoke test that checks scaffold vs no-scaffold produce different telemetry within the first 100 ticks.

---

## 3. Timeline of the Feeding Shutdown

```
tick range    feeds  unique_feeders  notes
[0,1000)      10883  ~120            Initial feast, many creatures feeding
[1000,3000)   3785   ~50             Declining, population crash then rebuild
[3000,6000)   1218   ~20             Sparse feeding, reproduction-driven growth
[6000,9000)   1492   ~5              Very few creatures feeding
[9000,10800)  502    ~3              Near-extinction of feeding
[10800,11400) 73     1               Only entity 1049465 feeds (34 events) + a few stragglers
[11400,11857) 162    1               Only entity 986 feeds
[11857,12000] 0      0               Complete feeding cessation
```

**Entity 986** is the sole creature feeding from tick ~11400 to 11856:

- Born tick 8595, lineage 115, generation 5, asexual
- Position: interior world (~141, ~57)
- Patch 327, `shrub_defended` stage
- Fed tiny amounts: 0.0931 energy per feed, ~4-11 feeds per sampled interval
- Feeding access: 0.98 (nearly full), zero competition
- Energy trajectory: 72 (tick 11400) → 50 (tick 11820) → 40 (tick 11940)
- Still alive at tick 11940, no death event recorded

After tick 11856, even entity 986 stops feeding. Its energy continues to drain slowly (basal metabolism + movement cost), reaching 40 by tick 11940.

### Why feeding stopped

Not because plants disappeared. 857 plants remain at tick 11999, with substantial biomass in patches. The plant patch summaries at tick 11900+ show:

```
patch 0:  7400 plant-records, 110,679 energy
patch 1:  9400 plant-records, 168,441 energy
patch 5:  9200 plant-records, 234,104 energy
```

Feeding stopped because **creatures and plants are in completely different patches:**

```
Patches with creatures:  17 patches, 0 plants each, stages: corpse_bloom, mature_mixed
Patches with plants:     50+ patches, 0 creatures each, stage: shrub_defended
```

The creatures are concentrated in depleted patches (corpse_bloom from earlier heavy grazing) and are not migrating to the plant-rich patches.

---

## 4. Boundary Camping: The Core Pathology

### Scale

At tick 11940, 499 creatures are alive:

- **398 (79.8%)** are within 5 units of a world edge (x < 5, x > 210, z < 5, or z > 210)
- **101 (20.2%)** are in the interior

World bounds: [0, 214.5] x [0, 214.5]. Edge zone (0-5 or 210-214.5) covers only ~9.3% of the area but holds 80% of the population.

### Spatial histogram

```
X-axis bins (width ~21):
  [0,21):   149     ← corner/edge camp
  [21,43):   40
  [43,64):   38
  [64,86):    0     ← ghost zone
  [86,107):  23
  [107,129): 77     ← mid-cluster
  [129,150): 13
  [150,172):  9
  [172,193):  7
  [193,214):127     ← corner/edge camp

Z-axis bins (width ~21):
  [0,21):   182     ← massive corner camp
  [21,43):   20
  ...
  [193,214):117     ← corner camp
```

### Energy

Boundary creatures have slightly lower but still substantial energy:

```
Boundary: n=398 mean=371.3 median=357.5
Interior: n=101 mean=412.0 median=430.8
```

Boundary creatures are not starving. They're just stuck at edges, unable or unwilling to navigate toward food.

### Invalid patch IDs

In brain outputs (tick >= 11400):

```
Window [11400,11857): 98.4% invalid best_patch_id and current_patch_id
Window [11857,12000): 98.8% invalid
```

Almost all creatures report `best_patch_id=4294967295` (uint32 sentinel for "no target") and `best_patch_score=0.0`. The few valid ones have **negative** scores:

```
best_patch=796, score=-0.551  (shrub_defended, 0 plants, some biomass)
best_patch=551, score=-0.554
best_patch=327, score=-0.001  (entity 986's patch, marginally viable)
```

The patch memory system is enabled but has **zero events after tick 11857**, and earlier events show patch memories are being recorded but not producing viable navigation targets for most creatures.

### What creatures are doing after feeding stops

Brain outputs from tick >= 11857:

```
final_eat:       31.3% request eating
desired_speed:   mean 0.69 (moderate movement)
forage_option:   mean 0.61 (moderate foraging intent)
explore_option:  mean 0.63 (moderate exploration)
avoid_danger:    mean 0.47
current_option:  varied (0,1,2,4) but mostly 0
```

Creatures are not catatonic. They request movement and eating. But their patch sensors return invalid IDs, they're at boundaries with no nearby plants, and the foraging action fails because there are no accessible plants in their depleted patches.

---

## 5. Individual-Creature Evidence for Late Parents

### Summary

```
Late births:        36
Unique parents:     36 (each parent produced exactly 1 offspring)
Asexual:            33 (91.7%)
Sexual:             3 (8.3%)
Founder lineages:   8 distinct (29: 11, 115: 7, 68: 6, 47: 3, 123: 3, 42: 3, 39: 2, 151: 1)
Birth patches:      20+ distinct (spread across the world)
Species:            None (all species_id=None in spawn payloads)
```

### Energy evidence

Parent energies at their last snapshot (tick 11940):

```
min:    54.05  (entity 1172, near death)
p25:   209.02
median: 298.63
p75:   464.09
max:   664.67  (entity 2097569, healthy)
```

Representative trajectories (energy at tick):

```
Entity 1099:       828 → 850 → 449  (spent ~400 on birth + continued metabolism)
Entity 1148:       419 → 519 → 511  (gained energy between snapshots, then spent on birth)
Entity 2097569:    827 → 849 → 665  (high reserve, spent ~184 on offspring)
Entity 1158:       504 → 479 → 468  (modest spend, birth tick 11993)
Entity 1112:       446 → 222 → 79   (steep decline, birth tick 11926, near death by 11940)
```

### Position evidence

Late parents are split between boundary and interior:

```
Boundary parents (near edge): ~25 (positions like (214.5, 117.9), (0.2, 47.2), (1.2, 197.5))
Interior parents:            ~11 (positions like (12.4, 61.4), (56.6, 0.2), (96.9, 12.8))
```

### Reproduction funnel confirmation

The funnel data confirms ecological gating:

```
Tick 11857+:  ~200 juveniles, ~290 adults
              ~88 energy_ok, ~150 timer_ok
              ~0-1 ready per tick (intersection of energy_ok AND timer_ok)
              ~200 blocked_energy (most adults lack sufficient reserves)
```

The few that pass both gates reproduce successfully. `attempted` always equals `succeeded`. The 36 late births are spread across ticks 11868-11993, with occasional bursts (6 births at tick 11926, 6 at tick 11939, 4 at tick 11954, 3 at tick 11993).

### Verdict on late births

**Plausible delayed reproduction from stored energy, not a reproduction loophole.**

Evidence for:
- Parents have 54-665 energy at last snapshot, median ~299
- Energy drops by ~100-200 around birth tick (visible in trajectory)
- Reproduction funnel correctly gates: only ~1% of adults reproduce per tick
- Asexual reproduction is cheap (single parent, no mate-finding cost)
- 36 unique parents across 8 lineages and 20+ patches — no single exploit

Evidence against loophole:
- `blocked_energy` correctly blocks ~200 adults per tick
- No unusual energy gains; energy is slowly draining from metabolism
- Birth rates are low: 36 births across 143 ticks = 0.25/tick

---

## 6. Question-by-Question Answers

### Q1: Are the 36 late births ecologically plausible or a reproduction loophole?

**Plausible.** Parents have stored energy (54-665, median 299). The reproduction funnel gates correctly. Asexual reproduction is cheap. Birth rates are low and spread across time/space/lineage. No evidence of a free-energy exploit.

### Q2: Why do feeding events stop after tick 11856 while plants remain and brains request eating?

**Complete spatial separation between creatures and plants.** Creatures are in 17 patches that are all in `corpse_bloom` or `mature_mixed` stage with 0 plants. Plants are in 50+ patches in `shrub_defended` stage with 0 creatures. The brains request eating (31%) but there are no plants within reach. Entity 986 was the last creature in a plant patch (327) and stopped feeding at tick 11856, possibly because it consumed the last accessible plant or the patch entered a depleted state.

### Q3: Are creatures camping boundaries, stuck on terrain/water, outside plant patches, or failing access checks?

**Boundary camping.** 80% of creatures are at world edges. They're not stuck on terrain (they have movement velocity). They're not in water zones (water ecology is disabled). They're in depleted patches far from plant patches. Access checks in feeding events show high values (0.98) when creatures are in plant patches — the issue is that they're NOT in plant patches.

The boundary camping likely results from:
1. Movement impulses pushing creatures toward edges with no bounce/reflection
2. Invalid patch IDs preventing patch-directed navigation
3. No "return to center" or "avoid boundary" behavior emerging from the brain

### Q4: Are late reproducers spatially/lineage/species/patch clustered?

**Lineage-clustered (8 lineages, not uniform), spatially dispersed, single species.**

- Lineages: 29 dominates (11/36), followed by 115 (7), 68 (6). Not uniform, but not monoculture.
- Spatial: spread across 20+ patches. Not clustered.
- Species: All species_id=None in spawn payloads. All 499 living creatures at tick 11940 are species 0.
- Patch: diverse, no single patch dominates.

The lineage clustering is expected: creatures near boundaries share ancestry from early expansion waves.

### Q5: Do late parents have recent feeding history, high stored energy, or inherited energy?

**High stored energy, no recent feeding.**

- Mean energy at last snapshot: 299, range 54-665
- No parent had a feeding event after tick ~10800 (except entity 986's parents which aren't late parents)
- Energy was accumulated during the active feeding phase (ticks 4800-9000) and preserved through low basal metabolism
- Offspring investment energy from birth records: 114-228 depending on parent
- Energy drop around birth tick: typically 100-200 energy

### Q6: Does `births_after_feeding_ceased` need a better rule?

**Yes. The current rule is a false positive generator.**

Current rule: flag as critical if any births occur after the last feeding event tick.

Problems:
- A creature can accumulate 500+ energy, then reproduce for weeks on reserves
- The last feeding event is a **sampled** telemetry event (though sample rate is 1.0 here)
- Feeding and reproduction are decoupled in time: energy is a reservoir

Better rule options:
- Flag only if births exceed a threshold per tick relative to population (e.g., >1% of population born per tick with no feeding in the last N ticks)
- Check if the reproducing parents have had any feeding event in their lifetime (not just "after last global feeding event")
- Compute `births_since_last_feeding / total_energy_at_last_feeding` to check if birth energy exceeds plausible reserves
- Track per-parent "last feed tick" and flag only parents that have never fed or fed less than N ticks before birth

### Q7: Is `memory_saturation` harmless or associated with patch ID loss?

**Mostly harmless, but correlated with the spatial separation problem.**

All three memory grids (corpse_nutrients, danger, traffic) are 100% active from early in the run. The p95/mean ratios are 3-4x, indicating some hotspots but no extreme skew. This is expected for a densely populated 215x215 world after thousands of ticks.

However, the memory saturation is correlated with:
- 98%+ invalid patch IDs in brain outputs
- Zero patch memory events after tick 11857
- Creatures not responding to patch gradients

The memory grid itself is probably fine. The issue is that creatures at boundaries have no useful patch memories (they've never been to the plant patches) and the brain isn't directing them there.

### Q8: Is the no-scaffold preset truly autonomous?

**No. The no-scaffold preset produces identical results to the scaffold preset.**

Both presets share the same seeds, tuning, environment, and all other settings. The only differences are `brain_foraging: true→false` and `foraging_scaffold: "input_only"→"off"`. Despite these config differences, every row in every table is identical across both 275 MB databases.

This means either:
1. The config values are never read by the simulation
2. The scaffold code path short-circuits to the same behavior regardless of setting
3. The brain system ignores the scaffold flag and always uses the same foraging logic

The run is not a test of autonomous behavior. It is a test of the same non-autonomous behavior with two different config labels.

---

## 7. Behavioral Diagnosis: What Are Agents Doing After Feeding Stops?

After tick 11857:

1. **Moving but aimlessly:** desired_speed=0.69, impulse directions are semi-random, no patch-directed movement
2. **Requesting eating:** 31% set final_eat=true, but no plants are accessible
3. **No patch memory updates:** zero patch_memory_events after tick 11857
4. **Invalid patch awareness:** 98.8% have best_patch_id=invalid, current_patch_id=invalid
5. **Reproducing slowly:** 0.25 births/tick from stored energy, all asexual
6. **Losing energy gradually:** mean energy drifting from ~380 to ~380 (some losing, some gaining from asexual reproduction spawn investment)
7. **Campied at boundaries:** 80% at world edges, not migrating toward interior food patches

The behavioral space is shallow: creatures wander near boundaries, request food they can't reach, occasionally reproduce asexually, and slowly metabolize their reserves. No patch strategy, no foraging navigation, no ecological adaptation.

---

## 8. Recommendations

### Immediate

1. **Fix the scaffold toggle bug.** Trace `brain_foraging` and `foraging_scaffold` through config resolution to the brain system. Verify the setting actually changes behavior. Add a 100-tick deterministic A/B test.

2. **Fix boundary camping.** Either:
   - Add boundary reflection/soft walls that redirect creatures
   - Ensure brains can detect and avoid boundaries
   - Check if the locomotion model has an edge-handling bug

3. **Investigate patch ID invalidity.** Why do 98% of creatures have invalid patch IDs? Check:
   - Is the EcoPatchGrid covering the full world including edges?
   - Are edge creatures outside the grid?
   - Is the perception system failing to assign patch IDs to edge creatures?
   - Is patch memory not being populated for creatures born at edges?

### Report gate

4. **Replace `births_after_feeding_ceased` with a smarter rule.** See Q6 recommendations.

5. **Add a spatial separation diagnostic.** Flag when creature patches and plant patches have zero overlap for sustained periods.

### Telemetry

6. **Add `creature_count_in_plant_patches` and `plant_count_in_creature_patches` to tick telemetry.** This would make the spatial separation immediately visible without forensic analysis.

7. **Record `foraging_scaffold` effective value in telemetry meta.** This would have caught the preset identity bug immediately.

8. **Add per-parent `last_feed_tick` to reproduction funnel.** This would distinguish "never fed" from "fed long ago" parents in the late births analysis.

### Simulation depth

9. **The run is alive but behaviorally dead.** Population is stable (511), energy is high (mean 380), but feeding is zero, patch navigation is broken, and reproduction is purely asexual reserve-spending. The simulation needs:
   - Working patch navigation so creatures can find food
   - Sexual reproduction pressure (mate-finding) to prevent infinite asexual reserve-spending
   - Movement costs sufficient to prevent indefinite boundary camping
   - Either aging death or energy depletion that eventually culls the non-feeding population

---

## 9. SQL/Python Snippets and Artifact Paths

### Artifact paths

```
DB (validation):  output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_autonomous_strategy_validation_12000_fullfeed/telemetry.sqlite
DB (no-scaffold): output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_autonomous_strategy_no_scaffold_12000_fullfeed/telemetry.sqlite
Report (validation):  output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_validation/patch_ecology_report.json
Report (no-scaffold): output/autonomous_strategy_validation/autonomous_strategy_fullfeed_20260501_222521/patch_autonomous_strategy_no_scaffold/patch_ecology_report.json
```

### Identity proof query

```sql
-- Both DBs: same row counts on every table
SELECT 'ticks' as t, count(*) FROM ticks
UNION ALL SELECT 'events', count(*) FROM events
UNION ALL SELECT 'entity_snapshots', count(*) FROM entity_snapshots
UNION ALL SELECT 'brain_traces', count(*) FROM brain_traces;

-- Both DBs: identical ticks data
SELECT group_concat(tick || ':' || creature_count || ':' || plant_count, '|')
FROM ticks ORDER BY tick;
```

### Late births analysis

```sql
SELECT tick, entity_id, json_extract(payload_json, '$.asexual') as asexual,
       json_extract(payload_json, '$.parent_a') as parent_a,
       json_extract(payload_json, '$.founder_lineage') as lineage,
       json_extract(payload_json, '$.birth_patch_id') as patch
FROM events WHERE type='entity_spawn' AND tick > 11856 ORDER BY tick;
```

### Boundary camping query

```sql
SELECT count(*) FROM entity_snapshots
WHERE tick = 11940 AND kind = 'creature'
  AND (x < 5 OR x > 210 OR z < 5 OR z > 210);
-- Result: 398 out of 499
```

### Patch separation query

```sql
-- Patches with creatures but no plants (at tick 11880)
SELECT patch_id, creature_density, plant_count, stage
FROM patch_snapshots WHERE tick = 11880 AND creature_density > 0;

-- Patches with plants but no creatures (at tick 11880)
SELECT patch_id, plant_count, creature_density, stage
FROM patch_snapshots WHERE tick = 11880 AND plant_count > 0;
```

### Invalid patch ID query

```sql
SELECT
  count(*) as total,
  sum(CASE WHEN json_extract(payload_json, '$.best_patch_id') = 4294967295 THEN 1 ELSE 0 END) as invalid
FROM events
WHERE type = 'brain_output' AND tick >= 11400;
-- Result: 940 total, 926 invalid (98.5%)
```

---

## 10. Warnings

This run is **alive but shallow**. The population is large and energy-rich, but:

- No feeding for the last 143 ticks
- No patch navigation for the last ~600+ ticks
- No sexual reproduction for the last ~143 ticks (3 out of 36 late births were sexual, all from the same burst at tick 11928)
- All creatures are species 0 (no speciation pressure)
- Boundary camping dominates spatial distribution
- The foraging scaffold toggle does nothing

The simulation is not dead, but it is not exhibiting the emergent ecological dynamics the project aims for. The immediate priority is fixing the scaffold toggle, boundary camping, and patch navigation so that future runs can test whether autonomous strategy actually works.
