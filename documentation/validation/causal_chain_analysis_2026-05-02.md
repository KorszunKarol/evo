# Causal Chain Analysis: Why Autonomous Modes Fail

**Date:** 2026-05-02
**Branch:** `work/sim`
**Primary data:** `output/autonomous_strategy_validation/boundary_return_fix2_20260502_004837/`
**Modes:** off, input_only, full_override × seed A × 3000 ticks

---

## Executive Answer

Off/input_only fail because **the brain has not learned to translate sensors into foraging actions**. The failure is not primarily about bad sensors, missing features, or broken mechanics. It is about a neural network that outputs movement patterns **actively anti-correlated with food direction** and eat intent that is **flat regardless of hunger level**.

Full_override passes because it **overrides the brain's outputs** — forcing eat intent from 33% to 80% and partially correcting movement alignment from 53% anti-food to 19%. It is a band-aid over a brain that hasn't learned to forage.

---

## 1. Health Scorecard

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| **Population viability** | | | |
| Final creatures | 26 | 27 | 33 |
| Births / Deaths | 21 / 155 | 24 / 157 | 26 / 153 |
| Gen-1 feeding rate | **14%** | **33%** | **62%** |
| Mature offspring | 3 | 8 | 1 |
| Edge fraction | 0% | 0% | 0% |
| | | | |
| **Energy budget** | | | |
| Mean energy (end) | 199 | 199 | 225 |
| Energy < 200 (end) | **73%** | **74%** | **67%** |
| All deaths by starvation | 100% | 100% | 100% |
| | | | |
| **Foraging payoff** | | | |
| Total feeds | 13,846 | 16,139 | **91,896** |
| Mean energy/feed | 0.038 | 0.044 | 0.053 |
| Last feed tick | ~2700 | ~2400 | **2999** |
| Movement cost/gain | **8.25x** | 1.03x | 0.18x |
| | | | |
| **Reproduction** | | | |
| blocked_feeding | 6,912 | 7,055 | 10,334 |
| Asexual % | 100% | 100% | 100% |
| Min parent feeds | 8 | 8 | 836 |
| | | | |
| **Predation** | | | |
| Attack intent rate | 18.3% | 20.1% | 17.4% |
| Predation damage events | 1,006 | 1,002 | 960 |
| Kills | **0** | **0** | **0** |
| Non-starvation deaths | **0** | **0** | **0** |
| | | | |
| **Patch ecology** | | | |
| Plants at end | 635 (113%) | 626 (112%) | **331 (59%)** |
| Creature-food dist (t2700) | 35.4 | 41.2 | **12.9** |
| Patch overlap (end) | 8% | 0% | 44% |

**Verdict:** Boundary fix is perfect (0% edge). Energy fix is tighter but still not tight enough. Full_override is the only viable mode but crashes the plant ecosystem. Off/input_only creatures drift away from food and can't navigate back.

---

## 2. Predation Funnel: Complete Reconstruction

### The funnel (all modes identical):

```
Stage 1: Brain emits attack intent?        YES  (18-20% of brain outputs)
Stage 2: Predator acquires target?         YES  (55-57 unique attackers, 78-82 targets)
Stage 3: Predator in attack range?         PARTIAL (~1000 damage events / 4500+ intents)
Stage 4: Damage accumulates?               PARTIAL (407-542 total damage, ~0.63 per hit)
Stage 5: Damage kills prey?                ✗ BROKEN  (0 kills across all modes)
Stage 6: Carnivore feeds on kill?          NEVER REACHED
```

### Why it breaks at Stage 5:

**Damage per attack is ~0.63**, computed as `attack_power(40) × damage_scale(0.95) × dt(1/60) = 0.63`. With health pools likely at 50-100, it would take ~80-160 consecutive attacks to kill one prey. The attack cooldown is 0.5 seconds, meaning ~40-80 seconds of sustained close-range attack.

**Predators cannot sustain pursuit.** LocomotionV1 mode has no pursuit steering scaffold. The motor system's pursuit scaffold only exists in LegacyImpulse mode. Carnivores fire attack intent when they happen to be near prey but cannot chase prey that moves away.

**Key evidence:** Entity 683 (full_override, top attacker): 50 attacks, 34 damage dealt, 146 brain attack outputs, zero kills, zero carnivore feeds. Starved to death.

**Key evidence:** Entity 622 (full_override): caused 26 predation_danger events with 23.6 damage, yet had **zero brain attack intent**. Predation danger events fire from spatial overlap regardless of brain decisions — the proximity trigger fires independently of intent.

### Carnivore biographies:

| Entity | Mode | Attacks | Damage | Brain attack outputs | Herbivore feeds | Carnivore feeds | Outcome |
|--------|------|---------|--------|---------------------|----------------|----------------|---------|
| 683 | full | 50 | 34 | 146 | 0 | 0 | starved |
| 701 | full | 35 | 31 | 356 | 1,265 | 0 | alive, herbivore |
| 626 | off | 46 | 43 | — | 0 | 0 | starved age 45 |
| 622 | full | 26 | 24 | 0 | — | 0 | alive |

**105-116 entities express attack intent** across all modes. Zero convert to kills. Top attackers either starve or survive as herbivores. The attack pathway is mechanically present but functionally impotent.

### Predation funnel SQL:

```sql
-- Attack intent frequency
select
  sum(case when json_extract(payload_json,'$.final_attack')=1 then 1 else 0 end) as attack_count,
  count(*) as total,
  round(100.0 * sum(case when json_extract(payload_json,'$.final_attack')=1 then 1 else 0 end) / count(*), 1) as pct
from events where type='brain_output';

-- Carnivore feeds
select count(*) from events
where type='feeding_event' and json_extract(payload_json,'$.is_carnivore')=1;
-- Result: 0 in all modes

-- Non-starvation deaths
select json_extract(payload_json,'$.cause'), count(*)
from events where type='entity_death' group by 1;
-- Result: starvation=153-157, nothing else
```

---

## 3. Foraging Funnel: Sensor → Action → Feed Chain

### Stage 1: PATCH SENSORS ARE MOSTLY NEGATIVE

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| Valid best_patch_id | 63.6% | 65.3% | 68.3% |
| best_patch_score > 0 | **31.9%** | **21.7%** | **0.6%** |
| Mean score (all) | **-0.12** | **-0.14** | **-0.47** |

68-99% of "best patch" scores are negative. The patch ecology system tells creatures that nowhere is worth going. This is worst in full_override where heavy grazing drives scores more negative. Creatures still receive a "best" patch bearing, but the quality signal says "don't bother."

### Stage 2: BRAIN IGNORES SENSORS (THE PRIMARY FAILURE)

**Hunger does not modulate eat intent:**

| Energy fraction | off eat% | input_only eat% | full_override eat% |
|----------------|----------|-----------------|-------------------|
| 0.0-0.2 (starving) | 33.8% | 35.6% | 80.5% |
| 0.4-0.6 | 33.5% | 32.7% | 77.8% |
| 0.8-1.0 (full) | 35.3% | 35.5% | 82.2% |

Flat. The brain has not learned the hunger → eat relationship. In off/input_only, eat intent is ~33% regardless of energy state — essentially random. In full_override, it's ~80% (forced by scaffold), also regardless of hunger.

**Movement is actively anti-correlated with food direction:**

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| Mean bearing error | **123°** | **121°** | **80°** |
| Aligned with food (<45°) | **10%** | **11%** | **31%** |
| Anti-aligned (≥135°) | **53%** | **50%** | **19%** |
| Distance to patch: decreasing | **20%** | **20%** | **32%** |
| Distance to patch: increasing | **57%** | **56%** | **42%** |

In off/input_only, creatures are **2.8x more likely to move AWAY from their best patch than toward it**. Over half the time, the movement vector points ≥135° away from the food direction. The neural network's raw impulse output is just as anti-correlated as the final impulse — the brain itself is generating anti-food movement, not the motor system distorting it.

### Stage 3: ACTIONS DON'T LEAD TO FOOD

**Eat intent rarely produces a feed:**

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| final_eat=true → feed within 10 ticks | **21%** | **24%** | **58%** |
| Forced eat (scaffold) | 0% | 0% | 71% |

Without scaffold: only ~1/5 of eat intents succeed. The brain says "eat" but the creature isn't positioned to feed. Full_override forces eat AND positions creatures near food (via movement scaffold), achieving 58% success.

**Feeding is accidental, not strategic:**

Pre-feeding movement displacement equals non-feeding movement displacement (0.84 vs 0.94 in off mode). Creatures that are about to feed show no directed foraging behavior — they happened to be near a plant while wandering.

**Feed energy is trivially small:**

| Metric | off | input_only | full_override |
|--------|-----|------------|---------------|
| Mean energy/feed | 0.038 | 0.044 | 0.053 |
| Max energy/feed | 0.21 | 0.21 | 0.22 |
| Feeds < 1.0 energy | **100%** | **100%** | **100%** |
| Total energy from feeding | ~521 | ~710 | ~4,847 |

Every single feed transfers less than 1.0 energy. The typical feed is 0.03-0.05 energy. Total energy from 13,846 feeds in off mode: ~521 energy. For 26 surviving creatures averaging 199 energy each, that's ~5,174 total creature energy vs ~521 total feed energy. Feeding barely dents the energy budget.

### Foraging funnel SQL:

```sql
-- Bearing alignment (off mode)
select
  count(*) as n,
  avg(abs(bearing_diff)) as mean_error_deg,
  sum(case when abs(bearing_diff)<45 then 1 else 0 end) as aligned,
  sum(case when abs(bearing_diff)>=135 then 1 else 0 end) as anti_aligned
from (
  select
    abs(atan2(json_extract(payload_json,'$.final_impulse_z'),
              json_extract(payload_json,'$.final_impulse_x')) * 180/3.14159
    - json_extract(payload_json,'$.patch_bearing') * 180/3.14159) as bearing_diff
  from events where type='brain_output'
  and json_extract(payload_json,'$.best_patch_id')!=4294967295
);

-- Hunger vs eat modulation
select
  case
    when json_extract(payload_json,'$.energy_frac')<0.2 then '0-0.2'
    when json_extract(payload_json,'$.energy_frac')<0.4 then '0.2-0.4'
    when json_extract(payload_json,'$.energy_frac')<0.6 then '0.4-0.6'
    when json_extract(payload_json,'$.energy_frac')<0.8 then '0.6-0.8'
    else '0.8-1.0'
  end as energy_bucket,
  count(*) as n,
  sum(case when json_extract(payload_json,'$.final_eat')=1 then 1 else 0 end) as eat_count,
  round(100.0*sum(case when json_extract(payload_json,'$.final_eat')=1 then 1 else 0 end)/count(*),1) as eat_pct
from events where type='brain_output'
group by 1 order by 1;
```

---

## 4. Entity Biographies

### Successful feeder (off mode): Entity 606

```
Born: tick 0 (initial), position (127.8, 80.4)
Feeds: 402 after tick 1000 (total lifetime ~1000+)
Final position: (132.5, 80.8) — stayed within ~5 units of birth
Energy: 224.1 at tick 2999
Strategy: born on a food patch, never left it. Stationary grazing.
```

### Successful feeder (full_override): Entity 584

```
Born: tick 0 (initial), position (130.3, 94.8)
Feeds: 1,622 after tick 1000
Final position: (124.4, 86.4) — stayed within ~10 units
Energy: 267.8 at tick 2999
Strategy: born on a food patch, scaffold kept it there. Efficient stationary grazing.
```

### Failed gen-1 offspring (off mode): Entity 1048751

```
Born: tick ~1250, from parent 714 (who fed 1033 times)
Investment energy: ~200
Position at birth: near parent
Never fed. Died of starvation ~938 ticks later.
Displacement from birth: wandered ~30 units. No food found.
```

### Carnivore (full_override): Entity 683

```
Born: tick 0, initial creature
Attack brain outputs: 146 (final_attack=true)
Actual attacks: 50 (damage dealt: 34)
Herbivore feeds: 0
Carnivore feeds: 0
Energy: 196→117 over 3000 ticks (declining)
Outcome: alive but slowly starving
```

### Carnivore-herbivore hybrid (full_override): Entity 701

```
Attack brain outputs: 356
Actual attacks: 35
Herbivore feeds: 1,265
Carnivore feeds: 0
Energy: 326.3 at tick 2999
Outcome: surviving as herbivore despite carnivore tendencies
```

---

## 5. Reproduction Parent Analysis

### Lifetime feeds vs recent feeds vs offspring maturity

| Mode | Offspring fed? | Avg parent lifetime feeds | Avg parent recency (ticks) |
|------|---------------|--------------------------|---------------------------|
| off | Yes (3) | 714 | **197** |
| off | No (18) | 172 | **1,248** |
| input_only | Yes (8) | 933 | **177** |
| input_only | No (16) | 279 | **1,493** |
| full_override | Yes (16) | 1,707 | **110** |
| full_override | No (10) | 2,168 | **12** |

**Key finding:** Parent feeding recency is the strongest predictor of offspring feeding success. Offspring of parents who fed within ~150-200 ticks of birth are far more likely to feed. Parents with 1,000+ ticks since last feed almost never produce feeding offspring.

The full_override paradox: non-feeding offspring have parents with very recent feeds (12 ticks). This is because the scaffold forces feeding near birth — parents qualify quickly but their offspring inherit positions that may already be depleted.

### Investment energy correlation

Investment energy has **negative correlation** with offspring survival in all modes:
- off: r = -0.118 (investment vs survival)
- full_override: r = -0.203 (investment vs survival)

Higher investment → slightly shorter survival. Energy spent on reproduction doesn't buy offspring success.

### Mature offspring analysis

| Mode | Matured | Died young | Parent feeds (mature) | Parent feeds (died) |
|------|---------|-----------|-----------------------|---------------------|
| off | 3 | 18 | 714 | 172 |
| input_only | 8 | 16 | 933 | 279 |
| full_override | 1 | 25 | 1,707 | 1,555 |

Mature offspring come from parents with significantly more lifetime feeds. But full_override produced only 1 mature offspring from 26 births — the worst maturation rate despite the best feeding conditions.

---

## 6. Patch Ecology: Spatial Analysis

### Creature-food distance over time

| Tick | off | input_only | full_override |
|------|-----|-----------|---------------|
| 1500 | 29.4 | 20.5 | **9.1** |
| 2700 | 35.4 | 41.2 | **12.9** |

Full_override creatures stay within ~10-13 units of food. Off/input_only creatures drift 30-40 units away and cannot return.

### Plant depletion timeline

| Tick | off | input_only | full_override |
|------|-----|-----------|---------------|
| 300 | 549 (98%) | 547 (98%) | **461 (82%)** |
| 900 | 542 (97%) | 537 (96%) | **274 (49%)** |
| 1500 | 566 (101%) | 555 (99%) | **262 (47%)** |
| 2999 | 635 (113%) | 626 (112%) | **331 (59%)** |

Off/input_only: sustainable. Plants regrow to exceed initial count. Full_override: crashes plants to 47% and never recovers. 40 patches are grazed to depletion.

### Movement cost vs energy gain

| Mode | Movement cost | Feed energy gained | Cost/Gain |
|------|--------------|-------------------|-----------|
| off | 41.6 | **5.1** | **8.25x** |
| input_only | 42.0 | 40.9 | **1.03x** |
| full_override | 51.6 | 282.4 | **0.18x** |

**Off mode burns 8x more energy on movement than it gains from feeding.** Creatures are roaming without finding food. This is energetically unsustainable. Input_only is break-even. Full_override gains 5.5x more energy than it spends.

### Patch ecology SQL:

```sql
-- Creature-food distance at tick 1500
with creatures as (
  select entity_id, x, z from entity_snapshots
  where kind='creature' and alive=1 and tick=1500
), plants as (
  select distinct patch_id,
    (patch_id % 36) * 6.0 + 3.0 as px,
    (patch_id / 36) * 6.0 + 3.0 as pz
  from patch_snapshots
  where plant_count>0 and tick=1500
)
select avg(min_dist) from (
  select c.entity_id, min(sqrt((c.x-p.px)*(c.x-p.px)+(c.z-p.pz)*(c.z-p.pz))) as min_dist
  from creatures c, plants p group by c.entity_id
);

-- Plant count over time
select tick, plant_count from ticks where tick%300=0 order by tick;
```

---

## 7. Ranked Diagnosis

### #1: BRAIN CANNOT TRANSLATE SENSORS TO ACTIONS (CONFIDENCE: HIGH)

**The brain has not learned to forage.** This is not a sensor problem or a mechanics problem. The neural network outputs:
- Flat eat intent (~33%) regardless of hunger level
- Movement actively anti-correlated with food direction (53% moving away)
- No difference in behavior between creatures about to feed and random wandering

**Evidence:** 12,405 brain outputs in off mode show mean 123° bearing error from food. Only 10% of movements are food-aligned. 57% are food-avoidant.

**Why:** The evolutionary timescale (3000 ticks, ~21 generations) is insufficient for NEAT to discover the foraging mapping from scratch. The initial feast gives all founding creatures enough energy to survive and reproduce without foraging skill. Selection pressure for foraging is too weak and comes too late.

### #2: PREDATION IS SUB-LETHAL (CONFIDENCE: HIGH)

**Attacks happen but never kill.** 18-20% of brain outputs have attack intent. ~1000 damage events are recorded. But damage per attack (~0.63) is tiny relative to health pools, and predators cannot sustain pursuit to accumulate damage.

**Evidence:** 55-57 unique attackers, 0 kills, 0 carnivore feeds in all modes.

**Why:** Two compounding factors: (a) No pursuit steering in LocomotionV1 mode — predators fire attack intent during brief proximity but cannot chase. (b) Damage per hit (attack_power × scale × dt = 40 × 0.95 × 1/60 = 0.63) requires 80+ consecutive hits to kill, which pursuitless predators cannot deliver.

### #3: PATCH SENSORS PROVIDE WEAK GRADIENTS (CONFIDENCE: MEDIUM)

**68-99% of best_patch_scores are negative.** The patch ecology system tells creatures that nowhere is good. The "best" patch is usually "least bad," providing a weak signal for navigation.

**Evidence:** Mean best_patch_score = -0.12 (off) to -0.47 (full_override). Only 0.6% of full_override patches have positive scores.

**Why:** The scoring function penalizes depleted patches. With heavy grazing (full_override) or sparse distribution (off), most patches score negative. The gradient between "least bad" and "worst" is small.

### #4: ENERGY BUDGET STILL TOO LOOSE (CONFIDENCE: MEDIUM)

**Movement costs 8x more than feeding gains in off mode**, yet creatures survive for thousands of ticks. Mean energy at end is 199 — creatures are not being killed fast enough by their inability to feed.

**Evidence:** Off mode total feed energy = 521 vs ~5,174 total creature energy. Energy declines slowly from 233 to 199 over 3000 ticks.

**Why:** Basal metabolism (even at the increased rate) is still low relative to starting energy. Creatures born with ~200 energy during the initial feast can coast for thousands of ticks on reserves.

### #5: REPRODUCTION GATE IS TOO PERMISSIVE (CONFIDENCE: MEDIUM)

**Lifetime feed count of 5 is trivially satisfied during the initial feast.** Parents feed hundreds of times during tick 0-300, then reproduce at tick 500-1000. The gate doesn't distinguish between "fed 5 times yesterday" and "fed 5 times 2000 ticks ago."

**Evidence:** Min parent feeds = 8 in off/input_only, all from initial feast. 6,500+ blocked_feeding events show many energy-ready non-feeders are blocked, but the 21-24 that pass the gate all fed during the feast.

**Better gate:** Require N feeds in the last M ticks (recency window). Parent recency is the strongest predictor of offspring feeding success (197 ticks for successful parents vs 1,248 for failed parents in off mode).

---

## 8. Missing Telemetry

| Gap | What's missing | Why it matters |
|-----|---------------|----------------|
| **Health component** | Entity snapshots don't include HP/health | Cannot verify predation damage accumulation |
| **Brain position** | brain_output has no x,z | Cannot correlate brain decisions with spatial context without joining |
| **Attack intent + range** | No event for "attack attempted but out of range" | Cannot distinguish "no target" from "target too far" from "cooldown active" |
| **Per-feed energy quality** | No minimum threshold for successful_feeds | Trivial 0.03-energy feeds count toward reproduction gate |
| **Patch score distribution** | Only best_patch_score recorded, not full distribution | Cannot tell if there's a gradient or just uniform negativity |
| **Pursuit state** | No pursuit target acquisition/loss events | Cannot reconstruct why predators fail to sustain pursuit |
| **Movement cost per entity** | No per-tick movement energy expenditure | Cannot compute individual cost/gain ratios |
| **Mate-finding attempts** | No sexual reproduction attempts recorded | Cannot tell if mate-finding is attempted or not |

---

## 9. What to Implement, In Order

### 1. Fix predation lethality (HIGH ROI, moderate effort)

Two changes:
- **Add pursuit steering to LocomotionV1** (mirrors LegacyImpulse pursuit scaffold)
- **Increase damage per attack** or **reduce health pools** so that 5-10 consecutive hits can kill

Expected outcome: First non-starvation deaths. Herbivore movement becomes risky. Creates spatial pressure.

### 2. Add recency-weighted reproduction gate (HIGH ROI, low effort)

Require N feeds in the last M ticks, not just lifetime. Start with: 5 feeds in the last 500 ticks.

Expected outcome: Forces sustained foraging for reproduction eligibility. Initial feast no longer qualifies for late reproduction.

### 3. Improve patch score signal (MEDIUM ROI, low effort)

When best_patch_score is negative, the bearing is still valid (points to "least bad" patch). But the creature has no way to know the score is negative. Options:
- Add a `best_patch_score` sensor (already in brain input but may not be exploited)
- Normalize scores to always have positive range
- Add a `food_gradient_bearing` that points toward increasing plant density regardless of absolute score

Expected outcome: Brain receives a clearer directional signal toward food.

### 4. Extend evolutionary timescale (MEDIUM ROI, no code change)

Run 10,000+ tick simulations. The brain hasn't had enough generations to discover foraging.

Expected outcome: More evolutionary iterations. Combined with tighter energy and recency gate, later generations may discover foraging.

---

## 10. The Causal Chain (Summary)

```
WHY OFF/INPUT_ONLY FAIL:

1. Patch sensors provide weak gradients (68-99% negative scores)
   ↓
2. Brain has not learned to use sensors (flat eat intent, anti-food movement)
   ↓ (because)
3. Selection pressure too weak (energy budget loose, feast masks failure)
   ↓ (combined with)
4. Predation is sub-lethal (damage too small, no pursuit steering)
   ↓ (results in)
5. Creatures wander randomly, burning 8x more energy than they gain
   ↓
6. Feeding is accidental (no directed foraging behavior)
   ↓
7. Reproduction gate is satisfied by feast-era feeding (not recent feeding)
   ↓
8. Offspring inherit position + energy but not foraging skill
   ↓
9. Gen-1 offspring mostly never feed (14-33%)
   ↓
10. Population slowly starves, patch overlap drops to 0%

WHY FULL_OVERRIDE PASSES:

1. Scaffold forces eat intent from 33% → 80%
2. Scaffold partially corrects movement (123° → 80° error)
3. 7x more feeds, 0.18x cost/gain ratio
4. BUT: crashes plant ecosystem (59% remaining)
5. AND: brain still hasn't learned (flat hunger modulation, only 31% food-aligned)

Full_override is a mechanical override, not learned behavior.
Removing it would immediately reproduce the off/input_only failure.
```
