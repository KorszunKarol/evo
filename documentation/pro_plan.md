According to the uploaded 2026-04-29 repo packet, the best next move is **not** a standalone feature. It is a system cluster: **Successional Patch Ecology + Spatial Strategy Pressure + Biodiversity/Causal Validation**. In candidate terms, implement **A + E first**, design **B with the same state**, include only the minimum **C hooks needed to measure mature offspring and lineage consequences**, and defer most of **D** until the resource base proves it can sustain multi-generation diversity.

# 1. What to implement first

Implement first:

**A. Resource depletion, recovery, and ecological succession**
This is the strongest causal substrate. It changes what the world *is*, not just what creatures choose. It can make overgrazing, abandonment, patch recovery, corpse blooms, plant defenses, water stress, and exploration/exploitation tradeoffs matter.

**E. Biodiversity and causal validation layer**
This must ship in the same passes as A. The packet already has telemetry infrastructure for typed events, tick snapshots, system timings, feeding ecology fields, lineage links, patch-memory events, movement metrics, reproduction funnels, and ecological selection summaries. The new ecology system should extend that system rather than create a side-channel analytics stack.

Design together:

**B. Home range, territoriality, and spatial strategy pressure**
Do not build explicit ownership or “territory components” yet. Build the patch dynamics, patch memory, trails, depletion/recovery, local density, danger, corpse nutrients, and reproduction context that make repeated use of space valuable or costly. Territoriality should emerge as a strategy over patch economics.

Add only as hooks now:

**C. Life-history evolution and reproductive strategy**
Do not start with full gestation, parental care, clutch semantics, or senescence tuning. First add the minimum needed for ecology to matter evolutionarily: birth patch, juvenile/maturity survival, offspring investment counters, lineage persistence, mature-offspring survival, and patch-quality-at-birth telemetry. The current reproduction system already has energy gates, cooldowns, density sensitivity, spatial mate search, lineage events, asexual fallback, and lifecycle gating, so the next layer should make ecological context measurable before expanding life history mechanics.

Defer:

**D. Multispecies escalation**
Do not add disease, parasites, mutualism, complex symbiosis, or a broad food-web model yet. Fold the safe part of D into A: plant defense/resource tradeoffs, herbivore specialization, predator danger deposits, scavenging/corpse nutrients, and niche competition. The repo already has trait-mediated herbivore feeding, plant species traits, toxicity, thorns, competition pressure, predator danger traces, and ecological selection hooks, so broad interaction escalation would be premature until patch succession proves long-run downstream effects.

# 2. What is subtly wrong or risky in the candidates

**A is right, but dangerous if implemented per-plant only.**
A naive implementation that gives every plant complex local state will be expensive, noisy, and hard to validate. The plant entities should remain edible/renderable affordances, while the deeper ecological state should live in a compact patch field. Plants should sample and modify patch state; patch state should own succession, depletion pressure, seed-bank pressure, nutrients, corpse pulses, and recovery lag.

**B is wrong if it becomes hard-coded territory.**
No ownership flags, no “defend my polygon” rule, no hardcoded migration behavior. Repeated space use should emerge from incentives: a patch remembers grazing, corpse nutrients, traffic, danger, local crowding, plant recovery stage, and reproductive outcomes. A lineage that revisits productive patches should win only if that behavior survives ablation.

**C is wrong if it becomes family narrative.**
The project does not need story-like parenting yet. It needs evolvable tradeoffs with measurable selection consequences. Start with maturation, juvenile vulnerability, energy investment, offspring survival, and lineage persistence. Birth counts alone are not enough; the packet explicitly warns that births can increase while plants crash or mature offspring do not improve.

**D is too broad now.**
Arms races, disease, parasites, and mutualism can easily create complexity without causal depth. The safer version is to strengthen existing plant-defense and resource-use tradeoffs. Toxicity, thorns, hardness, digestibility, water affinity, and regrowth efficiency are already present as plant traits; use them as the first coevolutionary surface.

**E is not optional and not merely reporting.**
The validation layer is part of the simulation feature. A patch succession system that cannot prove it changes movement, feeding, reproduction, lineage persistence, plant turnover, and trait distributions is not done.

# 3. Winning system cluster: Successional Patch Ecology

## Core idea

Add an **EcoPatchGrid**: a coarse, deterministic, cache-friendly spatial field that tracks resource state and ecological history. Plant entities continue to exist, but patch cells become the ecological substrate.

A creature does not just eat “a plant.” It eats from a plant species inside a patch with a current depletion state, regrowth history, local competition pressure, corpse nutrient pulse, water context, and successional stage. The same feeding act changes the future value of that patch. This creates real exploration/exploitation pressure.

## State variables

Use a fixed grid aligned with terrain/ecological memory, likely 4 m or 8 m cells. Keep hot state as SoA arrays, not `struct PatchState` arrays in the inner loop.

Hot arrays:

```cpp
struct EcoPatchGridHot {
    uint32_t width;
    uint32_t height;
    float cell_size;

    std::vector<float> nutrient_fast;
    std::vector<float> nutrient_slow;
    std::vector<float> moisture;

    std::vector<float> grazing_short;
    std::vector<float> grazing_long;
    std::vector<float> traffic;
    std::vector<float> danger;
    std::vector<float> corpse_nutrients;
    std::vector<float> disturbance;

    // K <= 8 to align with existing feeding-stat resource arrays.
    std::array<std::vector<float>, kPlantGuilds> biomass;
    std::array<std::vector<float>, kPlantGuilds> seed_bank;

    std::vector<float> creature_density;
    std::vector<float> recent_food_gain;
    std::vector<float> recent_births;
    std::vector<float> recent_deaths;

    std::vector<uint8_t> successional_stage;
    std::vector<uint8_t> dirty;
    std::vector<uint16_t> version;
};
```

Cold patch descriptors:

```cpp
struct EcoPatchDescriptor {
    uint8_t biome_id;
    uint8_t water_zone;
    float water_recharge;
    float nutrient_regen;
    float carrying_capacity;
    float slope_penalty;
    float shade_or_cover;
    uint32_t terrain_material_id;
};
```

Patch impact events:

```cpp
enum class PatchImpactKind : uint8_t {
    Visit,
    Graze,
    PlantDamage,
    PlantDepleted,
    Death,
    CorpseNutrientPulse,
    Birth,
    ReproductionAttempt,
    PredationDanger,
    SeedDispersal,
    Colonization
};

struct PatchImpact {
    uint64_t tick;
    uint32_t patch_id;
    PatchImpactKind kind;
    uint64_t source_stable_id;
    uint64_t target_stable_id;
    uint64_t lineage_id;
    uint8_t plant_species_id;
    uint8_t resource_guild;
    int32_t amount_milli;       // deterministic accumulation
    int32_t energy_milli;
    int32_t damage_milli;
};
```

Use fixed-point deltas for event accumulation where possible. Convert to float only after deterministic reduction.

## Update equations

Let patch `i`, plant guild `k`, timestep `dt`.

**Grazing memory**

```text
grazing_short_i(t+dt)
  = grazing_short_i(t) * exp(-dt / tau_g_short)
    + graze_deposit_i

grazing_long_i(t+dt)
  = grazing_long_i(t) * exp(-dt / tau_g_long)
    + graze_deposit_i * long_fraction
```

Short grazing creates immediate depletion pressure. Long grazing encodes chronic overuse.

**Corpse nutrient pulse**

```text
corpse_i(t+dt)
  = corpse_i(t) * exp(-dt / tau_corpse)
    + death_energy_i * corpse_return_rate
```

Corpse nutrients should not be instant free food. They mineralize through nutrients and seed-bank/growth multipliers.

**Nutrients**

```text
nutrient_fast_i(t+dt)
  = nutrient_fast_i
    + regen_i * dt
    + mineralization_rate * corpse_i * dt
    - uptake_i * dt
    - leaching_i * moisture_i * dt
    + diffusion_fast_i

nutrient_slow_i(t+dt)
  = nutrient_slow_i
    + slow_regen_i * dt
    + humification_rate * corpse_i * dt
    - slow_release_i * dt
    + diffusion_slow_i
```

**Moisture**

```text
moisture_i(t+dt)
  = moisture_i
    + water_recharge_i * dt
    - evap_i * dt
    - plant_water_use_i * dt
    + water_diffusion_i
```

WaterMap should feed recharge/zone context; do not build a second hydrology system yet.

**Guild biomass**

```text
total_biomass_i = sum_k biomass_i,k

growth_i,k =
    r_k
  * biomass_i,k
  * (1 - total_biomass_i / carrying_capacity_i)
  * f_nutrient(nutrient_fast_i, nutrient_slow_i, guild_k)
  * f_moisture(moisture_i, guild_k)
  * f_succession(stage_i, guild_k)
  * f_defense_cost(guild_k)
  * f_grazing_recovery(grazing_short_i, grazing_long_i, guild_k)
```

Then:

```text
biomass_i,k(t+dt)
  = clamp(
      biomass_i,k
      + growth_i,k * dt
      - consumed_i,k
      - disturbance_loss_i,k,
      0,
      guild_capacity_i,k
    )
```

**Seed bank and colonization**

```text
seed_bank_i,k(t+dt)
  = seed_bank_i,k * exp(-dt / tau_seed_k)
    + local_seed_input_i,k
    + dispersal_from_neighbors_i,k
    - establishment_i,k
```

Establishment probability:

```text
P_establish_i,k =
    base_establish_k
  * f_biome(i, k)
  * f_water_zone(i, k)
  * f_nutrient(i, k)
  * f_moisture(i, k)
  * f_disturbance(i, k)
  * f_competition(total_biomass_i)
```

**Successional stage**

Do not script cycles. Compute stage from continuous state:

```text
stage_i =
  argmax_s score_s(
      total_biomass_i,
      nutrient_slow_i,
      disturbance_i,
      grazing_long_i,
      moisture_i,
      dominant_guild_i
  )
```

Example stages: bare, pioneer, grass/forb, shrub/defended, mature mixed, degraded overgrazed, corpse bloom. These are labels for telemetry, rendering, and trait interactions; the dynamics remain continuous.

## Plant entity integration

Plant entities should remain in the ECS:

```cpp
PlantComponent {
    species_id;
    energy;
    max_energy;
    growth_rate;
    radius;
    seed_interval;
    seed_timer;
    time_since_depleted;
    cleanup_delay;
    alive;
};
```

But plant growth and seeding should sample patch coefficients:

```text
effective_growth =
    plant.growth_rate
  * scenario.plant_growth_scale
  * species.regrowth_efficiency
  * patch_growth_multiplier(patch_id, species)
  * soil_sample_multiplier
  * water_stress_multiplier
```

Feeding should write both plant energy deltas and patch impact events. Plant cleanup should not erase ecological consequences; depleted plants should leave grazing pressure, disturbance, and sometimes seed-bank/corpse/litter effects.

## Creature perception links

Expose patch information as **signals**, not commands:

```text
local_patch_food_by_guild[compressed]
local_grazing_short
local_grazing_long
local_corpse_nutrients
local_danger
local_traffic
local_moisture
local_recovery_gradient
local_competition_pressure
bearing_to_best_visible_patch_signal
distance_to_best_visible_patch_signal
```

These should enter existing perception/brain inputs through compact normalized channels. Do not add hardcoded “move to best patch” behavior as the default. Diagnostic scaffolds are acceptable only as shadow/positive-control modes and must be logged separately.

## Genome and trait links

Reuse existing ecological traits first:

```text
reach
bite_force
gut_efficiency
detox_capacity
armor
water_mobility
movement_efficiency
sensory_acuity
niche_width
```

The existing feeding model already uses sigmoid access and soft penalties from plant traits, with local same-niche competition pressure. That is exactly the right foundation.

Add heritable coefficients only after the patch field is telemetry-visible:

```cpp
struct PatchStrategyTraitsComponent {
    float patch_memory_sensitivity;
    float grazing_avoidance_bias;
    float corpse_bloom_attraction;
    float danger_avoidance_bias;
    float traffic_following_bias;
    float recovery_gradient_sensitivity;
    float resource_selectivity;
    float juvenile_resource_need;
    float offspring_investment_bias;
};
```

Do not let these traits directly grant fitness. They should affect sensory weighting, cost tolerance, and strategy tendencies; downstream survival and reproduction decide whether they matter.

## Feeding consequences

A herbivore feeding event should now affect:

```text
plant.energy
patch.biomass[guild]
patch.grazing_short
patch.grazing_long
patch.disturbance
patch.recent_food_gain
creature.ecology_signature
creature.ecological_fitness_ledger
feeding telemetry payload
```

Predation should affect:

```text
prey.health
prey.energy
predator.energy
patch.danger
patch.corpse_nutrients if death
threat/memory components
death telemetry payload
```

The repo already deposits danger memory from predation and couples corpse/grazing memory into plant growth. The patch system should generalize that into a first-class resource field rather than leaving it as an auxiliary trace.

## Reproduction consequences

Reproduction should not be made “patch-scripted,” but patch context should be recorded and optionally used through existing gates.

Add to spawn/lineage/reproduction telemetry:

```text
birth_patch_id
parent_patch_id
patch_stage_at_birth
patch_food_density_at_birth
patch_grazing_at_birth
patch_danger_at_birth
local_creature_density_at_birth
lineage_id
founder_lineage
generation
offspring_investment_energy
```

Add lifecycle monitor:

```text
offspring_survived_to_maturity
age_at_maturity
energy_at_maturity
patch_entropy_before_maturity
resource_entropy_before_maturity
parent_patch_quality
```

Later, if validated, patch quality can affect juvenile growth or offspring viability indirectly via food availability and crowding. Avoid direct “good patch gives survival bonus.”

# 4. Alternative architecture designs

## Option 1: Entity-centric enhanced plant ecology

Every plant gets richer state: local depletion, recovery timer, soil interaction, seed-bank, toxins, individual regrowth lag, succession marker.

**Pros**

* Smallest conceptual migration.
* Easy to use existing `PlantComponent`.
* Easy to visualize individual plants.

**Cons**

* Expensive at high plant counts.
* Succession becomes noisy and local, not landscape-scale.
* Harder to validate patch turnover and resource regions.
* More ECS iteration and per-entity state churn.
* Poor fit for spatial strategy and home-range metrics.

## Option 2: Field-primary patch ecology

The patch grid owns biomass, seed-bank, nutrients, grazing, disturbance, corpse pulses, and succession. Plant entities are generated visual/feeding affordances sampled from the field.

**Pros**

* Best performance and cache locality.
* Strongest mathematical structure.
* Easy to aggregate telemetry by patch.
* Natural fit for matched-seed causal tests.
* Makes home range and patch strategy measurable.

**Cons**

* Bigger migration.
* Needs careful sync between plant entities and patch biomass.
* Risk of making plants feel less individual unless renderer/inspection handles it well.

## Option 3: Hybrid field-primary with entity affordances

Patch grid owns slow ecological state; plant entities remain the fast edible/renderable objects. Feeding mutates plant entities immediately and emits deterministic patch impacts. Patch updates affect future plant growth, seed success, and local resource composition.

**Choose this.**

It gives most of the depth/performance benefits of option 2 while minimizing migration risk. ECS plants remain compatible with existing feeding, spatial indexes, Godot snapshots, and telemetry. Patch fields give the world memory, succession, and validation structure.

# 5. Deterministic scheduling

Current pipeline stages include WorldUpdate, ResolveWorld, RefreshDerivedState, Decide, ResolveEcology, Physics, population phases, and Accounting. Spatial indexes are rebuilt before vision and ecology-critical systems, which is good for this design.

Recommended schedule:

```text
WorldUpdate
  SoilSystem
  PatchResourceSystem
  PatchSuccessionSystem, bucketed
  PlantGrowthSystem

ResolveWorld
  PlantSeedingSystem
  PlantCleanupSystem

RefreshDerivedState
  DerivedStateRefreshSystem
  VisionSystem / patch perception sampling

Decide
  LifecycleUpdateSystem
  BrainInferenceSystem

ResolveEcology
  MotorSystem
  FeedingSystem        -> emits PatchImpact events
  MetabolismSystem     -> emits death/corpse PatchImpact events
  ReproductionSystem   -> emits birth/reproduction PatchImpact events

CommitEcology
  PatchImpactResolveSystem

Physics
  PhysicsSystem

Accounting
  DerivedStateRefreshSystem
  SpeciesIndexSystem
  FitnessUpdateSystem
  PatchTelemetrySystem or TelemetrySystem extension
  PatchQualityMonitor
  StatsSystem
  AdaptiveControlSystem
  TelemetrySystem
```

The key is that feeding, death, and reproduction produce **events**, not immediate unordered patch mutations. `PatchImpactResolveSystem` sorts and merges them deterministically.

Deterministic merge order:

```text
sort by:
  tick
  patch_id
  impact_kind
  source_stable_id
  target_stable_id
  plant_species_id
  local_sequence
```

Floating-point rule:

```text
event deltas: fixed-point integers
patch state update: fixed deterministic loop order
parallel workers: write disjoint output arrays
commit: stable serial or fixed-range deterministic merge
```

# 6. Performance design

## Hot/cold split

Hot patch state:

```text
nutrient_fast
nutrient_slow
moisture
grazing_short
grazing_long
corpse_nutrients
danger
traffic
disturbance
biomass[guild]
seed_bank[guild]
dirty/version/stage
```

Cold patch metadata:

```text
biome
water zone
terrain material
debug labels
scenario coefficients
visual overlay color
```

Creature and plant hot data should continue moving toward compact working sets. The packet already identifies data-oriented working sets, temporal bucketing, deterministic job output, and stable commits as the right direction for hot systems.

## Complexity

Let:

```text
P = patch count
A = active/dirty patch count
K = plant guild count, target <= 8
E = patch impact events this tick
C = creature count
L = local plant candidates per herbivore
```

Expected costs:

```text
Patch decay/update:       O(A * K)
Patch diffusion:          O(A * neighbors) or bucketed O(P / interval)
Patch event merge:        O(E log E), usually E small; later radix/counting by patch_id
Plant growth:             O(plant_count), with O(1) patch lookup
Feeding:                  O(C * L + local competition), using spatial indexes
Telemetry snapshots:      O(sampled_patches), not O(P) every tick
```

## Cadence

Recommended defaults:

```text
Patch impact resolve: every tick
Patch decay: every tick for dirty patches
Nutrient/moisture diffusion: every 4-8 ticks, bucketed by patch_id
Succession classification: every 32-64 ticks
Patch telemetry summaries: every 256 or 300 ticks
Patch snapshots: sampled, stratified by activity and stage
Full patch snapshot: validation only, every 1024-1800 ticks
```

## Dirty regions

Maintain:

```cpp
std::vector<uint32_t> dirty_patch_indices;
std::vector<uint32_t> active_patch_indices;
BitSet dirty_bit;
BitSet active_bit;
```

A patch becomes dirty when:

```text
feeding occurs
death/corpse deposit occurs
birth/reproduction event occurs
plant depleted or seeded
biomass crosses threshold
neighbor diffusion reaches it
water/soil context changes materially
```

For diffusion, mark four/eight neighbors dirty deterministically.

## Memory layout

Use contiguous vectors and fixed guild arrays:

```cpp
std::array<std::vector<float>, 8> biomass_by_guild;
```

Avoid:

```text
std::vector<std::vector<entt::entity>> in hot patch loops
unordered_map in sim-affecting updates
allocations inside feeding/patch update loops
virtual dispatch per patch
per-patch heap objects
```

## Parallelism

Safe parallel jobs:

```text
patch decay/update by fixed patch ranges
diffusion from current[] to next[] buffers
per-creature patch perception sampling
plant growth coefficient precomputation
telemetry summary over fixed ranges
```

Unsafe unless carefully staged:

```text
parallel feeding mutating plant/patch state directly
parallel reproduction mutating genome storage
parallel event accumulation into shared floats
unordered reductions affecting simulation
```

# 7. Exact telemetry additions

The packet already has `runs`, `ticks`, `system_timings`, `events`, `entity_snapshots`, brain traces, prediction samples, option events, patch memory events, feeding events, lineage events, movement metrics, reproduction funnel, anomaly rows, and water ecology fields. Extend those with patch ecology tables and payload fields.

## New table: `patch_snapshots`

One row per sampled patch per window.

Fields:

```text
run_id
tick
window_id
patch_id
ix
iz
biome_id
water_zone
successional_stage
nutrient_fast
nutrient_slow
moisture
grazing_short
grazing_long
traffic
danger
corpse_nutrients
disturbance
total_biomass
biomass_g0 ... biomass_g7
seed_bank_g0 ... seed_bank_g7
plant_count
creature_density
recent_visits
recent_food_gain
recent_births
recent_deaths
patch_carrying_capacity
patch_version
```

Sampling policy:

```text
Always include:
  top N grazed patches
  top N corpse patches
  top N birth patches
  top N depleted patches
  stratified random patches by stage
  a fixed deterministic sentinel patch set

Validation mode:
  full patch dump every 1024 or 1800 ticks
```

## New table or event type: `patch_events`

Fields:

```text
tick
patch_id
event_type
source_entity_id
source_stable_id
target_entity_id
target_stable_id
lineage_id
founder_lineage
generation
plant_species_id
resource_guild
amount
energy_delta
damage_delta
pre_stage
post_stage
pre_total_biomass
post_total_biomass
pre_grazing
post_grazing
pre_corpse
post_corpse
```

Event types:

```text
PATCH_GRAZED
PATCH_DEPLETED
PATCH_RECOVERED
PATCH_COLONIZED
PATCH_STAGE_TRANSITION
PATCH_CORPSE_PULSE
PATCH_BIRTH_SITE
PATCH_DEATH_SITE
PATCH_DANGER_DEPOSIT
PATCH_TRAFFIC_DEPOSIT
PATCH_SEED_DISPERSAL
```

## Add to feeding event payload

The current feeding payload already includes plant species, feeding access, local competition, toxin damage, and thorn damage. Add:

```text
patch_id
patch_stage
resource_guild
pre_patch_total_biomass
post_patch_total_biomass
pre_patch_grazing_short
pre_patch_grazing_long
pre_patch_corpse
pre_patch_danger
patch_food_density
patch_recovery_score
distance_from_birth_patch
distance_from_last_feed_patch
```

## Add to `entity_snapshots`

For creatures:

```text
current_patch_id
birth_patch_id
dominant_patch_id_window
patch_use_entropy_300
patch_use_entropy_1800
resource_use_entropy_300
resource_use_entropy_1800
food_gain_per_meter_300
movement_cost_per_food_300
depleted_patch_revisit_rate
recovered_patch_revisit_rate
danger_patch_entry_rate
corpse_bloom_entry_rate
offspring_survived_to_maturity
mature_offspring_count
```

For plants:

```text
patch_id
resource_guild
patch_stage
patch_grazing_short
patch_grazing_long
patch_moisture
patch_nutrient_fast
patch_corpse
local_biomass_same_guild
local_biomass_total
```

## Add to `lineage_link` / lineage summaries

The existing telemetry emits lineage links and genome traits. Add generation/founder fields and patch context:

```text
child_genome_id
parent_a_genome_id
parent_b_genome_id
asexual
lineage_id
founder_lineage
generation
birth_patch_id
parent_a_patch_id
parent_b_patch_id
birth_patch_stage
birth_patch_food_density
birth_patch_danger
birth_patch_grazing
offspring_investment_energy
```

## New derived report: `patch_ecology_report`

For each run and matched-seed pair:

```text
final_population
births
mature_offspring
offspring_maturity_rate
lineage_persistence
effective_founder_count
top_founder_share
plant_biomass_final
plant_biomass_min
plant_crash_tick
patch_use_entropy
resource_use_entropy
patch_turnover_rate
successional_stage_entropy
grazing_to_depletion_lag_correlation
corpse_to_regrowth_lag_correlation
depletion_to_patch_exit_lag_correlation
recovery_to_patch_revisit_lag_correlation
births_per_biomass_lost
mature_offspring_per_biomass_lost
food_gain_per_meter
movement_cost_per_food
rescue_count
cull_count
system_timing_p95/p99
```

# 8. Metrics that distinguish real depth from activity

## Patch-use entropy

```text
p_i = food_energy_consumed_in_patch_i / total_food_energy_consumed
H_patch = -sum_i p_i log(p_i) / log(active_patch_count)
```

Why it can be gamed: random wandering can increase entropy.

Pair it with:

```text
food_gain_per_meter
mature_offspring_per_biomass_lost
lagged recovery-to-revisit correlation
```

## Resource-use entropy

```text
p_k = energy_consumed_from_resource_guild_k / total_consumed_energy
H_resource = -sum_k p_k log(p_k) / log(K_active)
```

Why it can be gamed: eating tiny amounts of every resource.

Pair it with:

```text
net_energy_by_resource_guild
mature_offspring_by_resource_guild
trait-resource covariance
```

## Patch turnover

```text
top_patch_set_t = top 20% patches by biomass or feeding value
turnover = 1 - Jaccard(top_patch_set_t, top_patch_set_t+window)
```

Why it matters: succession should move ecological opportunity through space.

Pair it with:

```text
creature centroid shift
patch revisit timing
birth-site shift
```

## Lagged causal checks

Required lag relationships:

```text
grazing at t         -> lower biomass / higher depletion at t + W
corpse nutrients at t -> higher regrowth / colonization at t + W
depletion at t       -> increased patch exits at t + W
recovery at t        -> increased revisits at t + W
danger at t          -> avoidance or higher mortality at t + W
```

This catches “telemetry-only ecology,” where fields change but behavior does not.

## Mature offspring, not births

Track:

```text
births
offspring_survived_to_maturity
mature_offspring_per_birth
mature_offspring_per_biomass_lost
mature_offspring_per_parent_energy_spent
```

Births alone can reward overexploitation. Mature offspring survival ties ecology to selection.

## Lineage persistence

Track:

```text
effective_founder_count
top_founder_share
lineages_with_mature_descendants
mean_generation
generation_entropy
lineage_half_life_ticks
```

This catches monoculture and single exploit dominance.

## Trait-resource covariance

For each window:

```text
cov(detox_capacity, toxic_resource_energy_gain)
cov(reach, tall/hard_resource_energy_gain)
cov(water_mobility, aquatic/shore_resource_energy_gain)
cov(niche_width, resource_entropy)
cov(memory_sensitivity, recovered_patch_revisit_success)
cov(movement_efficiency, food_gain_per_meter)
```

A real ecological system should create repeatable trait-performance relationships under the right scenario.

# 9. Degeneracy alarms

Add these as monitor checks that emit `ANOMALY` rows and fail validation reports.

## One-action policy collapse

Alarm when:

```text
eat/attack/rest/move action entropy < 0.25
and dominant action fraction > 0.85
for >= 3 consecutive windows
while population is nontrivial
```

Pair with raw/post-scaffold brain output comparisons where scaffolds are enabled.

## Everyone camping one resource

Alarm when:

```text
top_5_patches_consumption_share > 0.60
or top_1_patch_birth_share > 0.35
for >= 2 windows
and patch_use_entropy < 0.35
```

Not always bad in a tiny test, but a default ecology should not collapse into permanent camping.

## Runaway plant monoculture

Alarm when:

```text
top_plant_guild_biomass_share > 0.85
and resource_use_entropy < 0.20
for >= 2 medium windows
```

Pair with plant biomass crash detection.

## Founder monoculture

Alarm when:

```text
top_founder_share_mature_population > 0.70
after generation >= 3
```

Unless the scenario is explicitly a selective sweep test.

## Movement without payoff

Alarm when:

```text
movement_distance_window increases > 25%
but food_gain_per_meter does not improve
and mature_offspring does not improve
```

This catches visually plausible roaming that is not adaptive.

## Reproduction without mature offspring

Alarm when:

```text
births increase > 20%
but mature_offspring_per_birth drops > 20%
or offspring_survival_to_maturity < 0.20
```

## Event-count fallacy

Alarm when:

```text
patch_events_per_tick increases
but lagged grazing->depletion correlation,
corpse->regrowth correlation,
and depletion->movement response are all weak
```

A busy ecology is not necessarily a causal ecology.

## Plant crash exploit

Alarm when:

```text
total_plant_biomass_final < 0.30 * carrying_capacity_total
or plant_count_final < configured collapse threshold
```

Pair with:

```text
births_per_biomass_lost
mature_offspring_per_biomass_lost
time_to_collapse
```

## Memory saturation

Alarm when:

```text
active_patch_fraction > 0.75 and hotspot_p95_mean_ratio < 1.25
```

Also alarm for the opposite:

```text
active_patch_fraction < 0.05 in a memory-favorable microcosm
```

Saturation means memory is no longer local; too sparse means creatures cannot use it.

## Scaffold dependence

Alarm when:

```text
effect exists only with foraging_override or direct patch steering
and disappears when raw brain control receives the same sensory inputs
```

The packet already notes that full override paths should not be mistaken for emergent cognition.

# 10. Headless validation gates before default runtime

## Gate 0: deterministic and performance smoke

Run:

```text
5 seeds
1800 ticks
patch_succession_microcosm
telemetry profile: lean + patch summaries
```

Pass:

```text
same seed replay produces identical final hash
patch event counts identical
patch snapshots identical excluding wall-time
no NaN/Inf patch values
patch update p95 <= 0.5 ms
patch impact resolve p95 <= 0.3 ms
feeding p95 regression <= 15%
```

## Gate 1: causal patch mechanics

Run:

```text
5 seeds
3600 ticks
patch_overgraze_recover_microcosm
```

Required:

```text
grazing -> biomass decline lag correlation positive in >= 4/5 seeds
corpse -> regrowth/colonization lag correlation positive in >= 4/5 seeds
abandonment -> recovery detectable in >= 4/5 seeds
overgrazed patches have lower near-future feeding return than recovered patches
```

Fail if:

```text
plant crash in >= 3/5 seeds
or no stage transitions occur
or all patches converge to same state
```

## Gate 2: behavior precursor before reproduction divergence

Run matched seeds:

```text
patch ecology ON
patch ecology shadow/no-effect
same terrain
same initial creatures/plants
5 seeds
7200 ticks
```

Pass:

```text
patch exit/revisit metrics diverge by tick 1800 in >= 4/5 seeds
feeding distribution by patch/resource diverges by tick 3600 in >= 4/5 seeds
mature offspring or lineage persistence improves by tick 7200 in >= 4/5 seeds
```

This prevents claiming success from late stochastic population drift.

## Gate 3: biodiversity and sustainability

Run:

```text
10 seeds
7200 ticks minimum
14400 ticks preferred for promotion
patch_mosaic_validation
```

Pass bands:

```text
resource_use_entropy +15% over baseline median
patch_use_entropy within healthy band: 0.35 to 0.85
mature_offspring_per_birth not worse than baseline by > 10%
mature_offspring_per_biomass_lost +10% in >= 6/10 seeds
effective_founder_count not worse than baseline
top_founder_share < 0.70 by generation 3+
plant_biomass_final > 0.35 carrying capacity in >= 8/10 seeds
no rescue/cull dependence for success
```

## Gate 4: negative controls

Uniform world:

```text
uniform_resource_negative_control
5 seeds
3600-7200 ticks
```

Expected:

```text
patch ecology should not create a large fake advantage
birth/mature offspring delta within +/- 10%
patch strategy metrics low or neutral
```

Randomized patch labels:

```text
same resources, scrambled patch telemetry labels
```

Expected:

```text
causal correlations disappear
behavior/outcome should follow actual resources, not labels
```

## Gate 5: ablations

Run matched seeds:

```text
full_patch_ecology
no_depletion
no_recovery_lag
no_succession_stage
no_corpse_nutrients
no_patch_sensors
no_personal_patch_memory
no_plant_defense_costs
no_reproduction_density_gate
```

Expected causal signatures:

```text
no_depletion:
  camping increases, patch turnover decreases

no_recovery_lag:
  exploration pressure decreases

no_succession_stage:
  plant/resource turnover decreases

no_corpse_nutrients:
  death-site bloom/revisit effect disappears

no_patch_sensors:
  behavior precursor weakens before offspring outcomes weaken

no_personal_patch_memory:
  revisit timing and recovered-patch use decline

no_plant_defense_costs:
  trait-resource covariance weakens
```

# 11. Implementation passes

## Pass 1: patch field, impact buffer, and telemetry shadow mode

Likely files:

```text
sim/include/evolution/sim/environment/patch_ecology.h
sim/src/environment/patch_ecology.cpp
sim/include/evolution/sim/environment/patch_ecology_system.h
sim/src/environment/patch_ecology_system.cpp
sim/include/evolution/sim/environment/patch_impact_buffer.h
sim/src/environment/patch_impact_buffer.cpp
sim/include/evolution/sim/simulation_world.h
sim/src/simulation_world.cpp
sim/include/evolution/sim/scenario.h
sim/src/scenario.cpp
sim/include/evolution/sim/telemetry_system.h
sim/src/telemetry/telemetry_system.cpp
CMakeLists.txt
```

Contracts:

```cpp
class EcoPatchGrid {
public:
    PatchId patch_at(Vec3 position) const noexcept;
    PatchSample sample(Vec3 position) const noexcept;
    PatchGrowthFactors growth_factors(PatchId, uint8_t plant_species_id) const noexcept;
    void apply_impacts_deterministic(std::span<const PatchImpact> impacts);
    void update_resources(double dt, TickBucket bucket);
};
```

Modify:

```text
FeedingSystem:
  emit PatchImpact::Graze / PlantDepleted
  add patch_id to feeding payload

MetabolismSystem / death path:
  emit PatchImpact::Death / CorpseNutrientPulse

ReproductionSystem:
  add birth patch telemetry
  do not yet change reproduction outcome

TelemetrySystem:
  add patch snapshot/event support
```

Tests:

```text
PatchGrid.DeterministicSameSeed
PatchGrid.EventMergeOrderIndependentInputOrder
PatchGrid.GrazingReducesBiomass
PatchGrid.CorpsePulseIncreasesFutureNutrient
PatchTelemetry.WritesPatchSnapshots
FeedingTelemetry.IncludesPatchContext
```

Pass 1 should default to **shadow mode**: collect patch state and telemetry but only lightly influence plant growth, or influence disabled by config. This makes it reviewable.

## Pass 2: active plant growth, seeding, depletion, and succession

Modify:

```text
sim/src/environment/plant_systems.cpp
sim/src/environment/feeding_system.cpp
sim/src/environment/environment_bootstrap.cpp
sim/src/scenario.cpp
analysis/telemetry/evolution_telemetry/
```

Add:

```text
PatchResourceSystem
PatchSuccessionSystem
PatchQualityMonitor
patch_succession_microcosm preset
patch_mosaic_validation preset
uniform_resource_negative_control preset
overgraze_recovery_control preset
```

Behavior changes:

```text
PlantGrowthSystem samples patch growth factors.
PlantSeedingSystem uses seed_bank and colonization probability.
PlantCleanupSystem leaves depletion/disturbance effects.
FeedingSystem reduces patch biomass by resource guild.
Corpse/death events feed delayed nutrient recovery.
```

Tests:

```text
PlantGrowth.PatchNutrientMultiplierChangesGrowth
PlantSeeding.SeedBankControlsColonization
PatchSuccession.StageTransitionsFromStateNotScript
PatchEcology.MassBoundsNoNegativeBiomass
Scenario.PatchMicrocosmDeterministic
```

## Pass 3: strategy sensors, heritable coefficients, and quality gates

Modify:

```text
sim/include/evolution/sim/components.h
sim/src/genetics/phenotype_builder.cpp
sim/src/genetics/derived_traits.cpp
sim/src/perception/vision_system.cpp
sim/src/brain_inference_system.cpp
sim/src/fitness_update_system.cpp
sim/src/evolution_pressure_system.cpp
analysis/telemetry/evolution_telemetry/reports/patch_ecology.py
analysis/telemetry/evolution_telemetry/quality_gates.py
```

Add:

```text
PatchStrategyTraitsComponent
PatchSenseComponent or patch channels in perception cache
lineage_patch_use summaries
matched-seed patch validation runner
```

Pass condition:

```text
full validation gates pass
degeneracy alarms quiet or explained
system timings within budget
same-seed determinism preserved
```

# 12. What not to build yet

Do not build these yet:

```text
explicit territory ownership polygons
hardcoded territorial defense behaviors
disease/parasites
mutualism/symbiosis networks
full gestation and parenting
complex seasonal climate
detailed hydrology/weather simulation
per-plant genetics
microbial soil chemistry
large food-web editor
plastic within-lifetime learning as default
GPU simulation
Godot-side ecology mutation tools that bypass sim commands
```

Each sounds exciting, but each can create spectacle without proving causal ecological depth. The core missing substrate is still: **resources change under use, recovery has memory, spatial strategy matters, and those effects survive matched-seed validation into mature offspring and lineage persistence.**

# Final recommendation

Build **Successional Patch Ecology** as the next major system cluster:

```text
A: yes, first and central
E: yes, same passes, mandatory
B: yes, designed through the same patch state, not as ownership
C: minimal maturity/lineage hooks now, deeper life history later
D: only plant defense/resource tradeoff now, broader escalation later
```

Promotion to default runtime should require not just more births, but this causal chain:

```text
patch use changes resource state
resource state changes movement/feeding decisions
movement/feeding changes energy and risk
energy/risk changes mature offspring survival
mature offspring changes lineage persistence and trait distributions
the effect survives ablation and does not collapse the plant/resource base
```

That is the highest-leverage path toward a deep, performant, deterministic, evolvable ecology rather than a visually busy sandbox.
