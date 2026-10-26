# Unlimited-Agent Findings: Autonomous Patch Strategy Telemetry Campaign

**Date:** 2026-05-01
**Branch:** `work/sim`
**Agent context:** Deep forensic analysis pass, 4 forensic runs

---

## 1. Artifact Paths

```
BASE=output/autonomous_strategy_validation/unlimited_agent_forensic_20260501_230827

off:          $BASE/autonomous_off_A_forensic_3000/autonomous_off_A_forensic_3000/telemetry.sqlite
input_only:   $BASE/autonomous_input_only_A_forensic_3000/autonomous_input_only_A_forensic_3000/telemetry.sqlite
soft_hint:    $BASE/autonomous_soft_hint_A_forensic_3000/autonomous_soft_hint_A_forensic_3000/telemetry.sqlite
full_override:$BASE/autonomous_full_override_A_forensic_3000/autonomous_full_override_A_forensic_3000/telemetry.sqlite
```

Reports (JSON + MD) in each run directory. Run logs at `$BASE/<run_id>/run.log`.

Disk usage: **1.9 GB** total. Seed B skipped due to disk pressure (96% full).

## 2. Commands Run

```bash
# Preflight
cmake --build --preset linux-release --target sim_tests sim_app -j 2
ctest --test-dir build/linux-release --output-on-failure \
  -R "ForagingScaffoldModes|LocomotionSystem|PatchEcologyValidation|MovementCost"

# Campaign (4 modes × seed A × 3000 ticks, forensic profile)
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
```

## 3. Matrix Table (Seed A, 3000 Ticks, Forensic)

| Metric | off | input_only | soft_hint | full_override |
|--------|-----|------------|-----------|---------------|
| **Final tick** | 2999 | 2999 | 2999 | 2999 |
| **Creatures** | 50 | 50 | 54 | 62 |
| **Plants** | 629 | 630 | 646 | 340 |
| **Births** | 38 | 37 | 41 | 45 |
| **Deaths** | 148 | 147 | 147 | 143 |
| **Mature offspring** | 12 | 13 | 14 | 14 |
| **Feeding events** | 13,628 | 14,589 | 21,595 | 93,334 |
| **Last feeding tick** | 2929 | 2111 | 2961 | 2999 |
| **Edge fraction (tick 2700)** | 40% | 37% | 26% | 12% |
| **Valid best_patch_id (tick 2700)** | 32% | 36% | 39% | 60% |
| **Patch overlap (tick 2700)** | 17% | 7% | 17% | 35% |
| **Scaffold strength** | 0.000 | 0.000 | 0.191 | 0.489 |
| **Mean energy** | 437.7 | 426.8 | 415.8 | 418.7 |
| **All deaths by starvation** | Yes | Yes | Yes | Yes |
| **Anomalies** | memory_saturation | none | none | none |

### Key divergence evidence

The scaffold fix works: `off` and `input_only` produce different tick hashes, and scaffold_strength is 0.0 for both, 0.19 for soft_hint, 0.49 for full_override.

`off` and `input_only` are no longer byte-identical but are still very close in aggregate outcomes (50 vs 50 creatures, 38 vs 37 births). The food input exposure matters slightly but not enough to change the fundamental trajectory.

## 4. Per-Entity Biographies

### off mode: Births without feeding

**Top parents have zero feeding history:**

```
parent=714  births=2  feeds=0   last_feed=never
parent=683  births=2  feeds=0   last_feed=never
parent=649  births=2  feeds=0   last_feed=never
parent=645  births=2  feeds=118 last_feed=192
```

3 of 5 top parents NEVER FED. They were born with inherited energy and reproduced asexually from reserves.

**Boundary campers (tick 2700, off mode):**

```
entity=1049226  energy=237.7  pos=(1.1,130.8)   feeds=0    born-reserve, never fed
entity=1049260  energy=105.4  pos=(62.1,214.2)   feeds=0    born-reserve, never fed
entity=1049187  energy=401.5  pos=(210.1,67.4)   feeds=0    born-reserve, never fed
```

These creatures have 100-400 energy, have never fed, and sit at world edges. They request eating in brain outputs (final_eat true 0-57% of the time) but have no idea where food is.

**Interior survivors with no feeding:**

```
entity=1049261  energy=560.3  pos=(30.7,28.7)    feeds=0    never fed
entity=1048939  energy=1201.9 pos=(82.2,209.1)   feeds=0    never fed, richest creature
```

Entity 1048939 has 1202 energy and has never eaten. It was born from an asexual parent with high reserves and will live for thousands more ticks without feeding.

### full_override mode: Real feeding, real ecology

**Interior survivors (tick 2700, full_override):**

```
entity=593      energy=610.7  pos=(124.4,86.4)   feeds=1992  last_feed=2814
entity=1048751  energy=496.7  pos=(100.2,137.8)  feeds=502   last_feed=2972
entity=675      energy=114.4  pos=(115.3,92.6)   feeds=1001  last_feed=2055
entity=718      energy=38.8   pos=(101.8,92.9)   feeds=1294  last_feed=2007
```

These creatures have hundreds to thousands of feeding events. They are surviving by actually eating plants.

**Top parents with real feeding:**

```
parent=584  births=3  feeds=2059  last_feed=2967
parent=675  births=2  feeds=1001  last_feed=2055
parent=718  births=2  feeds=1294  last_feed=2007  (also a top feeder)
```

These parents fed thousands of times before reproducing. Their offspring inherit from genuine ecological success.

### The dividing line

In `off` and `input_only`, the top feeders (entity 606: 999 feeds, entity 718: 870 feeds) are the INITIAL creatures who fed during the early feast (tick 0-900). Their offspring, born at tick 1000+, overwhelmingly have zero feeding events. The early feast created a reserve bubble that funds asexual reproduction for generations.

In `full_override`, the top feeders (entity 576: 2614 feeds, entity 614: 2613 feeds) feed through tick 2700+. Their offspring also feed because the procedural steering keeps the population near food.

## 5. Feeding Timeline Across Modes

### off

```
[0,300):   8079 feeds by 112 entities   ← initial feast
[300,600): 2457 feeds by 28              ← rapid decline
[600,900): 1714 feeds by 20
[900,1200): 359 feeds by 8               ← near collapse
[1200,1800): 753 feeds by 7              ← sparse survival
[1800,2100): 5 feeds by 1                ← almost dead
[2100,3000): 261 feeds by 7-4            ← scattered resurgence
```

The `off` mode shows an interesting late resurgence (107 feeds in [2700,3000)) from 3-7 entities. These are creatures that happened to be near remnant plants. But this is stochastic survival, not autonomous strategy.

### input_only

```
[0,300):   7828 feeds by 112             ← initial feast
[300,600): 2941 feeds by 32
[600,900): 883 feeds by 15
[900,1800): 2027 feeds by 7-15           ← sparse but present
[1800,2111]: 898 feeds by 12             ← last gasp
[2111,3000]: 0 feeds                     ← complete cessation
```

`input_only` dies earlier than `off` despite having food inputs exposed. This is surprising and suggests the food inputs may actually be misleading without procedural steering — creatures may chase visible food that they can't reach rather than opportunistically feeding on nearby plants.

### soft_hint

```
[0,300):   9024 feeds by 112             ← initial feast
[300,3000]: 12571 feeds, declining       ← sustained but thinning
last feed: tick 2961
```

Soft hint sustains feeding longer but still decays. The 0.19 scaffold strength is enough to keep some creatures near food patches.

### full_override

```
[0,300):   28689 feeds by 112            ← massive feast
[300,3000]: 64645 feeds, sustained       ← healthy throughout
last feed: tick 2999 (running)
```

Full override maintains dense feeding throughout. 93,334 total feeding events vs 13,628 for off. 7x more feeding.

## 6. Verdict

### Autonomous strategy validated? **NO.**

The `off` mode does not demonstrate autonomous patch strategy. Evidence:

1. **Feeding collapses after tick ~1800** (5 feeds in [1800,2100)). Late feeds are stochastic, not strategic.
2. **Reproduction is reserve-driven**: 3 of 5 top parents never fed. Births come from inherited energy, not ecological competence.
3. **Boundary camping reaches 40%**: creatures drift to edges and cannot navigate back.
4. **Patch ID validity drops to 32%**: brains lose patch awareness.
5. **Creature-plant patch overlap drops to 17%**: creatures are in depleted patches far from food.
6. **Mature offspring (12) come from parents who mostly never fed.**

### Input-only strategy validated? **NO.**

Worse than `off` in some ways:

1. **Feeding stops at tick 2111**, earlier than `off` (2929).
2. **Boundary camping reaches 37%.**
3. **Patch overlap drops to 7%** — the worst of all modes.
4. **All 5 sampled boundary campers have zero feeding events.**
5. Exposing food inputs without steering may actually hurt — creatures chase distant food signals they can't reach instead of feeding on nearby plants.

### No-scaffold strategy validated? **NO.**

Both `off` and `input_only` fail. The brain cannot learn autonomous patch navigation from sensors alone within 3000 ticks. The NEAT evolution has insufficient selective pressure because:
- Asexual reproduction from reserves masks failure
- No predation pressure (all deaths are starvation)
- Starvation is slow (creatures with 400+ energy survive thousands of ticks)
- The brain never gets useful gradient signal about what "working" looks like

### Full-override strategy validated? **PARTIALLY.**

1. **Sustained feeding through tick 2999.** This is the only mode that maintains a healthy feeding rate.
2. **Lower boundary camping (12%).** Procedural steering keeps creatures near food.
3. **Higher patch overlap (35%).** Creatures stay in plant-rich patches.
4. **Parents have real feeding histories** (2000+ feeds before reproducing).
5. **But plants are heavily depleted** (340 vs 629-646 in other modes). The feeding is real but may be unsustainable at longer run times.

### Boundary camping root cause?

**Creatures drift outward with no return mechanism.** Evidence:

1. Edge fraction grows monotonically from 0% at tick 0 to 12-40% at tick 2700 across all modes.
2. No mode shows edge fraction decreasing over time.
3. Brain impulses at boundaries don't consistently point inward (data unavailable in brain_output payloads — x/z not recorded).
4. The physics clamp at world boundaries prevents leaving but doesn't push creatures back. Creatures pile up against the wall.
5. Deaths are predominantly interior (126/148 for `off`), meaning creatures that go to edges tend to survive there on reserves rather than dying.

The root cause is likely:
- Locomotion impulses are semi-random and don't bias toward world center
- Once a creature reaches the boundary, nothing directs it back toward food
- Patch memory doesn't help because creatures born at edges have never visited food patches
- The EcoPatchGrid may not cover boundary regions well, leading to invalid patch IDs at edges

### Report-gate false positives?

The `memory_saturation` anomaly appears only in `off` mode. It's benign — the memory grid is fully populated, which is expected.

No `births_after_feeding_ceased` anomaly was raised because these 3000-tick runs don't have the long post-feeding tail that the 12000-tick runs had. However, the same issue would appear at longer run times: births from reserve-driven reproduction would trigger the alarm.

## 7. Ranked Next Implementation Recommendations

### 1. Fix the reserve-reproduction exploit (CRITICAL)

The single most important fix. Right now, asexual reproduction from inherited reserves masks all behavioral failure. Recommendations:

- **Add a minimum feeding count requirement for reproduction.** A creature must have fed at least N times (e.g., 5) before it can reproduce. This prevents reserve-only reproducers.
- **Scale reproduction cost with energy source.** If a creature hasn't fed recently, reproduction costs more energy.
- **Reduce asexual reproduction energy efficiency.** Make asexual reproduction costly enough that reserves don't last multiple generations.

Without this fix, no amount of sensor improvement will create selection pressure for feeding behavior.

### 2. Add boundary reflection or soft walls (HIGH)

Edge fraction grows monotonically in all modes. Fix:

- Add a soft repulsion force near world boundaries that pushes creatures inward
- Or reflect locomotion impulses at boundaries rather than clamping position
- The physics system should not allow creatures to accumulate at edges

### 3. Verify patch grid covers boundary regions (HIGH)

98%+ invalid patch IDs at edges in the 12000-tick runs. Even in these 3000-tick runs, valid patch IDs drop from 70% to 32-60%. Check:

- Does `EcoPatchGrid` cover the full world including edges?
- Are boundary creatures outside the grid?
- If yes, extend the grid or add a boundary zone

### 4. Investigate why input_only performs worse than off (MEDIUM)

`input_only` dies earlier (tick 2111 vs 2929) and has lower patch overlap (7% vs 17%) despite having food inputs that `off` doesn't. Hypothesis: the food input signals may be misleading without procedural steering. Creatures may chase food they can see but can't reach, rather than opportunistically feeding on nearby plants. This needs investigation.

### 5. Run longer full_override to test sustainability (MEDIUM)

`full_override` depletes plants heavily (340 vs 629-646). Run 6000-12000 ticks to see if the population crashes when plants run out, or if the plant regeneration system sustains it.

### 6. Run Part C variants after disk frees (LOW)

After committing the current state and freeing disk:

- Memory disabled (`EVOL_MEMORY_ENABLED=0`): test if memory helps or hurts
- Larger plant patches (`SIM_PLANT_PATCH_RADIUS=22`): test if bigger patches reduce spatial separation
- Patch sensors off (`EVOL_PATCH_SENSORS=0`): test if patch sensors help or hurt without steering

### 7. Add per-parent feeding history to telemetry (LOW)

The reproduction_funnel should record `parent_lifetime_feeds` and `parent_last_feed_tick` so that reserve-driven vs ecologically-driven reproduction is immediately visible without forensic analysis.

---

## 8. Blunt Assessment

The simulation is alive but ecologically dead in autonomous modes. The population survives through an asexual reserve-reproduction exploit, not through feeding strategy. The brain never learns to navigate because there's no selection pressure — inherited energy is enough to survive and reproduce.

The scaffold fix works correctly: modes produce different results, scaffold strength is 0 for off/input_only, and full_override shows genuine ecological behavior. But without procedural steering, the creatures cannot sustain feeding.

The minimum viable fix is **requiring feeding before reproduction**. This single change would create immediate selection pressure for feeding behavior, after which sensor improvements and boundary fixes would actually matter.
