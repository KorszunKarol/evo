# Module: Environment Systems

## Overview

The environment module provides terrain generation, soil nutrient simulation, plant lifecycle management, and feeding interactions. These systems create a living world where creatures can graze, plants grow and reproduce, and resources cycle through the ecosystem.

All environment services (terrain, soil, biomes, water, spatial indexes) are owned by `SimulationWorld` as `unique_ptr<>` members and accessed via `context.world()` rather than `registry.ctx<T>()`.

## Files

- `sim/include/evolution/sim/environment/environment.h`
- `sim/src/environment/environment.cpp`
- `sim/include/evolution/sim/environment/environment_bootstrap.h`
- `sim/src/environment/environment_bootstrap.cpp`
- `sim/include/evolution/sim/environment/soil_system.h`
- `sim/src/environment/soil_system.cpp`
- `sim/include/evolution/sim/environment/soil_volume.h`
- `sim/src/environment/soil_volume.cpp`
- `sim/include/evolution/sim/environment/plant_systems.h`
- `sim/src/environment/plant_systems.cpp`
- `sim/include/evolution/sim/environment/feeding_system.h`
- `sim/src/environment/feeding_system.cpp`
- `sim/include/evolution/sim/environment/creature_spatial_index.h`
- `sim/src/environment/creature_spatial_index.cpp`
- `sim/include/evolution/sim/environment/service_adapters.h`

## Key Types

### SimulationWorld

**Purpose**: Typed facade over runtime world services and derived-state access. Systems should prefer this over reaching into `registry.ctx()` directly.

**Service Access**:
```cpp
context.world().terrain()
context.world().soil_grid()
context.world().soil_volume()
context.world().biome_map()
context.world().water_map()
context.world().plant_spatial_index()
context.world().creature_spatial_index()
context.world().plant_species_registry()
context.world().evolution_tuning()
context.world().feeding_statistics()
context.world().environment_stats()
```

**Ownership**: All services are stored as `unique_ptr<>` members. `SimulationWorld` is accessed via `SimulationContext::world()`.

**EvolutionTuning**: Stored in `SimulationWorld` and provides runtime tuning parameters to downstream systems:
- `basal_rate_scale` (default 8.0): Multiplier on basal metabolic drain
- `max_age_seconds` (default 160.0): Maximum creature lifespan
- `starting_energy_fraction` (default 0.40): Fraction of max energy at spawn
- `heritable_diet` (default true): Whether diet type is inherited from parents
- `forage_radius` (default 128.0): Maximum forage search radius

### Terrain

**Purpose**: Deterministic heightfield representing the simulation world surface.

**Public API**:
```cpp
explicit Terrain(const TerrainConfig& config);
double height(double x, double z) const noexcept;
Vec3 normal(double x, double z) const noexcept;
double min_y() const noexcept;
double max_y() const noexcept;
int width() const noexcept;
int height_cells() const noexcept;
double cell_size() const noexcept;
const std::vector<double>& samples() const noexcept;
```

**Parameters**:
- `TerrainConfig`:
  - `width_cells`, `height_cells`: Grid resolution (default: 512x512)
  - `cell_size`: World-space distance between samples (default: 1.0m)
  - `elevation_scale`: Maximum height amplitude (default: 20.0m)
  - `seed`: Deterministic noise seed (default: 1337)
  - `octaves`, `base_frequency`, `lacunarity`, `gain`: Fractal noise parameters

**Returns**:
- `height()`: Terrain elevation at (x, z) in meters
- `normal()`: Unit-length surface normal vector
- `min_y()` / `max_y()`: Bounding height range

**Implementation Details**:
- Uses Perlin-style noise with multiple octaves
- Bilinear interpolation for continuous queries
- Central differences for normal computation
- Clamps queries outside domain to edge values

**Thread Safety**: Read-only queries are thread-safe; construction is not thread-safe.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<Terrain>`, accessed via `context.world().terrain()`.

### SoilGrid

**Purpose**: 2D nutrient field consumed by plants and regenerated over time.

**Public API**:
```cpp
explicit SoilGrid(const SoilConfig& config);
const SoilConfig& config() const noexcept;
int width() const noexcept;
int height() const noexcept;
double cell_size() const noexcept;
float& at(int ix, int iz) noexcept;
float at(int ix, int iz) const noexcept;
float sample(double x, double z) const noexcept;
void diffuse(double dt) noexcept;
void regenerate(double dt) noexcept;
void regenerate_by_biome(double dt, const BiomeMap& biome_map,
                         const std::array<float, 4>& regen_rates,
                         const std::array<float, 4>& baselines,
                         double climate_mult) noexcept;
void precompute_biome_indices(const BiomeMap& biome_map) noexcept;
double mean_nutrient() const noexcept;
```

**Parameters**:
- `SoilConfig`:
  - `width_cells`, `height_cells`: Grid resolution (default: 256x256)
  - `cell_size`: World-space cell size (default: 2.0m)
  - `max_nutrient`: Upper bound per cell (default: 10.0)
  - `diffusion_rate`: Diffusion coefficient (default: 0.5)
  - `regeneration_rate`: Baseline regen per second (default: 0.05)
  - `baseline_nutrient`: Floor value maintained (default: 4.0)

**Returns**:
- `at()`: Direct cell access (mutable)
- `sample()`: Bilinearly interpolated value at world position
- `mean_nutrient()`: Arithmetic mean across all cells

**Implementation Details**:
- Five-point stencil diffusion with reflective boundaries
- Separate scratch buffer to avoid allocations during diffusion
- Clamps values to [0, max_nutrient] after each step
- Supports biome-specific regeneration via `regenerate_by_biome()`
- Per-cell biome index cache for hot regeneration loops

**Thread Safety**: Not thread-safe; mutations occur during `SoilSystem::tick()`.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<SoilGrid>`, accessed via `context.world().soil_grid()`.

### SoilVolume

**Purpose**: 3D voxel-based soil field used for volumetric nutrient sampling.

**Public API**:
```cpp
explicit SoilVolume(const SoilVolumeConfig& config);
SoilVoxelRef at(int x, int y, int z);
SoilVoxel at(int x, int y, int z) const;
SoilVoxel sample(const Vec3& pos) const;
void diffuse(double dt);
void regenerate(double dt, const BiomeMap* biome_map, double climate_mult);
double mean_nitrogen() const noexcept;
void precompute_biome_indices(const BiomeMap& biome_map);
int width() const;
int height() const;
int depth() const;
double voxel_size() const;
```

**Parameters**:
- `SoilVolumeConfig`:
  - `width`, `height`, `depth`: Voxel grid dimensions (default: 64x16x64)
  - `voxel_size`: World-space voxel size in meters (default: 1.0)
  - `diffusion_rate`: Diffusion coefficient (default: 0.1)

**Returns**:
- `sample()`: Trilinearly interpolated `SoilVoxel`
- `at()`: `SoilVoxelRef` (mutable) or `SoilVoxel` (const)
- `width()/height()/depth()`: Grid dimensions
- `voxel_size()`: World-space voxel size

**Implementation Details**:
- SoA storage (separate nitrogen, phosphorus, potassium, pH, water vectors) for SIMD-friendly diffusion
- Only nitrogen is actively diffused/regenerated; other fields exist for API compatibility
- Diffusion uses a scratch buffer to avoid read/write conflicts
- Per-column biome index cache for regeneration loops

**Thread Safety**: Not thread-safe; mutations occur during `SoilSystem::tick()`.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<SoilVolume>`, accessed via `context.world().soil_volume()`.

### BiomeMap

**Purpose**: Deterministic biome classification sampled by environment and gameplay systems.

**Public API**:
```cpp
explicit BiomeMap(const BiomeConfig& config, const Terrain& terrain);
BiomeId sample(double x, double z) const noexcept;
int width() const noexcept;
int height() const noexcept;
double cell_size() const noexcept;
```

**Parameters**:
- `BiomeConfig`:
  - `width_cells`, `height_cells`, `cell_size`: Match the terrain grid.
  - `seed`: Noise seed (defaults to terrain seed for consistency).
  - `biome_count`: Number of biomes to generate (2-4).
  - `octaves`, `base_frequency`, `lacunarity`, `gain`: Fractal noise controls.
  - `elevation_bias`, `alpine_threshold`: Optional bias toward alpine biome on high terrain.

**Usage**:
- `SoilGrid::regenerate_by_biome()` queries BiomeMap for per-cell regen rates.
- Plant seeding/growth logic gates species by biome mask bits.
- Viewer overlays colorize the terrain mesh by sampled biome.

**Thread Safety**: Read-only queries are thread-safe; construction occurs inside environment bootstrap.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<BiomeMap>`, accessed via `context.world().biome_map()`.

### WaterMap

**Purpose**: Encodes water depth, river channels, and shoreline distance derived from the terrain.

**Public API**:
```cpp
explicit WaterMap(const WaterConfig& config, const Terrain& terrain);
double depth(double x, double z) const noexcept;
double shore_distance(double x, double z) const noexcept;
bool is_water(double x, double z) const noexcept;
double water_level() const noexcept;
double shore_band_max() const noexcept;
int width() const noexcept;
int height() const noexcept;
double cell_size() const noexcept;
```

**Parameters**:
- `WaterConfig`:
  - Grid sizing matches terrain.
  - `water_level_percentile`: Percentile of terrain heights used as lake level.
  - `min_flow_accumulation`, `river_depth_scale`, `river_width_sigma`: Flow accumulation thresholds for carving rivers.
  - `shore_band_max`: Depth classified as shoreline (for plant spawning rules).

**Usage**:
- Plant spawning separates aquatic/shoreline/terrestrial species using `depth()` and `shore_distance()`.
- Viewer renders a translucent water surface using `water_level()` together with the depth field.
- Future climate systems can derive humidity or evaporation metrics from depth/shore distance.

**Thread Safety**: Read-only queries are thread-safe after construction.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<WaterMap>`, accessed via `context.world().water_map()`.

### PlantSpatialIndex

**Purpose**: Uniform-grid spatial hash for efficient plant neighbor queries.

**Public API**:
```cpp
explicit PlantSpatialIndex(double cell_size = 4.0,
                           int grid_dim_x = 256,
                           int grid_dim_z = 256) noexcept;
void clear() noexcept;
void rebuild(entt::registry& registry);
template <typename Func>
void for_each_in_radius(entt::registry& registry, const Vec3& position, double radius, Func&& func) const;
```

**Parameters**:
- `cell_size`: Grid cell edge length in meters (default: 4.0m)
- `grid_dim_x`, `grid_dim_z`: Grid dimensions for bounded lookup

**Usage Pattern**:
```cpp
auto* index = context.world().plant_spatial_index();
index->for_each_in_radius(registry, position, 2.0, [](entt::entity plant, double dist_sq) {
});
```

**Complexity**:
- `rebuild()`: O(N) where N = plant count
- `for_each_in_radius()`: O(K) where K = plants in radius (amortized O(1) per plant)

**Thread Safety**: Not thread-safe; rebuilds occur during `DerivedStateRefreshSystem` in Accounting stage.

**Rebuild**: Index is rebuilt by `DerivedStateRefreshSystem` each tick before feeding queries run.

**Seeding Safeguards**:
- Plant seeding uses density checks via `PlantSpatialIndex` before spawning.
- A global plant cap (20k) throttles seeding probability near capacity.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<PlantSpatialIndex>`, accessed via `context.world().plant_spatial_index()`.

### CreatureSpatialIndex

**Purpose**: Uniform-grid spatial hash for efficient creature neighbor queries (used by predation and spatial reasoning).

**Public API**:
```cpp
explicit CreatureSpatialIndex(double cell_size = 4.0) noexcept;
void clear() noexcept;
void rebuild(entt::registry& registry);
template <typename Func>
void for_each_in_radius(entt::registry& registry, const Vec3& position, double radius, Func&& func) const;
```

**Parameters**:
- `cell_size`: Grid cell edge length in meters (default: 4.0m)

**Usage Pattern**:
```cpp
auto* index = context.world().creature_spatial_index();
index->for_each_in_radius(registry, position, engage_distance,
    [&](entt::entity prey_entity, double dist_sq) {
    });
```

**Implementation Details**:
- Uses `unordered_map<CellKey, vector<entity>>` with a hash-based spatial grid
- Filters candidates to those with valid `TransformComponent` and `MetabolismComponent` with `energy > 0`
- 3D distance check (x, y, z) unlike `PlantSpatialIndex` which uses planar (x, z) distance

**Complexity**:
- `rebuild()`: O(N) where N = creature count
- `for_each_in_radius()`: O(K) where K = creatures in radius

**Thread Safety**: Not thread-safe; rebuilds occur during `DerivedStateRefreshSystem`.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<CreatureSpatialIndex>`, accessed via `context.world().creature_spatial_index()`.

### PlantSpeciesRegistry

**Purpose**: Registry of plant species definitions providing species lookup and default MVP species.

**Public API**:
```cpp
PlantSpeciesRegistry();
const PlantSpecies& get(std::uint8_t id) const noexcept;
std::size_t count() const noexcept;
```

**PlantSpecies Definition**:
```cpp
struct PlantSpecies {
    std::uint8_t id{0};
    double growth_rate{2.0};
    double max_energy{20.0};
    double radius{0.6};
    double seed_interval{20.0};
    double seed_radius{6.0};
    double establish_prob{0.65};
    std::uint8_t biome_mask{0xFF};
    std::uint8_t zone_mask{0x04};
    double aquatic_depth_min{0.5};
    double shoreline_depth_max{1.2};
    double shoreline_distance_min{0.0};
    double shoreline_distance_max{8.0};
};
```

**Storage**: Owned by `SimulationWorld` as `unique_ptr<PlantSpeciesRegistry>`, accessed via `context.world().plant_species_registry()`.

### EnvironmentStats

**Purpose**: Maintains aggregated telemetry (per-biome biomass, per-species counts, soil mean, land coverage) for HUDs and logging.

**Structure**:
```cpp
struct EnvironmentStats {
    std::array<double, 4> biome_biomass;
    std::array<std::uint32_t, 5> species_counts;
    double total_biomass;
    double soil_mean;
    double land_fraction;
    void reset() noexcept;
};
```

**Usage**:
- `update_environment_stats(entt::registry&, SimulationWorld&)` populates or refreshes the struct from the current state.
- `StatsSystem` calls the helper before emitting logs so headless runs capture up-to-date telemetry.
- The render client queries `EnvironmentStats` every frame to display soil averages, biome biomass, species counts, and land/water coverage.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<EnvironmentStats>`, accessed via `context.world().environment_stats()`.

## Systems

### EnvironmentBootstrapSystem

**Purpose**: One-time initialization of terrain, soil, biome map, water map, plant species registry, and spatial indexes.

**Public API**:
```cpp
void initialize_environment(entt::registry& registry, SimulationWorld& world, const EnvironmentConfig& config);
void seed_initial_plants(entt::registry& registry, SimulationWorld& world, const EnvironmentConfig& config);
```

**Responsibilities**:
- Generate terrain heightfield from noise
- Create soil grid and/or soil volume based on `SoilMode`
- Create biome map and water map
- Initialize `PlantSpeciesRegistry` and `EvolutionTuning`
- Initialize spatial indexes (`PlantSpatialIndex`, `CreatureSpatialIndex`)
- Store all services in `SimulationWorld` (not registry context)
- Seed initial plants across the terrain

**Configuration**:
- `EnvironmentConfig` bundles `TerrainConfig`, `SoilConfig`, `BiomeConfig`, `WaterConfig`, `PlantBootstrapConfig`, `SoilMode`, and spatial index parameters
- `SoilMode::Volume3D` (default) enables 3D soil only; `SoilMode::Legacy2D` enables 2D grid

**Thread Safety**: Not thread-safe; must run before other environment systems.

### SoilSystem

**Purpose**: Updates soil nutrient diffusion and regeneration each tick.

**Public API**:
```cpp
explicit SoilSystem(double diffusion_scale = 1.0,
                    double regeneration_scale = 1.0,
                    double day_length = 600.0) noexcept;
void tick(SimulationContext& context) override;
std::string_view name() const override;
void set_diffusion_scale(double scale) noexcept;
void set_regeneration_scale(double scale) noexcept;
void set_day_length(double day_length) noexcept;
void set_tick_interval(double interval) noexcept;
```

**Responsibilities**:
- Access `SoilGrid` and/or `SoilVolume` via `context.world()`
- Call diffusion and regeneration periodically (sub-sampled via tick interval)
- Uses biome-specific regeneration rates with day/night climate multiplier when `BiomeMap` is present
- Falls back to uniform regeneration if biome map is absent

**Performance**: O(WxH) for SoilGrid, O(WxHxD) for SoilVolume; sub-sampled to reduce frequency.

### PlantGrowthSystem

**Purpose**: Updates plant energy from soil nutrients and light.

**Public API**:
```cpp
explicit PlantGrowthSystem(double nutrient_to_energy = 1.0) noexcept;
void tick(SimulationContext& context) override;
std::string_view name() const override;
void set_conversion(double scale) noexcept;
```

**Responsibilities**:
- Sample soil nutrients at plant position (prefers `SoilVolume::sample()` when available, falls back to `SoilGrid::sample()`)
- Increase plant energy: `energy += min(growth_rate * dt * soil_factor, max_energy)`
- Clamp energy to valid range

**Component Requirements**: `TransformComponent`, `PlantComponent`

**Data Flow**:
- Reads: `TransformComponent::position`, `PlantComponent::energy`, `SoilVolume`/`SoilGrid` via `context.world()`
- Writes: `PlantComponent::energy`

### PlantSeedingSystem

**Purpose**: Spawns new plants when parent plants accumulate sufficient energy.

**Public API**:
```cpp
struct Tuning {
    unsigned int seed{0xC0FFEEU};
    double update_interval_s{1.0};
};
PlantSeedingSystem() noexcept;
explicit PlantSeedingSystem(Tuning tuning) noexcept;
explicit PlantSeedingSystem(unsigned int seed) noexcept;
void tick(SimulationContext& context) override;
std::string_view name() const override;
void reseed(unsigned int seed) noexcept;
```

**Responsibilities**:
- Check `PlantComponent::seed_timer >= seed_interval`
- If `energy >= seed_min_energy`: sample random position within `seed_radius`
- Test terrain slope, soil availability, biome mask, and water zone compatibility
- Spawn new plant entity with `seed_cost` deducted from parent
- Reset parent's `seed_timer`
- Uses `PlantSpeciesRegistry` via `context.world()` for species-specific parameters

**Component Requirements**: `TransformComponent`, `PlantComponent`, `PlantSeedParams`

**Spawn Logic**:
- Random angle and distance within `seed_radius`
- Terrain slope check (reject if too steep)
- Soil availability check (reject if depleted)
- Biome mask and water zone check via `species_allows_location()`
- `establish_probability` chance to succeed

### PlantCleanupSystem

**Purpose**: Removes dead plants after a delay period.

**Public API**:
```cpp
PlantCleanupSystem() = default;
void tick(SimulationContext& context) override;
std::string_view name() const override;
```

**Responsibilities**:
- Track plants with `PlantComponent::alive == false`
- Accumulate `PlantComponent::time_since_depleted`
- After `cleanup_delay` seconds, destroy entity
- Prevents immediate removal to allow decomposition effects

**Component Requirements**: `PlantComponent`

### FeedingSystem

**Purpose**: Transfers energy from plants or prey to feeders based on diet.

**Public API**:
```cpp
struct Tuning {
    bool enable_debug{true};
    double debug_interval_s{1.0};
    double predation_damage_scale{1.0};
    double predation_conversion_efficiency_scale{1.0};
    double pursuit_timeout_scale{1.0};
    double attack_cooldown_scale{1.0};
};
FeedingSystem() noexcept;
explicit FeedingSystem(const Tuning& tuning) noexcept;
void tick(SimulationContext& context) override;
std::string_view name() const override;
```

**Responsibilities**:
- Access `PlantSpatialIndex` and `CreatureSpatialIndex` via `context.world()`
- For herbivores: query `PlantSpatialIndex` for plants near each herbivore
- If distance <= `reach + plant.radius`: transfer energy from plants
- For carnivores: use `CreatureSpatialIndex` to find prey within `engage_distance`
- Manage pursuit state via `PursuitComponent` (target selection, timeout, disengage)
- Apply predation damage via `CombatComponent::attack_power` scaled by `Tuning::predation_damage_scale`
- Track prey health via `HealthComponent` (prey killed when health <= 0)
- Signal threats to prey via `ThreatComponent` (attacker entity and threat direction)
- Transfer rate on kill: `prey_metabolism.energy * conversion_efficiency * predation_conversion_efficiency_scale`
- Apply attack cooldowns via `CombatComponent::attack_timer`
- Clear stale `ThreatComponent` markers from invalid attackers each tick
- Update `MemoryComponent::last_feed_bearing` and `ticks_since_feed` on successful feeds
- Emit feeding telemetry via `TelemetrySystem` when available

**Decision Integration**:
- Reads `DecisionSnapshot` from `context.decisions()` for each entity
- When `decision_ptr->fresh_this_tick` is true, herbivores require `decision_ptr->eat` to feed
- Falls back to `FeedingIntent::request_eat` when no fresh brain decision exists
- Carnivores use `decision_ptr->attack` to gate attack actions

**Component Requirements**:
- Herbivore: `TransformComponent`, `MetabolismComponent`, `FeedingIntent`, `DietComponent`
- Carnivore: `TransformComponent`, `MetabolismComponent`, `FeedingIntent`, `DietComponent`, `CombatComponent`, `PursuitComponent`
- Prey: `TransformComponent`, `MetabolismComponent`, `HealthComponent`
- Optional: `MemoryComponent`, `HeadingComponent`, `GenomeHandleComponent`, `ThreatComponent`

**Data Flow**:
- Reads: `PlantSpatialIndex`, `CreatureSpatialIndex`, positions, plant energy, prey energy/health, feeding intent, diet type, `DecisionSnapshot`, `CombatComponent`, `PursuitComponent`
- Writes: `MetabolismComponent::energy`, `PlantComponent::energy`, `PlantComponent::alive`, `PlantComponent::time_since_depleted`, `HealthComponent::health`, `CombatComponent`, `PursuitComponent`, `ThreatComponent`, `MemoryComponent`

**Performance**: O(H x P_avg + C x N) where H = herbivores, C = carnivores, N = prey candidates.

## Components

### PlantComponent

**Structure**:
```cpp
struct PlantComponent {
    std::uint8_t species_id{0};
    double energy{10.0};
    double max_energy{20.0};
    double growth_rate{2.0};
    double radius{0.6};
    double seed_interval{20.0};
    double seed_timer{0.0};
    double time_since_depleted{0.0};
    double cleanup_delay{10.0};
    bool alive{true};
};
```

**Data Contract**:
- **Read by**: FeedingSystem, PlantGrowthSystem, PlantSeedingSystem, PlantCleanupSystem
- **Written by**: PlantGrowthSystem (energy), PlantSeedingSystem (energy, timer), FeedingSystem (energy, alive, time_since_depleted), PlantCleanupSystem (time_since_depleted, entity destruction)
- **Thread Safety**: Not thread-safe

### PlantSeedParams

**Structure**:
```cpp
struct PlantSeedParams {
    double seed_min_energy{12.0};
    double seed_cost{4.0};
    double seed_radius{6.0};
    double establish_probability{0.65};
};
```

**Data Contract**:
- **Read by**: PlantSeedingSystem
- **Written by**: Spawn systems (initialization)
- **Thread Safety**: Immutable after creation

### FeedingIntent

**Structure**:
```cpp
struct FeedingIntent {
    bool request_eat{true};
    double reach{1.5};
    double rate{6.0};
};
```

**Data Contract**:
- **Read by**: FeedingSystem (fallback when no fresh `DecisionSnapshot`)
- **Written by**: Brain systems (future), spawn systems (initialization)
- **Thread Safety**: Not thread-safe

### DietComponent

**Structure**:
```cpp
enum class DietType : std::uint8_t { Herbivore = 0, Carnivore = 1 };
struct DietComponent {
    DietType type{DietType::Herbivore};
};
```

**Data Contract**:
- **Read by**: FeedingSystem (selects plant vs prey logic)
- **Written by**: Spawn systems
- **Thread Safety**: Not thread-safe

### CombatComponent

**Structure**:
```cpp
struct CombatComponent {
    double attack_cooldown{1.0};
    double attack_timer{0.0};
    entt::entity target{entt::null};
    double damage_dealt{0.0};
    double attack_power{12.0};
    double attack_reach{1.5};
    double conversion_efficiency{0.65};
};
```

**Data Contract**:
- **Read by**: FeedingSystem (attack gating, damage calculation, energy conversion)
- **Written by**: FeedingSystem (timer, target, damage_dealt)
- **Thread Safety**: Not thread-safe

### PursuitComponent

**Structure**:
```cpp
struct PursuitComponent {
    entt::entity target_entity{entt::null};
    double pursuit_time{0.0};
    double max_pursuit_time{5.0};
    double engage_distance{64.0};
};
```

**Data Contract**:
- **Read by**: FeedingSystem (predation state, engage range)
- **Written by**: FeedingSystem (target, pursuit_time, disengage)
- **Thread Safety**: Not thread-safe

### HealthComponent

**Structure**:
```cpp
struct HealthComponent {
    double health{100.0};
    double max_health{100.0};
    double regen_rate{0.0};
};
```

**Data Contract**:
- **Read by**: FeedingSystem (prey viability, kill check)
- **Written by**: FeedingSystem (damage application)
- **Thread Safety**: Not thread-safe

### ThreatComponent

**Structure**:
```cpp
struct ThreatComponent {
    entt::entity attacker_entity{entt::null};
    Vec3 threat_direction{0.0, 0.0, 0.0};
};
```

**Data Contract**:
- **Read by**: Brain systems (flight behavior)
- **Written by**: FeedingSystem (applied to prey when targeted), FeedingSystem (cleared on disengage or invalid attacker)
- **Thread Safety**: Not thread-safe

### MemoryComponent

**Structure**:
```cpp
struct MemoryComponent {
    double last_feed_bearing{0.0};
    std::uint32_t ticks_since_feed{0};
    double last_threat_bearing{0.0};
};
```

**Data Contract**:
- **Read by**: BrainInferenceSystem (as extra inputs)
- **Written by**: FeedingSystem (on successful feed), BrainInferenceSystem (threat perception)
- **Thread Safety**: Not thread-safe

### HerbivoreTag

**Structure**:
```cpp
struct HerbivoreTag {};
```

**Purpose**: Empty tag component marking entities that can consume plants.

**Data Contract**:
- **Read by**: FeedingSystem (for filtering herbivores)
- **Written by**: Spawn systems
- **Thread Safety**: Not applicable (tag only)

### CarnivoreTag

**Structure**:
```cpp
struct CarnivoreTag {};
```

**Purpose**: Empty tag component marking entities that can consume other entities.

**Data Contract**:
- **Read by**: FeedingSystem (for filtering carnivores, excluding carnivores as valid prey)
- **Written by**: Spawn systems
- **Thread Safety**: Not applicable (tag only)

## Data Contracts

### Terrain to Physics

**Contract**: Physics backend queries terrain height/normal for ground collisions.

**Data Flow**:
- Physics reads: `context.world().terrain()` (if present)
- Fallback: Uses `ground_height` plane if terrain absent
- Query pattern: `terrain->height(x, z)` and `terrain->normal(x, z)`

**Lifetime**: Terrain created once during bootstrap, persists for simulation lifetime.

### Plants to Soil

**Contract**: Plants sample soil nutrients for growth.

**Data Flow**:
- PlantGrowthSystem reads: `context.world().soil_volume()->sample(pos)` when available (fallback: `context.world().soil_grid()->sample(x, z)`)
- Future: Plants may consume soil nutrients (not implemented in v1)

**Synchronization**: Soil updates occur before plant growth in system order.

### Feeding to Plants to Metabolism

**Contract**: Feeding transfers energy from plants or prey based on diet.

**Data Flow**:
- FeedingSystem reads: `DecisionSnapshot::eat` (from `context.decisions()`) when `fresh_this_tick` is true; falls back to `FeedingIntent::request_eat`
- FeedingSystem reads: `DietComponent::type`, `PlantComponent::energy`, prey `MetabolismComponent::energy`, prey `HealthComponent::health`
- FeedingSystem reads: `CombatComponent::attack_power`, `conversion_efficiency` for predation damage scaling
- FeedingSystem reads: `PlantSpatialIndex` and `CreatureSpatialIndex` via `context.world()`
- FeedingSystem writes: `PlantComponent::energy` or prey `MetabolismComponent::energy` (decreased)
- FeedingSystem writes: predator `MetabolismComponent::energy` (increased)
- FeedingSystem writes: prey `HealthComponent::health` (damage), `ThreatComponent` (threat signal)
- Guarantee: Energy never < 0; predator energy clamped to `max_energy`

**Energy Conservation**: Energy transferred atomically; no loss during transfer.

### SpatialIndexes to Plants/Creatures

**Contract**: Indexes rebuilt each tick from current entity state.

**Data Flow**:
- `DerivedStateRefreshSystem` (Accounting stage) rebuilds `PlantSpatialIndex` and `CreatureSpatialIndex` each tick via `context.world()`
- Indexes store entity IDs, queries positions and components from registry
- `PlantSpatialIndex` filters to alive plants; `CreatureSpatialIndex` filters to entities with positive energy

**Rebuild Frequency**: Once per tick (before feeding system runs).

## Service Adapters

The module provides adapter classes that wrap world services behind interfaces:

- **SoilGridField** / **SoilVolumeField**: Implement `ISoilField` interface for nutrient sampling and consumption
- **PlantSpatialQueryAdapter**: Implements `IPlantIndex` interface for radius queries against `PlantSpatialIndex`

These adapters decouple phenotype and brain systems from concrete environment types.

## Performance Characteristics

### Time Complexity

- **Terrain::height()**: O(1) - bilinear interpolation
- **SoilGrid::diffuse()**: O(WxH) - five-point stencil
- **SoilVolume::diffuse()**: O(WxHxD) - 6-neighbor stencil
- **PlantGrowthSystem::tick()**: O(N) where N = plant count
- **PlantSeedingSystem::tick()**: O(N) with occasional spawns
- **FeedingSystem::tick()**: O(H x P_avg + C x N) where H = herbivores, C = carnivores, N = prey candidates

### Space Complexity

- **Terrain**: O(WxH) height samples
- **SoilGrid**: O(WxH) nutrient values + scratch buffer
- **SoilVolume**: O(WxHxD) SoA voxel values + scratch buffer
- **PlantSpatialIndex**: O(N) where N = plant count
- **CreatureSpatialIndex**: O(N) where N = creature count

### Optimization Strategies

- Soil diffusion sub-sampled (runs every N ticks)
- Plant spatial index rebuilt by `DerivedStateRefreshSystem` once per tick
- Creature spatial index rebuilt alongside plant index
- Bilinear interpolation for continuous queries (no discrete lookups)

## Testing Strategy

- **Unit tests**: Terrain height/normal correctness, soil diffusion mass conservation
- **Integration tests**: Plant growth from soil, feeding energy transfer, seeding spawns, predation damage and energy conversion
- **Performance tests**: 10k plants + 1k herbivores at 60 Hz

## Future Extensions

- Biome-specific soil regeneration rates (partially implemented)
- Plant species with different growth rates (implemented via `PlantSpeciesRegistry`)
- Decomposition returning nutrients to soil
- Seasonal effects on growth rates
- Water simulation affecting plant growth

## Related Documentation

- [Components Module](./components.md) - Component definitions
- [Physics System Module](./physics_system.md) - Terrain collision integration
- [Core Simulation Module](./core_simulation.md) - System execution infrastructure
