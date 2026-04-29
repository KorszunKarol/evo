# Module: Reproduction System

## Overview

The reproduction system handles sexual reproduction with preference-based mate selection, enabling evolutionary dynamics in the simulation. It manages parent selection, genome crossover, mutation, and offspring spawning with energy costs, cooldown timers, density-dependent gating, and lifecycle checks.

## Files

- `sim/include/evolution/sim/reproduction_system.h`
- `sim/src/reproduction_system.cpp`

## Classes

### ReproductionSystem

**Purpose**: Preference-driven mate selection and reproduction for evolutionary simulation, with density-dependent population control.

**Responsibilities**:
- Identify eligible parents based on energy, cooldown, and lifecycle state
- Query local creature density via `CreatureSpatialIndex`
- Scale reproduction probability based on population density
- Find candidate mates within mate radius
- Evaluate mate preference using neural networks or trait similarity
- Perform genome crossover and mutation
- Spawn offspring via deferred command queue at the CommitEcology barrier
- Deduct energy costs from parents
- Update `PopulationEventCounters` for birth tracking
- Emit typed telemetry events for spawns and lineage links
- Support asexual fallback when no mate available

**Public API**:

```cpp
explicit ReproductionSystem(genetics::GenomeStorage& storage,
                            const genetics::ReproConfig& config,
                            std::uint64_t global_seed) noexcept;

void tick(SimulationContext& context) override;
[[nodiscard]] std::string_view name() const noexcept override;

void set_asexual_fallback(bool enabled) noexcept;
```

**Parameters**:

- `storage` (constructor):
  - Type: `genetics::GenomeStorage&`
  - Meaning: Genome storage containing all registered genomes
  - Must outlive system instance
  - Used for: parent genome lookup, child genome insertion

- `config` (constructor):
  - Type: `const genetics::ReproConfig&`
  - Meaning: Reproduction parameters (crossover rates, mutation rates)
  - Contains: crossover_prob, mutation_rates, gene_weights

- `global_seed` (constructor):
  - Type: `std::uint64_t`
  - Meaning: Deterministic seed for RNG operations
  - Ensures reproducible reproduction decisions

- `enabled` (set_asexual_fallback):
  - Type: `bool`
  - Meaning: Enable asexual reproduction when no mate found
  - Default: `false` (sexual reproduction only)
  - Use case: Small populations where mates unavailable

**Returns**:

- `name()` → `std::string_view` literal `"reproduction"`
- `tick()` and `set_asexual_fallback()` return `void`

**State Management**:

- `storage_`: Reference to genome storage (owned by caller)
- `config_`: Reproduction configuration parameters
- `global_seed_`: Global RNG seed for deterministic behavior
- `asexual_fallback_`: Asexual reproduction flag
- `candidate_buffer_`: Scratch buffer for mate candidates
- `preference_input_buffer_`: Reusable buffer for preference network inputs
- `preference_output_buffer_`: Reusable buffer for preference network outputs

**Execution Algorithm**:

```
For each eligible parent entity:
    1. Check LifecycleComponent::reproduction_allowed is true
    2. Check energy >= energy_threshold and cooldown <= 0
     3. Query local density via context.world().creature_spatial_index()
        within density_query_radius of parent position
        → local_count = number of creatures in radius
     4. Compute density pressure ratio:
        density_pressure = local_count / ideal_local_density
        - If density_pressure >= critical_density_pressure: skip (blocked)
        - Otherwise: scale probability by density_sensitivity factor
          based on distance from ideal_local_density
    5. Find candidates within mate_radius:
        - Exclude self
        - Filter by cooldown and energy
    6. For each candidate:
        - Evaluate acceptance probability:
            * Preference network (if available) → sigmoid output
            * Trait similarity fallback → 1.0 - cosine_distance (min 0.3)
        - Apply distance factor: closer = higher acceptance
        - Apply energy factor: higher energy = higher acceptance
        - Apply density scaling factor
    7. Stochastic selection based on acceptance probability
    8. Attempt reproduction with selected mate:
        * Crossover parent genomes
        * Mutate offspring genome
        * Insert genome into storage
        * Build phenotype and queue spawn via
          context.commands().queue_creature_spawn()
        * Deduct energy costs (40% each parent)
        * Reset parent cooldown timers
        * Update PopulationEventCounters via context.world()
    9. If no mate found and asexual_fallback enabled:
        * Clone parent genome with mutation
        * Queue spawn via context.commands().queue_creature_spawn()
        * Deduct 20% energy cost
```

**Thread Safety**:

- **Not thread-safe**: All methods must be called from single simulation thread
- `tick()` mutates ECS state, genome storage, telemetry, and population counters
- `set_asexual_fallback()` should be called during setup only
- `name()` is safe for concurrent reads (read-only literal)

**Performance**:

- `tick()`: O(N × (D + M × C)) where:
  - N = eligible parent count
  - D = density query cost (spatial index lookup)
  - M = average candidates per parent
  - C = preference network evaluation cost
- Space overhead: O(M) candidate buffer
- Memory allocation: Candidate vectors resize per eligible parent

## Reproduction Logic

### Eligibility Checks

Before a creature can attempt reproduction, it must satisfy all of:

1. **Lifecycle gate**: `LifecycleComponent::reproduction_allowed` must be `true`. This allows the simulation to disable reproduction for specific lifecycle stages (e.g., juvenile, senescent).
2. **Energy gate**: `energy >= energy_threshold` — creature has sufficient energy reserves.
3. **Cooldown gate**: `cooldown <= 0` — reproduction timer has elapsed since last attempt.
4. **Density gate**: Local creature density is below the critical threshold (see below).

### Density-Dependent Reproduction

Reproduction probability is scaled by local population density to prevent runaway growth and encourage dispersal.

**Mechanism**:

1. Query `CreatureSpatialIndex` (accessed via `context.world().creature_spatial_index()`) for all creatures within `density_query_radius` meters of the parent.
2. Count the number of creatures in that radius as `local_count`.
3. Compute the **density pressure ratio**: `density_pressure = local_count / ideal_local_density`.
4. If `density_pressure >= critical_density_pressure`, reproduction is **fully blocked** for this parent this tick. With defaults (`ideal_local_density=6.0`, `critical_density_pressure=3.0`), this blocks at `local_count >= 18`.
5. Otherwise, compute a density scaling factor:
   - When `density_pressure <= 1.0` (i.e., `local_count <= ideal_local_density`): factor = 1.0 (no penalty)
   - When `density_pressure > 1.0`: factor decreases proportionally, scaled by `density_sensitivity`
   - Formula: `factor = max(0.0, 1.0 - density_sensitivity × (density_pressure - 1.0) / (critical_density_pressure - 1.0))`
6. This factor multiplies the final acceptance probability before the stochastic roll.

**ReproductionComponent Density Fields**:

| Field | Type | Default | Description |
|---|---|---|---|
| `density_sensitivity` | `double` | 0.8 | Multiplicative sensitivity to density pressure. Higher values cause steeper probability decline. |
| `ideal_local_density` | `double` | 6.0 | Creature count considered ideal before density penalties apply. |
| `density_query_radius` | `double` | 4.0 | Radius in meters for the spatial density query. |
| `critical_density_pressure` | `double` | 3.0 | Density pressure ratio threshold above which reproduction is fully blocked. This is a ratio (`local_count / ideal_local_density`), not an absolute count. |

### Mate Selection Algorithm

**Candidate Filtering**:
1. Spatial query: Find all entities within `mate_radius`
2. Exclude self (entity ID comparison)
3. Filter by reproduction cooldown: `timer <= 0`
4. Filter by energy: `energy >= energy_threshold`

**Preference Evaluation**:

Two-tier evaluation:
- **Tier 1: Neural Preference Network** (if available)
  - Extract trait vector from candidate genome
  - Feed traits to MLP (from evaluator's preference field)
  - Apply sigmoid: `1.0 / (1.0 + exp(-output))`
  - Clamp to `[0.0, 1.0]`

- **Tier 2: Trait Similarity Fallback** (if no MLP)
  - Extract trait vectors for both genomes
  - Compute cosine distance: `1.0 - cosine_similarity(traits_eval, traits_cand)`
  - Return `max(0.3, similarity)` as minimum acceptance probability

**Acceptance Probability Final**:

```
acceptance = base_preference
           × distance_factor (1.0 / (1.0 + distance × 0.2))
           × energy_factor (min(candidate_energy / threshold, 1.5))
           × density_scaling_factor
           clamped to [0.0, 1.0]
```

**Stochastic Selection**:

- Use deterministic RNG with derived seed
- `rng.next_unit() < acceptance_prob` → accept mate
- Accept first satisfying candidate in sorted order

### Genome Inheritance Pipeline

```mermaid
flowchart TD
    A[Check Lifecycle Gate] --> B[Check Density Gate]
    B --> C[Select Parent A]
    C --> D[Select Parent B]
    D --> E[Retrieve Parent Genomes]
    E --> F[Crossover]
    F --> G[Mutate Offspring]
    G --> H[Insert to GenomeStorage]
    H --> I[Build Phenotype]
    I --> J[Queue Spawn Command]
    J --> K[Deduct Parent Energy]
    K --> L[Reset Parent Cooldowns]
    L --> M[Update PopulationEventCounters]

    style A fill:#ffcc80
    style B fill:#ffcc80
    style C fill:#e1f5e1
    style D fill:#e1f5e1
    style E fill:#4caf50
    style F fill:#2196f3
    style G fill:#ff9800
    style H fill:#795548
    style I fill:#607d8b
    style J fill:#9c27b0
    style K fill:#f44336
    style L fill:#9e9eef
    style M fill:#00bcd4
```

**Crossover**:
- Uses `genetics::crossover()` with parent genomes
- Respects `crossover_prob` from `ReproConfig`
- Produces single offspring genome

**Mutation**:
- Applies `genetics::mutate()` with mutation rates
- Mutations include: point mutations, gene shuffling, structural changes
- Uses derived seed: `global_seed ^ parent_a.id ^ parent_b.id`

**Phenotype Building**:
- Calls `PhenotypeBuilder::build()` with child genome ID
- Creates all required components
- Returns error if building fails (logs warning)

**Deferred Spawn**:
- Offspring are not created as entities immediately during `tick()`.
- Instead, `context.commands().queue_creature_spawn()` is called to enqueue a spawn command.
- Commands are executed at the **CommitEcology barrier**, ensuring all ecological systems complete their reads before new entities are visible.
- This prevents order-dependent bugs where a later system sees offspring created by an earlier system in the same tick.

**Entity Initialization** (at commit time):
- Position: Midpoint between parents
- Components: FeedingIntent, HerbivoreTag, ReproductionComponent (with all 8 fields)
- Cooldown: Set to reproduction cooldown duration

**Energy Costs**:
- Parent A: `energy_threshold × 0.4` (40% of threshold)
- Parent B: `energy_threshold × 0.4` (40% of threshold)
- Asexual clone: `energy_threshold × 0.2` (20% of threshold)
- Minimum: `energy` never goes below 0.0 (clamped)

### Asexual Fallback

When enabled and no mate found:
1. Clone parent genome with mutation only
2. Queue spawn via `context.commands().queue_creature_spawn()`
3. Deduct 20% energy cost (vs 40% for sexual)
4. Treat offspring as having single parent
5. Emit telemetry with `asexual:true` flag

## Data Contracts

### ReproductionSystem ↔ GenomeStorage

**Contract**: System reads and inserts genomes.

**Read**:
- `storage.get(genome_id)` → Retrieve parent genomes for crossover
- Lookup occurs for: parent A, parent B, asexual clone
- Thread safety: Read-only, safe if storage itself thread-safe

**Write**:
- `storage.insert(child_genome)` → Add offspring to storage
- Genome ownership transferred to storage
- Child genome ID returned for phenotype building

**Guarantees**:
- Parent genome IDs valid (entities have GenomeHandleComponent)
- Child genome ID unique within storage
- Genome storage persists beyond entity lifetimes

### ReproductionSystem ↔ PhenotypeBuilder

**Contract**: System builds phenotype for offspring.

**Data Flow**:
- ReproductionSystem: Provides child genome ID
- PhenotypeBuilder: Creates phenotype data for the spawn command
- Returns: `PhenotypeResult` (ok/error status)

**Guarantees**:
- Spawn queued if `result.ok == true`
- All required components prepared (Transform, Brain, Metabolism, etc.)
- Error logged if phenotype building fails

### ReproductionSystem ↔ SimulationContext

**Contract**: System accesses world services and command queue through context.

**Access Patterns**:
- `context.world().creature_spatial_index()` → `CreatureSpatialIndex` for density queries
- `context.commands().queue_creature_spawn()` → Deferred spawn command queue
- `context.world()` → `PopulationEventCounters` for birth event tracking
- `context.world().telemetry_system()` → Typed telemetry emission

### ReproductionSystem ↔ ECS Registry

**Contract**: System reads/writes components, queues entity creation.

**Read Components**:
- `ReproductionComponent`: timer, energy_threshold, mate_radius, cooldown, density_sensitivity, ideal_local_density, density_query_radius, critical_density_pressure
- `LifecycleComponent`: reproduction_allowed (eligibility gate)
- `GenomeHandleComponent`: genome_id (parent lookup)
- `MetabolismComponent`: energy (check eligibility, deduct cost)
- `TransformComponent`: position (spatial query, child placement)

**Write Components**:
- `ReproductionComponent`: Reset parent cooldown timer
- `MetabolismComponent`: Deduct energy from parents
- Entity creation: Queued via `context.commands().queue_creature_spawn()` (deferred to CommitEcology barrier)

**Side Effects**:
- Parent energy reduced (reproduction cost)
- Parent cooldown reset
- `PopulationEventCounters` incremented (births)

### ReproductionSystem ↔ CreatureSpatialIndex

**Contract**: System queries local density to gate reproduction.

**Access**: Via `context.world().creature_spatial_index()`

**Query**:
- Radius: `ReproductionComponent::density_query_radius`
- Returns: Count of creatures within radius of parent position
- Used for: Density scaling factor and critical block check

**Guarantees**:
- Spatial index is up-to-date for current tick
- Query is point-radius based

### ReproductionSystem ↔ PopulationEventCounters

**Contract**: System updates birth counters for population tracking.

**Access**: Via `context.world()`

**Updates**:
- Increment birth count on successful reproduction (sexual or asexual)
- Used for: Population-level statistics and monitoring

### ReproductionSystem ↔ TelemetrySystem

**Contract**: System emits spawn and lineage events via typed API.

**Access**: Via `context.world().telemetry_system()`

**Typed Emit API**:
- `emit_spawn(entity_id, genome_id, parent_a_id, parent_b_id, asexual)` → Records spawn event
- `emit_lineage_link(child_genome_id, parent_a_genome_id, parent_b_genome_id, asexual)` → Records lineage
- `emit_genome_traits(genome_id, traits)` → Records trait vector for analysis

**Guarantees**:
- Events emitted only if telemetry system is available
- Parent-child relationships accurately recorded
- Trait vectors captured for offline analysis

## Dependencies

### Internal Dependencies

- `evolution/sim/components.h`: Component definitions (including ReproductionComponent density fields and LifecycleComponent)
- `evolution/sim/telemetry_system.h`: Typed telemetry emission
- `evolution/sim/simulation_context.h`: Context providing world access and command queue
- `evolution/sim/simulation_world.h`: World containing CreatureSpatialIndex and PopulationEventCounters
- `evolution/sim/creature_spatial_index.h`: Spatial index for density queries
- `evolution/sim/population_event_counters.h`: Birth/death event tracking
- `evolution/genetics/genome_storage.h`: Genome storage
- `evolution/genetics/genome_ops.h`: Crossover and mutation
- `evolution/genetics/phenotype_builder.h`: Phenotype building
- `evolution/genetics/trait_extraction.h`: Trait vector extraction

### External Dependencies

- **EnTT**: ECS framework (registry operations)
- **spdlog**: Logging (`spdlog::warn` for phenotype failures)
- **FlatBuffers**: Genome serialization (UnPack operation)

## Extension Points

### Custom Mate Preference

**Neural Preference Networks**:
- Store MLP in `Genome::preference` field
- System automatically detects and evaluates network
- Network receives trait vector as input
- Sigmoid output → acceptance probability

**Custom Evaluation**:
- Override preference evaluation by providing MLP in genome
- Fallback to trait similarity if MLP missing

### Energy Cost Customization

**Modify Cost Multipliers**:
- Sexual reproduction: Edit `0.4` cost multiplier in `AttemptReproduction()`
- Asexual reproduction: Edit `0.2` cost multiplier
- Add config option for dynamic cost scaling

### Density Tuning

**Per-Species Density Control**:
- `density_sensitivity`: Higher values cause sharper decline in reproduction under crowding
- `ideal_local_density`: Set lower for territorial species, higher for pack species
- `density_query_radius`: Larger radius for wide-ranging species
- `critical_density_pressure`: Density pressure ratio (`local_count / ideal_local_density`) at which reproduction is fully blocked; not an absolute count

## Performance Considerations

### Optimization Strategies

- **Candidate Buffering**: Reuse `candidate_buffer_` to avoid allocations
- **Preference Network Caching**: MLP weights accessed once per evaluator genome
- **Spatial Index for Density**: `CreatureSpatialIndex` provides O(log N) density queries instead of brute-force
- **Deferred Spawning**: Batch entity creation at CommitEcology barrier amortizes allocation cost

### Bottlenecks

- **Spatial Queries**: O(N × (density_query + mate_query)) per tick; mitigated by spatial index
- **Neural Network Evaluation**: O(W) per candidate where W = MLP weights
- **Genome Serialization**: `UnPack()` cost for each parent genome

## Testing Strategy

- **Unit Tests**:
  - Mate selection with known candidate sets
  - Energy cost deduction and clamping
  - Preference evaluation with mock MLP
  - Density scaling factor computation with known densities
  - Critical density block threshold
  - LifecycleComponent gating (reproduction_allowed true/false)
- **Integration Tests**:
  - Full reproduction cycle with genome storage and deferred spawn
  - Phenotype building success/failure paths
  - Telemetry typed emit verification
  - PopulationEventCounters increment on birth
  - CreatureSpatialIndex density query integration
- **Determinism Tests**:
  - Same seed → same parent/mate selection
  - Identical offspring genomes from same parents
  - Reproducible energy deduction outcomes
  - Consistent density scaling given same spatial configuration

## Related Documentation

- [Genome Module](./genome.md) - Genome storage and operations
- [Phenotype Module](./phenotype.md) - Entity building from genomes
- [Data Contracts](../data-contracts/genetics.md) - Reproduction data flows
- [Core Simulation Module](./core_simulation.md) - System execution infrastructure
