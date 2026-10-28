# Data Contracts: Genetics Module

## Overview

This document defines data contracts for the genetics module - how genomes flow between storage, phenotype building, perception caching, brain inference, decision buffering, and reproduction systems.

## Contract Types

### 1. Genome Storage Contracts

Define how genomes are stored, retrieved, and identified.

### 2. Phenotype Building Contracts

Define how genomes are transformed into ECS entities.

### 3. PerceptionCache Contracts

Define how perceptual snapshots are populated and consumed for brain inference.

### 4. DecisionBuffer Contracts

Define how brain outputs are buffered and consumed by downstream systems.

### 5. Brain Inference Contracts

Define how brain genomes are evaluated and produce actuation commands.

### 6. Reproduction Contracts

Define how genomes are mutated, crossed over, and assigned to offspring.

---

## Genome Storage Contracts

### GenomeStorage ↔ Systems

**Read Contract**:
- **Readers**: PhenotypeBuilder, BrainInferenceSystem, ReproductionSystem
- **Method**: `storage.get(id)`
- **Returns**: `const Genome*` (immutable pointer)
- **Lifetime**: Valid until storage mutates (insert/erase)
- **Thread Safety**: Not thread-safe (storage must be synchronized externally)

**Write Contract**:
- **Writers**: GenomeStorage (via `create_random`, `insert`)
- **Method**: `storage.insert(genome_obj)` or `storage.create_random(seed)`
- **Returns**: `GenomeId` (content hash)
- **Side Effects**: Adds genome to storage, updates insertion order
- **Thread Safety**: Not thread-safe

**ID Contract**:
- **Computation**: Content hash (FNV-1a) of serialized buffer (excluding id field)
- **Stability**: Same content → same ID (deterministic)
- **Uniqueness**: Different content → different ID (with high probability)
- **Immutable**: ID computed from content, not assigned

**Data Format**:
```cpp
using GenomeId = std::uint64_t;

const evolution::genome::Genome* genome = storage.get(id);
```

**Guarantees**:
- Genome IDs are stable (content hash)
- Genome pointers remain valid until storage mutates
- Insertion preserves deterministic ordering

---

## Phenotype Building Contracts

### PhenotypeBuilder ↔ Registry

**Read Contract**:
- **Readers**: PhenotypeBuilder (reads genome from storage)
- **Read Fields**: Genome body, brain, metadata
- **Read Frequency**: Once per entity creation
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: PhenotypeBuilder
- **Write Components**: TransformComponent, KinematicsComponent, ColliderComponent, MetabolismComponent, BrainComponent, ActuationComponent, GenomeHandleComponent, ReproductionComponent, LifecycleComponent, HeadingComponent, VisionComponent, MemoryComponent, ContactSenseComponent, HealthComponent, FeedingIntent, DietComponent, CombatComponent, PursuitComponent, ThreatComponent, FitnessComponent
- **Write Frequency**: Once per entity creation
- **Thread Safety**: Not thread-safe
- **Validation**: Builder validates genome data, returns error on failure

**Component Creation Contract**:
1. **Required Components**: All components created atomically (or error returned)
2. **Existing Components**: Overridden with genome-driven values
3. **Determinism**: Same genome → same component values
4. **Validation**: Body size bounds, mass density, brain structure validated

**Build Signature**:
```cpp
static PhenotypeBuildResult build(
    GenomeId id,
    entt::registry& registry,
    entt::entity entity,
    const GenomeStorage& storage,
    const SimulationWorld* world = nullptr) noexcept;
```

**Data Flow**:
```
GenomeStorage::get(id) → const Genome*
    ↓
PhenotypeBuilder::build(id, registry, entity, storage, world)
    ↓
registry.emplace<TransformComponent>(entity, ...)
registry.emplace<KinematicsComponent>(entity, ...)
registry.emplace<ColliderComponent>(entity, ...)
... (all components)
```

**World Access Contract**:
- PhenotypeBuilder receives an optional `SimulationWorld*` parameter
- When provided, it can query terrain, soil grid, and spatial indexes for initial placement
- When `nullptr`, components use default values without world-dependent initialization

**Guarantees**:
- All required components created (or error returned)
- Component values deterministic (same genome → same components)
- No partial updates (all-or-nothing)

---

## PerceptionCache Contracts

### VisionSystem + DerivedStateRefreshSystem → PerceptionCache

**Write Contract**:
- **Writers**: VisionSystem, DerivedStateRefreshSystem
- **Write Method**: `context.perception().get_or_create(entity)`
- **Write Target**: `PerceptionSnapshot` per entity
- **Write Frequency**: Every tick, before BrainInferenceSystem runs
- **Thread Safety**: Not thread-safe

**PerceptionSnapshot Structure**:
```cpp
struct PerceptionSnapshot {
    Vec3 heading_forward;
    std::array<VisionRaySample, 64> vision_rays;
    std::array<double, 64 * 3> vision_buffer;
    std::uint32_t active_ray_count;
    double contact_count_norm;
    Vec3 contact_normal_sum;
    double contact_force_norm;
    bool threat_present;
    Vec3 threat_direction;
    entt::entity pursuit_target;
    double pursuit_proximity;
    double pursuit_bearing;
    double nearest_plant_bearing_rel;
    double nearest_plant_dist_norm;
    double plant_ray_fraction;
    double nearest_prey_bearing_rel;
    double nearest_prey_dist_norm;
    double prey_ray_fraction;
};
```

**Populator Responsibilities**:
- **VisionSystem**: Populates `vision_rays`, `vision_buffer`, `active_ray_count`, `heading_forward`, and aggregate features (`nearest_plant_bearing_rel`, `nearest_plant_dist_norm`, `plant_ray_fraction`, `nearest_prey_bearing_rel`, `nearest_prey_dist_norm`, `prey_ray_fraction`)
- **DerivedStateRefreshSystem**: Populates contact data (`contact_count_norm`, `contact_normal_sum`, `contact_force_norm`), threat data (`threat_present`, `threat_direction`), and pursuit data (`pursuit_target`, `pursuit_proximity`, `pursuit_bearing`)

**PerceptionCache Lifecycle**:
1. `SimulationContext::prepare_caches()` resizes internal storage to registry capacity
2. Systems populate snapshots via `get_or_create(entity)`
3. BrainInferenceSystem reads via `try_get(entity)` (returns `nullptr` if no snapshot)
4. Cache persists across ticks (overwritten each tick)

**Guarantees**:
- `try_get()` returns `nullptr` for entities without a populated snapshot
- Index-based lookup is O(1) (entity index used as array offset)
- Vision buffer contains packed triples `[distance_norm, hit_type_norm, hit_energy]` per ray

---

## DecisionBuffer Contracts

### BrainInferenceSystem → DecisionBuffer

**Write Contract**:
- **Writers**: BrainInferenceSystem
- **Write Method**: `context.decisions().get_or_create(entity)`
- **Write Target**: `DecisionSnapshot` per entity
- **Write Frequency**: Every tick that brain evaluation fires (when `accumulator >= update_interval`)
- **Thread Safety**: Not thread-safe

**DecisionSnapshot Structure**:
```cpp
struct DecisionSnapshot {
    double impulse_x;
    double impulse_z;
    bool jump;
    bool eat;
    bool attack;
    bool fresh_this_tick;
};
```

**Field Semantics**:
- `impulse_x`: Planar movement impulse along world X axis, clamped `[-1, 1]`
- `impulse_z`: Planar movement impulse along world Z axis, clamped `[-1, 1]`
- `jump`: Whether a vertical jump impulse should fire (threshold `> 0.5`)
- `eat`: Whether the entity requests feeding from nearby plants/prey (threshold `> 0.5`)
- `attack`: Whether the entity requests attacking nearby prey (threshold `> 0.5`, carnivores only)
- `fresh_this_tick`: `true` when set this tick; `false` after `mark_all_stale()` or initialization

### DecisionBuffer ↔ MotorSystem

**Read Contract**:
- **Readers**: MotorSystem
- **Read Method**: `context.decisions().try_get(entity)` or `try_get_mut(entity)`
- **Read Fields**: `impulse_x`, `impulse_z`, `jump`, `fresh_this_tick`
- **Read Frequency**: Every tick, after BrainInferenceSystem
- **Behavior**: Only applies forces when `fresh_this_tick == true`

### DecisionBuffer ↔ FeedingSystem

**Read Contract**:
- **Readers**: FeedingSystem
- **Read Method**: `context.decisions().try_get(entity)`
- **Read Fields**: `eat`, `attack`, `fresh_this_tick`
- **Read Frequency**: Every tick, after BrainInferenceSystem
- **Behavior**: When `fresh_this_tick == true`, uses `decision.eat` and `decision.attack` instead of `FeedingIntent.request_eat`
- **Fallback**: When `fresh_this_tick == false`, falls back to `FeedingIntent.request_eat`

**DecisionBuffer Lifecycle**:
1. `SimulationContext::prepare_caches()` resizes internal storage to registry capacity
2. BrainInferenceSystem writes via `get_or_create(entity)`, sets `fresh_this_tick = true`
3. MotorSystem reads and applies forces; writes back to `ActuationComponent` for backward compat
4. FeedingSystem reads to determine eat/attack intent
5. `mark_all_stale()` called at tick boundary to reset `fresh_this_tick`

**Dual-Write Contract**:
- BrainInferenceSystem writes to both `DecisionBuffer` and `ActuationComponent`
- `ActuationComponent` write is for backward compatibility and debug inspection
- Downstream systems should prefer `DecisionBuffer` for fresh decision reads

**Guarantees**:
- `try_get()` returns `nullptr` for entities without decisions
- Index-based lookup is O(1)
- Stale decisions (`fresh_this_tick == false`) are distinguishable from fresh ones

---

## Brain Inference Contracts

### BrainInferenceSystem ↔ GenomeStorage

**Read Contract**:
- **Readers**: BrainInferenceSystem
- **Read Fields**: Genome brain definition (MLP, NEAT, or modular brain via `modules` array and optional `gating` network)
- **Read Frequency**: Every tick (when update interval elapses)
- **Thread Safety**: Not thread-safe

**Data Flow**:
```
BrainComponent.genome_id → GenomeId
    ↓
storage.get(genome_id) → const Genome*
    ↓
Read genome.mlp / genome.neat / genome.modules / genome.gating
    ↓
Dispatch: modular (modules+gating) or single brain (MLP/NEAT)
```

**Guarantees**:
- Genome pointer valid during evaluation
- Storage not mutated during tick

### BrainInferenceSystem ↔ PerceptionCache

**Read Contract**:
- **Readers**: BrainInferenceSystem
- **Read Method**: `context.perception().try_get(entity)`
- **Read Fields**: Vision rays, contact data, threat signal, pursuit state, aggregate features
- **Read Frequency**: Every tick that brain evaluation fires
- **Fallback**: When `try_get()` returns `nullptr`, neutral/zero values used for all perception inputs

### BrainInferenceSystem ↔ DecisionBuffer

**Write Contract**:
- **Writers**: BrainInferenceSystem
- **Write Method**: `context.decisions().get_or_create(entity)`
- **Write Fields**: `impulse_x`, `impulse_z`, `jump`, `eat`, `attack`, `fresh_this_tick`
- **Write Frequency**: When `accum >= update_interval`
- **Thread Safety**: Not thread-safe

### Sensor Input Contract (34+ inputs)

BrainInferenceSystem assembles sensor inputs from 7 input groups, written sequentially into `input_buffer_`:

**Group 1: Proprioception (8 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| 0 | `energy_frac` | `metabolism.energy / metabolism.max_energy` | `[0, 1]` |
| 1 | `hunger_signal` | `1.0 - energy_frac` | `[0, 1]` |
| 2 | `age_frac` | `lifecycle.age / lifecycle.max_stage_age` | `[0, 1]` |
| 3 | `speed_norm` | `‖linear_velocity.xz‖ / 12.0` | `[0, 1]` |
| 4 | `slope` | Terrain slope magnitude at position | `[0, 1]` |
| 5 | `soil_factor` | Soil nutrient at position / max_nutrient | `[0, 1]` |
| 6 | `density` | Global entity count / 250.0 | `[0, 1]` |
| 7 | `on_ground` | `position.y - terrain_height <= 0.2` | `{0, 1}` |

**Group 2: Contact Sense (4 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| 8 | `contact_count_norm` | `PerceptionSnapshot.contact_count_norm` | `[0, +∞)` |
| 9 | `contact_normal.x` | `PerceptionSnapshot.contact_normal_sum.x` | `[-1, 1]` |
| 10 | `contact_normal.z` | `PerceptionSnapshot.contact_normal_sum.z` | `[-1, 1]` |
| 11 | `contact_force_norm` | `PerceptionSnapshot.contact_force_norm` | `[0, +∞)` |

**Group 3: Threat (1 input)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| 12 | `threat_signal` | `PerceptionSnapshot.threat_present ? 1.0 : 0.0` | `{0, 1}` |

**Group 4: Pursuit (2 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| 13 | `pursuit_proximity` | `PerceptionSnapshot.pursuit_proximity` | `[0, 1]`: `1 - distance / engage_distance`; 0 with no pursuit target |
| 14 | `pursuit_bearing` | `PerceptionSnapshot.pursuit_bearing` | `[-1, 1]` |

**Group 5: Vision (variable, N×3 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| 15..15+3N-1 | `vision_buffer[i]` | `PerceptionSnapshot.vision_buffer[0..3N-1]` | varies |

Where N = `PerceptionSnapshot.active_ray_count`. Each ray contributes 3 features: `[distance_normalized, hit_type_normalized, hit_energy_fraction]`.

**Group 6: Aggregate Context (16 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| offset+0 | `nearest_plant_bearing_rel` | `PerceptionSnapshot.nearest_plant_bearing_rel` | `[-1, 1]` |
| offset+1 | `nearest_plant_dist_norm` | `PerceptionSnapshot.nearest_plant_dist_norm` | `[0, 1]` |
| offset+2 | `plant_ray_fraction` | `PerceptionSnapshot.plant_ray_fraction` | `[0, 1]` |
| offset+3 | `nearest_prey_bearing_rel` | `PerceptionSnapshot.nearest_prey_bearing_rel` | `[-1, 1]` |
| offset+4 | `nearest_prey_dist_norm` | `PerceptionSnapshot.nearest_prey_dist_norm` | `[0, 1]` |
| offset+5 | `prey_ray_fraction` | `PerceptionSnapshot.prey_ray_fraction` | `[0, 1]` |
| offset+6 | `nearest_easy_food_distance` | Food affordance input | `[0, 1]` |
| offset+7 | `nearest_easy_food_bearing` | Food affordance input | `[-1, 1]` |
| offset+8 | `nearest_high_energy_food_distance` | Food affordance input | `[0, 1]` |
| offset+9 | `nearest_high_energy_food_bearing` | Food affordance input | `[-1, 1]` |
| offset+10 | `nearest_toxic_food_distance` | Food affordance input | `[0, 1]` |
| offset+11 | `nearest_toxic_food_bearing` | Food affordance input | `[-1, 1]` |
| offset+12 | `local_food_toxicity_mean` | Local resource toxicity mean | `[0, 1]` |
| offset+13 | `local_food_hardness_mean` | Local resource hardness mean | `[0, 1]` |
| offset+14 | `local_food_energy_mean` | Local resource energy mean | `[0, 1]` |
| offset+15 | `local_competition_pressure` | Same-niche competition pressure | `[0, 1]` |

**Group 7: Memory (3 inputs)**:
| Index | Field | Source | Range |
|-------|-------|--------|-------|
| offset+0 | `last_feed_bearing` | `MemoryComponent.last_feed_bearing` | `[-1, 1]` |
| offset+1 | `ticks_since_feed_norm` | `min(ticks_since_feed, 1000) / 1000.0` | `[0, 1]` |
| offset+2 | `last_threat_bearing` | `MemoryComponent.last_threat_bearing` | `[-1, 1]` |

**Total Input Count**: `8 + 4 + 1 + 2 + (N*3) + 16 + 3 = 34 + N*3` where N = `active_ray_count`.

**Input Sizing Contract**:
- `input_buffer_` is sized to `max(brain.input_count, required_sensor_count)`
- Unmapped indices beyond sensor data remain `0.0`
- When `perception_snap` is `nullptr`, vision and aggregate features are zeroed (6 fallback values)

### Output Mapping Contract (5 outputs)

- `outputs[0]` → `impulse_x` (clamped `[-1, 1]`)
- `outputs[1]` → `impulse_z` (clamped `[-1, 1]`)
- `outputs[2]` → `jump` (threshold `> 0.5`)
- `outputs[3]` → `eat` (threshold `> 0.5`)
- `outputs[4]` → `attack` (threshold `> 0.5`)

Outputs are written to both `DecisionSnapshot` and `ActuationComponent` (dual-write).

### Update Rate Contract

1. **Accumulation**: `BrainComponent.accumulator += dt` each tick
2. **Evaluation**: When `accumulator >= update_interval`:
   - Execute brain inference
   - Write outputs to `DecisionBuffer` and `ActuationComponent`
   - Reset `accumulator = fmod(accumulator, update_interval)`
3. **Skipping**: When `accumulator < update_interval`, ensure a default `DecisionSnapshot` exists but do not evaluate

### Modular Brain Contract

**Genome Structure**:
- Genome may contain a `modules` array (FlatBuffers repeated `Module` field)
- Each module has its own `kind` (MLP or NEAT), weights, and optional `plasticity` config
- Genome may contain an optional `gating` network with its own MLP and `context_size`

**Gating Network**:
1. **Context Features**: 6 features assembled from proprioception: `[energy_frac, age_frac, slope, soil_factor, density, on_ground]`
2. **Evaluation**: Gating MLP evaluates context features → per-module gate values in `[0, 1]`
3. **Stage Multipliers**: Gate values multiplied by `LifecycleComponent.gate_multipliers[module_index]`
4. **Epsilon Threshold**: Modules with gate value ≤ `gating.epsilon()` are skipped entirely

**Module Evaluation**:
1. For each module in `modules` array:
   - Check gate value (from gating network, or `lifecycle.gate_multipliers` if no gating network)
   - Skip module if gate value ≤ `gate_epsilon`
   - Evaluate module brain with full `input_buffer_`
   - Apply plasticity adjustment: `adjusted = (raw + bias_adjust) * scale`
   - Accumulate: `outputs[out] += gate_value * adjusted`
   - Normalize each output by `max(1, contributing_gate_weight)` so module count is not
     an implicit actuator gain; total gate weight below one retains attenuation
2. If no `modules` array present, fall back to single-brain evaluation (legacy path)

**Plasticity Per Module**:
- Each module may carry a `ModulePlasticity` sub-table
- `bias_coeffs` (6-element vector): bias adjustment `Σ(bias_coeffs[i] * context_features[i])`
- `scale_coeffs` (6-element vector): scale delta `Σ(scale_coeffs[i] * context_features[i])`
- Effective scale = `clamp(1.0 + scale_delta, 0.1, 3.0)`

**Fallback (No Modules)**:
- When `modules` array is empty or absent, genome uses single `brain.kind` dispatch
- `genome->mlp()` for MLP, `genome->neat()` for NEAT
- Direct evaluation, no gating or plasticity

### Hardcoded Foraging Override

When `enable_hardcoded_foraging == true` and `hunger_signal > 0.15`:
- Herbivore entities steer toward nearest plant (blend factor 0.7)
- `eat` is forced to `true`
- Overrides brain-computed impulse values partially (70/30 blend)
- Does not affect `attack` output

### BrainInferenceSystem ↔ MotorSystem

**Execution Order Contract**:
1. `VisionSystem::tick()` - Populates PerceptionCache
2. `DerivedStateRefreshSystem::tick()` - Populates contacts, threats, pursuit
3. `BrainInferenceSystem::tick()` - Reads perception, evaluates brain, writes DecisionBuffer
4. `MotorSystem::tick()` - Reads DecisionBuffer, applies forces
5. `FeedingSystem::tick()` - Reads DecisionBuffer, processes eat/attack

**Data Flow**:
```
VisionSystem::tick() → PerceptionCache
DerivedStateRefreshSystem::tick() → PerceptionCache
    ↓
BrainInferenceSystem::tick()
    ↓
DecisionBuffer (impulse_x, impulse_z, jump, eat, attack, fresh_this_tick)
ActuationComponent (backward compat mirror)
    ↓
MotorSystem::tick()
    ↓
KinematicsComponent.accumulated_force += forces
MetabolismComponent.energy -= movement_cost
ActuationComponent reset to defaults
    ↓
FeedingSystem::tick()
    ↓
Herbivore: energy transfer from plants
Carnivore: damage/energy transfer from prey
```

**Guarantees**:
- Perception populated before brain inference
- Decisions available for motor and feeding systems
- ActuationComponent reset after motor consumption (backward compat)
- DecisionBuffer decisions persist until `mark_all_stale()` at tick boundary

---

## Reproduction Contracts

### ReproductionComponent

```cpp
struct ReproductionComponent {
    double cooldown{5.0};
    double timer{0.0};
    double mate_radius{3.0};
    double energy_threshold{120.0};
    double density_sensitivity{0.8};
    double ideal_local_density{6.0};
    double density_query_radius{4.0};
    double critical_density_pressure{3.0};
};
```

**Density-Gated Reproduction**:
- Local density is queried within `density_query_radius` meters
- Density pressure = `local_count / ideal_local_density`
- When `density_pressure > 1.0`, reproduction probability is scaled by `1.0 / density_pressure^density_sensitivity`
- When `density_pressure >= critical_density_pressure`, reproduction is fully blocked

### ReproductionSystem ↔ GenomeStorage

**Read Contract**:
- **Readers**: ReproductionSystem
- **Read Fields**: Parent genomes (via `GenomeHandleComponent.id`)
- **Read Frequency**: When reproduction conditions met (energy threshold, cooldown, density pressure)

**Write Contract**:
- **Writers**: ReproductionSystem
- **Write Fields**: New offspring genome (via `storage.insert()`)
- **Write Frequency**: When reproduction occurs
- **Thread Safety**: Not thread-safe

**Reproduction Flow Contract**:
1. **Selection**: Find mate within `mate_radius` (same species preferred)
2. **Crossover**: `GenomeOps::crossover(parent_a, parent_b, config, seed)`
3. **Mutation**: `GenomeOps::mutate(offspring, config, seed)`
4. **Insertion**: `storage.insert(offspring)` → `GenomeId`
5. **Spawn**: `PhenotypeBuilder::build(offspring_id, registry, entity, storage, &context.world())`
6. **Energy Split**: Both parents lose energy (reproduction cost)

**Determinism Contract**:
- All stochastic operations use derived seeds: `(global_seed ^ genome_seed ^ op_tag ^ counter)`
- Same parents + seed → same offspring (deterministic)
- Seed derivation ensures no collisions across operations

**Guarantees**:
- Offspring genomes valid (pass validation)
- Offspring inserted into storage before spawn
- Energy costs deducted from parents

### GenomeOps ↔ Reproduction

**Mutation Contract**:
- **Input**: Source genome, mutation config, deterministic seed
- **Output**: Mutated genome copy
- **Determinism**: Same genome + seed → same mutation
- **Validation**: Mutated values clamped to valid ranges

**Crossover Contract**:
- **Input**: Two parent genomes, crossover config, deterministic seed
- **Output**: Offspring genome
- **MLP**: Layer-wise blend (random parent weights, averaged biases)
- **NEAT**: Innovation-based alignment (match genes → choose/blend, include disjoint/excess)
- **Determinism**: Same parents + seed → same offspring

**Compatibility Distance Contract**:
- **Input**: Two genomes
- **Output**: `double` distance metric
- **Formula**: `δ = c1*Excess + c2*Disjoint + c3*AvgWeightDiff + c4*BodyDiff`
- **Properties**: `δ(a, a) = 0`, `δ(a, b) = δ(b, a)` (symmetric)

---

## Species Indexing Contracts

### SpeciesIndexSystem ↔ GenomeStorage

**Read Contract**:
- **Readers**: SpeciesIndexSystem
- **Read Fields**: All genomes in storage (via `storage.ids()`)
- **Read Frequency**: Every generation (or on-demand)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: SpeciesIndexSystem
- **Write Fields**: Species assignments (internal `species_map_` mapping `GenomeId` → `SpeciesId`)
- **Write Frequency**: When clustering updates
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
using SpeciesId = std::uint32_t;

std::unordered_map<GenomeId, SpeciesId> species_map_;

SpeciesId species_id = system.get_species(genome_id);
```

**Clustering Contract**:
1. **Distance Computation**: `GenomeOps::compatibility_distance(a, b)` for all pairs
2. **Dynamic Threshold**: Auto-adjusts to maintain `target_species_count`
3. **Assignment**: Each genome assigned to exactly one `SpeciesId`
4. **Telemetry**: spdlog info logs species count, threshold, min/max sizes; telemetry emits SPECIES_CREATED and SPECIES_EXTINCT events when `TelemetrySystem` is available

**Threshold Adjustment Contract**:
- **Increase Threshold**: If `current_species_count > target_species_count`
- **Decrease Threshold**: If `current_species_count < target_species_count`
- **Initial Value**: Configurable via `initial_threshold` parameter

**Guarantees**:
- Each genome assigned to exactly one species
- Species assignments deterministic (same genomes → same species)
- Species ID `0` reserved for "not found" or "unassigned"
- Species count updated after each `tick()` call
- Threshold never drops below a small positive value

### ReproductionSystem ↔ SpeciesIndexSystem

**Read Contract**:
- **Readers**: ReproductionSystem (optional, if species index available)
- **Access Method**: `context.world().species_index_system()` → `const SpeciesIndexSystem*`
- **Query**: `species_index->get_species(genome_id)` → `SpeciesId`
- **Read Frequency**: When evaluating candidate mates for reproduction
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: None (ReproductionSystem only reads species index)

**Mate Filtering Contract** (Optional):
1. **Availability**: Species index accessible via `SimulationWorld::species_index_system()` when configured
2. **Same-Species Preference**: When evaluating candidates, `get_species()` can filter mates by species
3. **Cross-Species Reproduction**: If enabled via config, reproduction can occur across species (filtering optional)
4. **Fallback**: If species index not available, reproduction proceeds without species filtering

**Data Flow**:
```
ReproductionSystem::tick()
    ↓
FindCandidates(seeker, radius)
    ↓ (if species_index_system available)
For each candidate:
    species_a = world.species_index_system()->get_species(seeker_genome_id)
    species_b = world.species_index_system()->get_species(candidate_genome_id)
    ↓
    Filter candidates (optional): keep if species_a == species_b
    ↓
EvaluatePreference(seeker_genome, candidate_genome)
    ↓
AttemptReproduction(parent_a, parent_b, seed)
```

**Guarantees**:
- Species index lookup is O(1) average
- Species-based filtering is optional and configurable
- If species index is unavailable, reproduction proceeds without error
- No race conditions: SpeciesIndexSystem does not mutate during reproduction tick

**Scenario Dependency**:
- Species index availability depends on scenario configuration
- When disabled: ReproductionSystem ignores species filtering
- When enabled: ReproductionSystem can query species ID for mate preferences

---

## SimulationWorld Access Contracts

### System ↔ SimulationWorld

All systems access world services through `SimulationWorld` facade rather than direct `registry.ctx<>()` calls.

**Species Index Access**:
- **Old**: `registry.ctx<SpeciesIndexContext>().system`
- **Current**: `context.world().species_index_system()` → `const SpeciesIndexSystem*`
- **Nullable**: Returns `nullptr` when not configured

**Telemetry Access**:
- **Old**: `registry.ctx<TelemetryContext>()`
- **Current**: `context.world().telemetry_system()` → `TelemetrySystem*`
- **Nullable**: Returns `nullptr` when not configured

**Terrain/Soil Access**:
- **Current**: `context.world().terrain()` → `Terrain*`
- **Current**: `context.world().soil_grid()` → `SoilGrid*`
- **Current**: `context.world().plant_spatial_index()` → `PlantSpatialIndex*`
- **Current**: `context.world().creature_spatial_index()` → `CreatureSpatialIndex*`

**World Initialization**:
- `SimulationWorld` is constructed by `SimulationApp` and bound to `SimulationContext`
- Systems receive world access through `context.world()`, not through direct construction
- Direct-constructed `SimulationContext` instances create an inline `SimulationWorld` fallback

**Guarantees**:
- All world accessors are nullable-safe (return `nullptr` when not configured)
- Systems must check for `nullptr` before dereferencing
- Single ownership: `SimulationWorld` owns all spatial indexes, terrain, and service pointers

---

## Contract Violations

### Undefined Behavior

- Accessing genome that doesn't exist (`storage.get(invalid_id)` → `nullptr`)
- Modifying storage from multiple threads without synchronization
- Building phenotype with invalid entity (not owned by registry)
- Evaluating brain with mismatched input/output sizes
- Accessing `PerceptionSnapshot` fields without checking `try_get()` for `nullptr`
- Dereferencing `SimulationWorld` accessors without null checks

### Precondition Violations

- `GenomeId == 0` (invalid/uninitialized)
- Body size out of bounds `[0.1, 10.0]` meters
- Mass density out of bounds `[100.0, 5000.0]` kg/m³
- Brain weights contain NaN/Inf
- `BrainComponent.input_count == 0` or `output_count == 0`

### Postcondition Guarantees

- Genome IDs are stable (content hash)
- Phenotype components deterministic (same genome → same components)
- Brain outputs clamped to `[-1, 1]` for impulses, thresholded for booleans
- Offspring genomes valid (pass validation)
- DecisionBuffer `fresh_this_tick` distinguishes fresh from stale decisions

---

## Future Contracts

### Persistence Contract (Planned)

- **Save**: `storage.save_all()` → disk snapshot
- **Load**: `storage.load_from_disk(path)` → restore genomes
- **Format**: FlatBuffers binary files with versioning

### GPU Inference Contract (Planned)

- **Data Transfer**: Host → Device before kernel launch
- **Kernel Execution**: Batch processing on GPU
- **Data Transfer**: Device → Host after kernel completion
- **Synchronization**: CUDA streams for async execution

---

## Related Documentation

- [Genome Module](../modules/genome.md) - Genome storage and operations
- [Phenotype Module](../modules/phenotype.md) - Building ECS entities
- [Brain Module](../modules/brain.md) - MLP and NEAT inference
- [Core Simulation Module](../modules/core_simulation.md) - System execution order
- [Reproduction Module](../modules/reproduction.md) - ReproductionSystem interface and behavior
- [Species Index Module](../modules/species_index.md) - SpeciesIndexSystem clustering logic


## Founder instincts

Founder brains (MLP, NEAT, EvoRnn) start with small random weights plus fixed,
mutable instinct priors in `genome_storage.cpp`; no extra RNG draws are used.

- **Foraging:** hunger and reachable food drive eat (output 3); food and mate
  vectors steer (outputs 0/1).
- **Hunting:** hunger plus pursuit proximity drive attack (output 4), which is
  biased so it fires only for a hungry creature close to its pursuit target; the
  pursuit bearing steers (output 1). Only carnivores hold a pursuit target, so
  the prior is inert in herbivores. Without it, no founder carnivore ever
  attacked: attack outputs stayed near 0 while prey was within reach 26-79% of
  the time, and carnivores died out of old age without breeding.
