# Module: Species Index System

## Overview

The species index system clusters genomes into species using compatibility distance, providing evolutionary context for selection, fitness evaluation, and telemetry. It dynamically adjusts clustering thresholds to maintain target species diversity. The system supports periodic execution to reduce computational overhead when high-frequency clustering is unnecessary.

## Files

- `sim/include/evolution/sim/species_index_system.h`
- `sim/src/species_index_system.cpp`

## Classes

### SpeciesIndexSystem

**Purpose**: Species clustering and indexing for genomes.

**Responsibilities**:
- Compute all-vs-all compatibility distance matrix
- Assign species IDs using threshold-based clustering
- Auto-adjust threshold to maintain target species count
- Emit telemetry events for species creation and extinction
- Provide query API for species lookup
- Support periodic execution with configurable interval

**Public API**:

```cpp
explicit SpeciesIndexSystem(genetics::GenomeStorage& storage,
                            const genetics::ReproConfig& config,
                            std::size_t target_species_count = 10,
                            double initial_threshold = 3.0,
                            double update_interval_s = 0.0,
                            bool verbose_logs = false) noexcept;

void tick(SimulationContext& context) override;
[[nodiscard]] std::string_view name() const noexcept override;

[[nodiscard]] SpeciesId get_species(genetics::GenomeId genome_id) const noexcept;
[[nodiscard]] std::size_t species_count() const noexcept;
[[nodiscard]] double threshold() const noexcept;
```

**Parameters**:

- `storage` (constructor):
  - Type: `genetics::GenomeStorage&`
  - Meaning: Genome storage containing all registered genomes
  - Must outlive system instance
  - Used for: genome lookup for distance computation

- `config` (constructor):
  - Type: `const genetics::ReproConfig&`
  - Meaning: Reproduction configuration for distance computation parameters
  - Contains: gene_weights used in compatibility distance

- `target_species_count` (constructor):
  - Type: `std::size_t`
  - Meaning: Desired number of species to maintain
  - Default: `10`
  - Used for: threshold auto-adjustment feedback loop

- `initial_threshold` (constructor):
  - Type: `double`
  - Meaning: Starting compatibility distance threshold
  - Default: `3.0`
  - Units: Compatibility distance metric

- `update_interval_s` (constructor):
  - Type: `double`
  - Meaning: Periodic execution interval in seconds
  - Default: `0.0` (runs every tick)
  - When `<= 0`: clustering runs every tick (original behavior)
  - When `> 0`: accumulates delta-time, only runs clustering when accumulator reaches this value
  - Used for: reducing computational overhead by skipping ticks

- `verbose_logs` (constructor):
  - Type: `bool`
  - Meaning: Enable info-level clustering log output
  - Default: `false`
  - When `true`: emits species count and threshold statistics via `spdlog::info` each clustering tick
  - When `false`: only emits debug-level logs

**Returns**:

- `name()` → `std::string_view` literal `"species_index"`
- `get_species(genome_id)` → `SpeciesId` (or 0 if not found)
- `species_count()` → Number of distinct species
- `threshold()` → Current clustering threshold value
- `tick()` and other methods return `void`

**State Management**:

- `storage_`: Reference to genome storage (owned by caller)
- `config_`: Reproduction configuration for distance computation
- `target_species_count_`: Target species count (threshold adjustment goal)
- `threshold_`: Current compatibility distance threshold
- `species_count_`: Number of distinct species (computed each tick)
- `species_map_`: `GenomeId → SpeciesId` mapping
- `genome_list_`: Cached list of all genome IDs
- `previous_species_`: `SpeciesId` set from previous tick (for change detection)
- `update_interval_s_`: Periodic execution interval (0 = every tick, >0 = time-based)
- `accumulator_`: Time accumulator for periodic ticks, accumulates dt each tick
- `verbose_logs_`: Controls log verbosity (true = info-level, false = debug-level)

**Thread Safety**:

- **Not thread-safe**: All methods must be called from single simulation thread
- `tick()` mutates ECS state and species mapping
- `get_species()` and `species_count()` safe for concurrent reads after tick
- `threshold()` safe for concurrent reads (read-only after tick)

**Performance**:

- `tick()`: O(N² + N × S) when clustering runs, O(1) when skipped (periodic mode):
  - N = genome count
  - S = average species count
  - Dominated by distance matrix computation
- Space overhead: O(N) for species map and genome list

## Periodic Execution

### Time-Based Clustering Control

The system supports configurable execution frequency via `update_interval_s`:

**Every-Tick Mode** (`update_interval_s <= 0`):
- Clustering runs on every `tick()` call
- Original behavior, suitable for small genome counts or when real-time species data is critical

**Periodic Mode** (`update_interval_s > 0`):
- `tick()` accumulates the delta-time parameter
- Clustering only executes when `accumulator_ >= update_interval_s_`
- After clustering, accumulator is reset (excess time is preserved)
- Species queries between clustering ticks return stale but valid data

**Scenario Configuration**:

```cpp
species_index = std::make_unique<SpeciesIndexSystem>(
    storage, reproduction, 10, 3.0,
    scenario.species_index_interval_s,
    scenario.enable_species_info_logs);
```

- `species_index_interval_s`: defaults to 5.0 seconds in scenario configuration
- `enable_species_info_logs`: scenario-level flag for verbose clustering logs

**Trade-offs**:
- Lower interval → more accurate species tracking, higher CPU cost
- Higher interval → reduced overhead, species data may lag behind actual state

## System Registration

### Accounting Stage

The system is registered in the **Accounting** stage of the simulation pipeline.

**SimulationWorld Access**:
- Access to `TelemetrySystem` via `context.world().telemetry_system()` for emitting species events
- Other systems access species data via `context.world().species_index_system()` direct pointer

**Query Pattern**:

```cpp
auto* system = context.world().species_index_system();
if (system != nullptr) {
    SpeciesId species_id = system->get_species(genome_handle.id);
}
```

**Guarantees**:
- System pointer valid if registered with scenario
- Species IDs consistent with last clustering run
- Query returns 0 for unknown/unassigned genomes

## Clustering Algorithm

### Threshold-Based Greedy Assignment

**Algorithm Steps**:

```
For each genome in storage:
    1. Initialize: assigned_species = 0, min_distance = threshold
    2. For each existing species:
        - Compute compatibility distance to species representative
        - If distance < min_distance:
            - Update min_distance, assigned_species
    3. If assigned_species == 0:
        - Create new species: next_species_id++
    4. Assign: species_map_[genome_id] = assigned_species
```

**Key Characteristics**:
- **Order-dependent**: Species IDs depend on genome iteration order
- **Greedy**: First-closest species wins (not optimal, but fast)
- **Deterministic**: Same input → same clustering (given fixed order)

### Threshold Auto-Adjustment

**Feedback Loop**:

```
After clustering complete:
    current_count = number of distinct species

    if current_count < target_species_count:
        threshold = max(min_threshold, threshold × 0.9)

    else if current_count > target_species_count × 1.5:
        threshold = min(max_threshold, threshold × 1.1)
```

**Adjustment Parameters**:
- `kAdjustRate = 0.1` (10% per adjustment step)
- `kMinThreshold = 0.5` (tightest allowed clustering)
- `kMaxThreshold = 10.0` (loosest allowed clustering)

**Hysteresis**:
- Adjustment only applies when outside target range
- Prevents oscillation near target count

### Compatibility Distance Metric

**Distance Function**:
- Uses `genetics::compatibility_distance(genome_a, genome_b, config)`
- Weights genes according to `gene_weights` in config
- Returns scalar distance (lower = more similar)

**Clustering Semantics**:
- Distance < threshold: Genomes belong to same species
- Distance >= threshold: Genomes belong to different species
- First genome in species sets representative for distance computation

## Species Change Detection

### New Species

**Trigger**: Genome assigned to `SpeciesId` not in `previous_species_`

**Action**: Emit telemetry event via `context.world().telemetry_system()`

```json
{
  "species_id": 42,
  "population": 15
}
```

**Event Type**: `SPECIES_CREATED`

### Extinct Species

**Trigger**: `SpeciesId` in `previous_species_` but not in current clustering

**Action**: Emit telemetry event via `context.world().telemetry_system()`

```json
{
  "species_id": 7,
  "population": 0
}
```

**Event Type**: `SPECIES_EXTINCT`

**Frequency**: At most once per clustering tick (not per simulation tick in periodic mode)

## Clustering Visualization

```mermaid
flowchart TD
    A[All Genomes] --> B[Genome 1]
    A --> C[Genome 2]
    A --> D[Genome N]
    
    B --> E{Distance to Species 1<br/>< threshold?}
    C --> F{Distance to Species 2<br/>< threshold?}
    D --> G{Distance to Species M<br/>< threshold?}
    
    E -->|Yes| H[Assign to Species 1]
    E -->|No| I[Create Species M+1]
    E --> H
    
    F -->|Yes| J[Assign to Species 2]
    F -->|No| K[Create Species M+2]
    F --> J
    
    G -->|Yes| L[Assign to Species M]
    G -->|No| M[Create Species M+1]
    G --> L
    
    I --> N[Assign to Species M+1]
    K --> O[Assign to Species M+2]
    M --> P[Assign to Species M+1]
    
    N --> Q[Count Species]
    O --> Q
    P --> Q
    H --> Q
    J --> Q
    L --> Q
    
    Q --> R{Count vs Target?}
    R -->|Too Few| S[Decrease Threshold ×0.9]
    R -->|Too Many| T[Increase Threshold ×1.1]
    R -->|OK| U[No Change]
    
    style A fill:#e1f5e9
    style Q fill:#4caf50
    style S fill:#ff9800
    style T fill:#f44336
    style U fill:#607d8b
```

## Data Contracts

### SpeciesIndexSystem ↔ GenomeStorage

**Contract**: System reads all genomes for distance computation.

**Read**:
- `storage.ids()` → List of all genome IDs
- `storage.get(genome_id)` → Individual genome data
- Access pattern: Sequential reads of all genomes each clustering tick

**Write**: None (read-only)

**Guarantees**:
- All genomes in storage considered in clustering
- Genome IDs valid (non-zero)
- Distance computations consistent with repro config

### SpeciesIndexSystem ↔ TelemetrySystem

**Contract**: System emits species change events.

**Access**: Via `context.world().telemetry_system()` during `tick()`

**Emitted Events**:
- `SPECIES_CREATED`: New species emergence
- `SPECIES_EXTINCT`: Species extinction (population → 0)

**Change Detection**:
- Compare `previous_species_` set to current species set
- Emit only for changed species (not all species every tick)

**Data Format**:

```json
{
  "species_id": 42,
  "population": 15
}

{
  "species_id": 7,
  "population": 0
}
```

**Guarantees**:
- Events emitted only if `TelemetrySystem` is accessible via `SimulationWorld`
- Species IDs stable after clustering (not transient)
- Population counts accurate for current clustering tick

### SpeciesIndexSystem ↔ SimulationWorld

**Contract**: System is accessible to other systems via `SimulationWorld`.

**Access Pattern**:

```cpp
auto* system = context.world().species_index_system();
if (system != nullptr) {
    SpeciesId species_id = system->get_species(genome_handle.id);
}
```

**Guarantees**:
- Pointer valid if system registered with scenario
- Species IDs consistent with last clustering run
- Query returns 0 for unknown/unassigned genomes

## Dependencies

### Internal Dependencies

- `evolution/genetics/genome_storage.h`: Genome data access
- `evolution/genetics/genome_ops.h`: Distance computation
- `evolution/sim/telemetry_system.h`: Event emission
- `evolution/sim/simulation_world.h`: World access for telemetry and self-reference

### External Dependencies

- **EnTT**: ECS framework (registry context)
- **spdlog**: Logging (info-level when `verbose_logs` enabled, debug-level otherwise)
- **Standard Library**: `<unordered_map>`, `<unordered_set>`, `<vector>`

## Extension Points

### Custom Clustering Algorithms

**Replace Greedy Assignment**:
- Modify `UpdateClustering()` to use k-means or hierarchical clustering
- Maintain same API (`get_species()`, `species_count()`)
- Update complexity documentation accordingly

**Adaptive Threshold Strategy**:
- Replace linear adjustment with PID controller
- Add hysteresis parameters (deadband size)
- Consider fitness diversity metrics in adjustment

### Species Metadata

**Add Species Descriptors**:
- Store representative genome per species
- Track species creation time, extinction time
- Maintain per-species fitness statistics

## Performance Considerations

### Optimization Strategies

- **Genome List Caching**: Cache `storage.ids()` in `genome_list_` to avoid repeated calls
- **Distance Memoization**: Cache computed distances (future optimization)
- **Periodic Execution**: Configure `update_interval_s > 0` to skip ticks (default 5.0s in scenario)

### Bottlenecks

- **All-vs-All Distance**: O(N²) scaling, prohibitive for N > 10k genomes
- **Threshold Adjustment**: Frequent updates may oscillate around target
- **Species Change Detection**: Set operations O(S) where S = species count

**Recommended Mitigation**:
- Periodic clustering (configured via `species_index_interval_s` in scenario)
- Incremental distance updates (only for new genomes)
- Sparse distance matrix (exploit compatibility function properties)

## Testing Strategy

- **Unit Tests**:
  - Threshold adjustment logic
  - Species change detection (previous vs current)
  - Query API with known genome IDs
  - Periodic execution accumulator behavior
- **Integration Tests**:
  - Full clustering with genome storage
  - Species ID assignment consistency
  - Telemetry event emission via SimulationWorld
- **Determinism Tests**:
  - Same input → identical species assignments
  - Reproducible threshold adjustments
- **Performance Tests**:
  - 1k genomes at 60 Hz tick cadence
  - 10k genomes (stress test clustering time)
  - Periodic mode vs every-tick mode overhead comparison

## Related Documentation

- [Genome Module](./genome.md) - Genome storage and distance computation
- [Data Contracts](../data-contracts/genetics.md) - Species indexing data flows
- [Core Simulation Module](./core_simulation.md) - System execution infrastructure
