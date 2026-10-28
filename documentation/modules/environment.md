# Module: Environment Systems

## Overview

The environment module owns terrain, soil mineral nitrogen and water, discrete plant organisms, spatial plant aggregates, feeding harvest, and nutrient return. The default V2 path separates external primary energy from matter: light creates plant chemical energy, while nitrogen, water, phenotype, local light/space, and remaining plant capacity constrain capture.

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
- `sim/include/evolution/sim/environment/ecology.h`
- `sim/include/evolution/sim/environment/feeding_system.h`
- `sim/src/environment/feeding_system.cpp`
- `sim/include/evolution/sim/digestion_system.h`
- `sim/src/digestion_system.cpp`
- `sim/include/evolution/sim/energy_economy.h`
- `sim/src/energy_economy.cpp`
- `sim/include/evolution/sim/environment/creature_spatial_index.h`
- `sim/src/environment/creature_spatial_index.cpp`
- `sim/include/evolution/sim/environment/service_adapters.h`

## Authoritative Stock-Flow Model

| State | Unit | Authority | Main flows |
|---|---|---|---|
| Edible plant shoot energy | EU | `PlantComponent::energy` | external light capture; funded establishment; herbivore harvest; seed transfer; cleanup export |
| Protected plant reserve energy | EU | `PlantComponent::resprout_reserve_energy` | funded establishment; NPP refill after shoot capacity; internal resprout transfer from a full reserve; cleanup export |
| Plant shoot/reserve nitrogen | NU | `PlantComponent::nitrogen`, `resprout_reserve_nitrogen` | soil uptake; funded establishment; proportional shoot harvest; internal resprout transfer; cleanup return/export |
| Soil mineral nitrogen | NU | `SoilVolume` mineral-N SoA | finite baseline forcing; diffusion; plant uptake; digestion/death/cleanup return |
| Soil water | water units | `SoilVolume::water` | finite recharge; evaporation; plant uptake |
| Creature gut substrate/N | EU/NU | `DigestionComponent` species lanes | feeding harvest; digestion; death settlement |
| Creature reserve | EU | `MetabolismComponent::energy` | digestion/predation credit; metabolic, locomotion, and hydration dissipation; atomic parental funding at a successful birth |

Energy and nitrogen are audited independently. The current model intentionally has no persistent reproductive or detrital-energy stock and no creature body-nitrogen compartment. Unassimilated chemical energy is dissipated, while gut nitrogen is mineralized locally or explicitly exported when the soil cell cannot accept it. Corpse and patch-memory traces are derived behavioral cues, not additional energy or nutrient stocks.

Edible vegetation has one authority: live positive `PlantComponent::energy`. The resprout reserve is a separate, non-edible stock on the same plant lifecycle owner and is included in EU/NU conservation, but excluded from food availability and patch biomass. `EcoPatchGrid` rebuilds its guild biomass arrays deterministically from actual shoots. Patch biomass is a cadence-bounded cache used for local light/space competition, perception, and telemetry; feeding never consumes a separate patch pool. The grid also derives a fixed-support, zero-padded low-pass biomass field for coarse sensory gradients. That field is observation-only: it cannot be harvested, cannot drive primary production, and exposes no plant or best-patch identity.

## Key Types

### SimulationWorld

**Purpose**: Typed facade over runtime world services and derived-state access. Systems access services exclusively through `context.world()`, never through `registry.ctx<T>()`.

**Service Access** (all return nullable pointers unless marked guaranteed):
```cpp
Terrain* terrain() noexcept;                  // nullable — absent before environment setup
SoilGrid* soil_grid() noexcept;               // nullable — depends on SoilMode
SoilVolume* soil_volume() noexcept;            // nullable — depends on SoilMode
BiomeMap* biome_map() noexcept;                // nullable — absent before environment setup
WaterMap* water_map() noexcept;                // nullable — absent before environment setup
PlantSpatialIndex* plant_spatial_index() noexcept;      // nullable — absent before environment setup
CreatureSpatialIndex* creature_spatial_index() noexcept; // nullable — absent before environment setup
PlantSpeciesRegistry* plant_species_registry() noexcept; // nullable — absent before environment setup
EvolutionTuning& evolution_tuning() noexcept;           // guaranteed — always present
FeedingStatistics& feeding_statistics() noexcept;        // guaranteed — always present
EnvironmentStats* environment_stats() noexcept;          // nullable — created on demand
TelemetrySystem* telemetry_system() noexcept;            // nullable — disabled when not configured
const SpeciesIndexSystem* species_index_system() const noexcept; // nullable — disabled when not configured
PopulationMonitor* population_monitor() noexcept;        // nullable — disabled when not configured
EcologicalMemoryField* ecological_memory() noexcept;     // nullable — created on demand
LineageRegistry* lineage_registry() noexcept;            // nullable — created on demand
const EcologicalSelectionConfig& ecological_selection_config() const noexcept; // guaranteed — always present
AdaptiveControlState* adaptive_control_state() noexcept; // nullable — disabled when not configured
```

**Ownership**: All services are stored as `unique_ptr<>` members. `SimulationWorld` is accessed via `SimulationContext::world()`.

**Nullability Rules**:
- **Guaranteed after `setup_scenario()`**: `terrain()`, `plant_spatial_index()`, `creature_spatial_index()`, `evolution_tuning()`, `feeding_statistics()`, `ecological_selection_config()`
- **Conditionally present**: `soil_grid()` or `soil_volume()` (depends on `SoilMode`), `biome_map()`, `water_map()`
- **Nullable — check before use**: `telemetry_system()`, `species_index_system()`, `population_monitor()`, `adaptive_control_state()`, `environment_stats()`, `ecological_memory()`, `lineage_registry()`

**EvolutionTuning**: Stored in `SimulationWorld` and provides runtime tuning parameters to downstream systems:
- `basal_rate_scale` (default 2.0): Multiplier on basal metabolic drain
- `max_age_seconds` (default 160.0): Maximum creature lifespan
- `starting_energy_fraction` (default 0.70): Fraction of max energy at spawn
- `heritable_diet` (default true): Whether diet type is inherited from parents
- `forage_radius` (default 128.0): Support diameter for the coarse derived vegetation field. It does not grant an exact remote plant query; final approach remains local vision and feeding remains contact-limited.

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
  - `regeneration_rate`: Fractional restoration rate for deficits below the baseline (1/s; default: 0.05)
  - `baseline_nutrient`: External-forcing target, bounded by `max_nutrient` (default: 4.0)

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

**Purpose**: SoA soil field that authoritatively stores mineral nitrogen and plant-available water. The default runtime uses one root-accessible surface layer; the type retains volumetric dimensions for explicit chemistry scenarios.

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
  - `max_nutrient`: Per-voxel mineral-N bound
  - `regeneration_rate`: Fractional restoration of deficits below the biome-adjusted baseline (1/s)
  - `baseline_nutrient`: Mineral-N forcing target

**Returns**:
- `sample()`: Trilinearly interpolated `SoilVoxel`
- `at()`: `SoilVoxelRef` (mutable) or `SoilVoxel` (const)
- `width()/height()/depth()`: Grid dimensions
- `voxel_size()`: World-space voxel size

**Implementation Details**:
- SoA storage (separate nitrogen, phosphorus, potassium, pH, water vectors) for SIMD-friendly diffusion
- Only nitrogen is actively diffused/regenerated; other fields exist for API compatibility
- Regeneration adds only a fraction of the deficit below the biome-adjusted baseline; it does not fill every voxel toward `max_nutrient`
- The energy/nitrogen accounting frame records the actual total mineral N added by this external forcing
- Diffusion uses a scratch buffer to avoid read/write conflicts
- Per-column biome index cache for regeneration loops

**Thread Safety**: Not thread-safe; mutations occur during `SoilSystem::tick()`.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<SoilVolume>`, accessed via `context.world().soil_volume()`.

### Hydration And Plant-Water Ecology

**Purpose**: Optional water-pressure loop that makes water spatially meaningful for both creatures and plants.

**Files**:
- `sim/include/evolution/sim/environment/water_ecology_system.h`
- `sim/src/environment/water_ecology_system.cpp`
- `sim/include/evolution/sim/scenario.h`

**Systems**:
- `SoilWaterSystem`: Relaxes `SoilVolume::water` toward a finite field capacity `max_water * (0.35 + 0.65 * shore_access)` and applies evaporation proportional to current water. Both configured rates are fractional `1/s` rates. It runs before plant growth.
- `HydrationSystem`: Drains creature hydration from basal thirst and movement, refills when a creature is in or near drinkable water, emits drink events, records dehydration pressure, and can kill entities with `DeathCause::DEHYDRATION`.
- `PlantGrowthSystem`: Applies species water-affinity limitation to potential light capture and deducts water in proportion to realized growth.

**Scenario Controls**:
- Preset: `SIM_PRESET=water_ecology`
- Master toggle: `EVOL_WATER_ECOLOGY=1`
- Per-loop toggles: `EVOL_HYDRATION_ENABLED=1`, `EVOL_PLANT_WATER_ENABLED=1`
- Creature stress tuning: `EVOL_THIRST_RATE`, `EVOL_DRINK_RATE`, `EVOL_DRINK_REACH`, `EVOL_DRINK_THRESHOLD`, `EVOL_CRITICAL_THIRST_THRESHOLD`, `EVOL_DEHYDRATION_ENERGY_DRAIN`, `EVOL_DEHYDRATION_DAMAGE_RATE`, `EVOL_LETHAL_DRY_TIME`
- Plant/soil tuning: `EVOL_SOIL_WATER_REGEN`, `EVOL_SOIL_WATER_EVAPORATION`, `EVOL_PLANT_WATER_UPTAKE`

**Validation Contract**: Do not treat nonzero hydration or plant-water telemetry as success. A water-ecology change should be judged with matched seeds and downstream effects: drink events, dehydration pressure, plant drought stress, births/deaths, final population, plant biomass, and performance cost.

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
  - `seed`: Independent deterministic biome-noise seed. Bootstrap copies grid dimensions from terrain but does not overwrite this seed.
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

### EcoPatchGrid

`EcoPatchGrid` is derived spatial state, not a second vegetation model. `PatchResourceSystem` clears and rebuilds per-guild biomass and plant counts from live plant entities after growth. The previous tick's aggregate is the light/space constraint consumed by the next growth pass.

Patch history retains grazing, disturbance, danger, traffic, corpse cues, births, and deaths with cadence-correct exponential decay. These signals can influence succession classification and perception, but food-opportunity sensors use only derived plant biomass. `nutrient_fast`, `nutrient_slow`, `moisture`, and seed-bank columns remain zero-valued compatibility telemetry; soil, water, and real parent-funded seeds own those meanings.

Local capacity is enforced in two places: growth reaches zero at or above patch capacity, and seeding rejects a child when derived biomass plus pending funded child energy would exceed capacity. There is no biomass regrowth floor, patch colonization spawn, or seed-bank resource source.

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

**Thread Safety**: Not thread-safe; primary rebuild occurs during `DerivedStateRefreshSystem` in RefreshDerivedState phase (before ecology systems run).

**Rebuild**: Index is rebuilt by `DerivedStateRefreshSystem` in `RefreshDerivedState` phase each tick, **before** `VisionSystem` and `ResolveEcology` systems run. A secondary rebuild occurs in Accounting phase for population summaries and HUD stats.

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
    PlantSpeciesTraits traits{};
};
```

**PlantSpeciesTraits**:
```cpp
struct PlantSpeciesTraits {
    double energy_density{1.0};
    double digestibility{1.0};
    double hardness{0.0};
    double toxicity{0.0};
    double height{0.5};
    double water_affinity{0.0};
    double handling_time{1.0};
    double thorn_damage{0.0};
    double regrowth_efficiency{1.0};
};
```

The default registry contains eight deterministic resource niches: grass, reed, lily, fruiting shrub/tree, alpine moss, hard shrub, toxic fern, and thorn bush. Traits are stored on species definitions, not individual plant entities, so hot feeding paths avoid per-entity trait duplication.

**Storage**: Owned by `SimulationWorld` as `unique_ptr<PlantSpeciesRegistry>`, accessed via `context.world().plant_species_registry()`.

### EnvironmentStats

**Purpose**: Maintains aggregated telemetry (per-biome biomass, per-species counts, soil mean, land coverage) for HUDs and logging.

**Structure**:
```cpp
struct EnvironmentStats {
    std::array<double, 4> biome_biomass;
    std::array<std::uint32_t, 8> species_counts;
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

**Purpose**: Diffuses mineral nitrogen and applies declared external restoration of deficits below the configured biome baseline.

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
- Uses biome-specific target/rate multipliers with the deterministic climate multiplier when `BiomeMap` is present
- Falls back to the configured uniform baseline and rate when the biome map is absent
- Records the actual positive mineral-N addition as external nitrogen input for the accounting frame

**Performance**: O(WxH) for SoilGrid, O(WxHxD) for SoilVolume; sub-sampled to reduce frequency.

### PlantGrowthSystem

**Purpose**: Captures external light energy as plant chemical energy, subject to mineral, water, space, phenotype, and capacity limits.

**Public API**:
```cpp
explicit PlantGrowthSystem(double solar_capture_scale = 1.0) noexcept;
PlantGrowthSystem(double solar_capture_scale,
                  PlantWaterEcologyConfig water_config,
                  PrimaryProductionConfig primary_production) noexcept;
void tick(SimulationContext& context) override;
std::string_view name() const override;
void set_conversion(double scale) noexcept;
```

**Responsibilities**:
- Compute daylight from the configured solar day and minimum-light fraction
- Compute mineral limitation from local soil N and the half-saturation constant
- Apply species regrowth efficiency, water affinity, derived patch light/space, dormancy, and remaining-capacity bounds
- Resolve a leafless plant before primary production: transfer a full funded reserve into its shoot, or mark it terminal if the reserve is incomplete
- Credit realized net primary production to the edible shoot first, then refill the bounded reserve only after shoot capacity
- Debit `nitrogen_per_energy * realized_growth` from soil and credit the matching shoot or reserve nitrogen stock
- Debit configured soil water only for realized growth
- Record primary production and nutrient uptake in the accounting frame

**Component Requirements**: `TransformComponent`, `PlantComponent`

**Data Flow**:
- Reads: position, plant state/species traits, soil N/water, and derived patch light/space
- Writes: plant shoot/reserve energy and N, alive state, soil N/water, optional `PlantWaterComponent`, and accounting flows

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
- Transfer funded seed energy and proportional plant nitrogen from parent to child
- Reset parent's `seed_timer`
- Uses `PlantSpeciesRegistry` via `context.world()` for species-specific parameters

**Component Requirements**: `TransformComponent`, `PlantComponent`, `PlantSeedParams`

**Spawn Logic**:
- Random angle and distance within `seed_radius`
- Terrain slope check (reject if too steep)
- Soil availability check (reject if depleted)
- Biome mask and water zone check via `species_allows_location()`
- `establish_probability` chance to succeed
- Derived patch capacity check includes pending child seed energy in the current seeding pass
- Failed establishment creates no child and debits no parent stock

### PlantCleanupSystem

**Purpose**: Settles and removes plants that remain depleted beyond their cleanup delay.

**Public API**:
```cpp
PlantCleanupSystem() = default;
void tick(SimulationContext& context) override;
std::string_view name() const override;
```

**Responsibilities**:
- Track plants with `PlantComponent::alive == false`
- Accumulate `PlantComponent::time_since_depleted`
- After `cleanup_delay` seconds, return remaining plant N to local soil up to soil capacity and explicitly export any rejected N
- Record any residual plant energy as cleanup export, then queue exactly one entity destruction

**Component Requirements**: `PlantComponent`

### FeedingSystem

**Purpose**: Resolves bounded herbivore harvest into gut substrate/N and bounded predation harvest into predator reserve.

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
- If distance <= `reach + plant.radius`, compute trait-mediated access, defenses, gut admission, handling, and competition
- Debit plant energy and proportional plant N by the admitted raw bite; credit the matching plant-species gut lane rather than metabolic reserve
- For carnivores: use `CreatureSpatialIndex` to find prey within `engage_distance`
- Manage pursuit state via `PursuitComponent` (target selection, timeout, disengage)
- Apply predation damage via `CombatComponent::attack_power` scaled by `Tuning::predation_damage_scale`
- Track prey health via `HealthComponent` (prey killed when health <= 0)
- Signal threats to prey via `ThreatComponent` (attacker entity and threat direction)
- Clamp combined predation conversion efficiency to `[0, 1]`, so predator credit cannot exceed prey debit
- Apply attack cooldowns via `CombatComponent::attack_timer`
- Clear stale `ThreatComponent` markers from invalid attackers each tick
- Update `MemoryComponent::last_feed_bearing` and `ticks_since_feed` on successful feeds
- Update passive `EcologySignatureComponent` on successful herbivore feeds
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
- Herbivore ecology: `EcologicalTraitComponent`, `EcologySignatureComponent`

**Data Flow**:
- Reads: `PlantSpatialIndex`, `CreatureSpatialIndex`, `PlantSpeciesRegistry`, positions, plant energy, prey energy/health, feeding intent, diet type, `DecisionSnapshot`, `EcologicalTraitComponent`, `CombatComponent`, `PursuitComponent`
- Writes: herbivore gut energy/N, plant energy/N/alive state, bounded predator/prey reserve changes, health/combat/pursuit/threat state, feeding experience, ecological observations, patch impacts, and telemetry

**Trait-Mediated Herbivore Feeding**:
- Access is a sigmoid of reach, bite force, detox, water mobility, and gut compatibility.
- Raw harvest is bounded by plant energy, bite rate, access, competition, and remaining gut capacity. `energy_density` cannot multiply a plant debit into extra stored energy.
- Assimilation efficiency is applied once by `DigestionSystem`, not by feeding.
- Toxicity, thorns, and hardness are soft penalties; weak creatures can still attempt risky resources.
- Local competition is `sum(similarity * spatial_kernel)` over nearby creatures and scales net gain by `1 / (1 + alpha * pressure)`.

**FeedingStatistics Ecology Fields**:
- Tick-level totals: `ecology_access_sum_last_tick`, `ecology_competition_sum_last_tick`, `toxin_damage_last_tick`, `thorn_damage_last_tick`, `ecology_feeding_events_last_tick`.
- Per-resource arrays indexed by plant species id: consumed energy, access sum, toxin damage, competition pressure sum, and feeding event counts.

**Performance**: O(H x (P_avg + N_local) + C x N) where H = herbivores, P_avg = nearby plant candidates, N_local = nearby creature candidates for same-niche pressure, C = carnivores, and N = prey candidates. All queries use spatial indexes; the feeding loop performs no heap allocations.

### DigestionSystem

**Purpose**: Converts raw plant substrate in deterministic plant-species order into creature reserve.

For each gut lane, digestion is bounded by stored substrate, digestive power for the tick, remaining creature-reserve capacity, and a shared trait/species assimilation efficiency in `[0, 1]`. The raw substrate debit splits into reserve credit and immediate digestive dissipation. It can never increase total stored energy.

Nitrogen associated with the consumed fraction is removed from the gut. Accepted mineral N is returned to local soil; soil-capacity overflow is recorded as nitrogen export. Nitrogen is not credited to creature reserve and is not treated as energy.

## Components

### PlantComponent

**Structure**:
```cpp
struct PlantComponent {
    static constexpr std::uint32_t kNoPatch = UINT32_MAX;
    std::uint8_t species_id{0};
    std::uint32_t patch_id{kNoPatch};
    double energy{10.0};
    double max_energy{20.0};
        double nitrogen{0.20};
        double resprout_reserve_energy{0.0};
        double max_resprout_reserve_energy{0.0};
        double resprout_reserve_nitrogen{0.0};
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
- `energy` is the authoritative edible shoot chemical-energy stock; `nitrogen` is its associated mineral N in NU; `max_energy` is shoot capacity, not stored energy.
- The resprout reserve fields are bounded, non-edible EU/NU owned by the same plant. Bootstrap and funded seeds split existing establishment stock between shoot and reserve. A full reserve can transfer internally into a grazed-to-zero shoot once. Real NPP refills shoot before reserve.
- `energy` is the grazeable shoot above bite height. Grazing it to zero is not lethal: the crown and basal leaves below bite height (a grazing refuge) keep fixing energy, so herbivores harvest regrowth rather than destroying primary production. Without the refuge the default world overgrazed 92% of plants within 4 minutes and every seed went extinct ([results](../simulation/morphology_evolution_results.md)). Plants die from sustained water stress (`death_cause` 2).
- `alive` represents whether the established plant can grow or resprout. Feeding never clears it; terminal (water-stressed) plants await cleanup.
- `patch_id` is placement metadata. `EcoPatchGrid` still derives authority from transform plus live plant state rather than trusting a separate biomass balance.
- **Read by**: FeedingSystem, PlantGrowthSystem, PlantSeedingSystem, PlantCleanupSystem, patch aggregation, sensors, and telemetry
- **Written by**: growth/resprouting (shoot and reserve EU/NU), funded seeding (parent and child EU/NU), feeding (shoot EU/NU only), terminal mortality (`alive`), and cleanup (settlement and destruction)
- **Thread Safety**: Not thread-safe

### DigestionComponent

`DigestionComponent` stores raw plant chemical energy and associated nitrogen in fixed plant-species lanes. It also owns gut capacity and digestion rate. Feeding is the only ordinary writer of new gut substrate; `DigestionSystem` is the owner of assimilation/mineralization; centralized death settlement clears and settles remaining gut stocks exactly once.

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

### Plants, Light, And Soil

**Contract**: Plants capture external light energy only when local mineral N, water, space, phenotype, and capacity permit it.

**Data Flow**:
- `PlantGrowthSystem` reads local mineral N and, when enabled, local soil water.
- Realized NPP credits plant energy, debits soil N by the configured quota, and credits the same N to the plant.
- Soil restoration is a declared external N input. Digestion, plant cleanup, and biological death return N subject to soil capacity.

**Synchronization**: Soil updates occur before plant growth in system order.

### Feeding To Plants, Gut, And Metabolism

**Contract**: Herbivory transfers real plant energy/N into a bounded gut; digestion alone credits creature reserve. Predation uses a separately bounded prey-to-predator transfer.

**Data Flow**:
- FeedingSystem reads: `DecisionSnapshot::eat` (from `context.decisions()`) when `fresh_this_tick` is true; falls back to `FeedingIntent::request_eat`
- FeedingSystem reads: `DietComponent::type`, `PlantComponent::energy`, prey `MetabolismComponent::energy`, prey `HealthComponent::health`
- FeedingSystem reads: `CombatComponent::attack_power`, `conversion_efficiency` for predation damage scaling
- FeedingSystem reads: `PlantSpatialIndex` and `CreatureSpatialIndex` via `context.world()`
- FeedingSystem debits plant energy/N and credits the matching `DigestionComponent` species lane.
- DigestionSystem debits gut substrate, credits bounded reserve, dissipates the efficiency loss, and returns/exports gut N.
- Predation debits prey reserve and credits no more than that debit to the predator.
- FeedingSystem writes: prey `HealthComponent::health` (damage), `ThreatComponent` (threat signal)
- Guarantee: Energy never < 0; predator energy clamped to `max_energy`

**Energy Accounting**: Internal debits and credits are measured with conversion losses declared as dissipation. Energy is not required to remain stored because metabolism and imperfect assimilation are terminal sinks; unexplained ledger residual is required to remain within the accounting tolerance.

### SpatialIndexes to Plants/Creatures

**Contract**: Indexes rebuilt each tick from current entity state.

**Data Flow**:
- **Primary rebuild**: `DerivedStateRefreshSystem` (RefreshDerivedState phase) rebuilds `PlantSpatialIndex` and `CreatureSpatialIndex` each tick via `context.world()`. This occurs before `VisionSystem` and all `ResolveEcology` systems (feeding, reproduction), ensuring ecology-critical spatial queries see current entity positions.
- **Secondary rebuild**: `DerivedStateRefreshSystem` (Accounting phase, `SpatialAndPopulation` mode) updates indexes again for population summaries, HUD stats, and telemetry. This is not ecology-critical.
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
- **FeedingSystem::tick()**: O(H x (P_avg + N_local) + C x N) where local candidates come from spatial indexes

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
- **Integration tests**: nitrogen-limited light capture, plant-to-gut harvest, digestion and N return/export, funded seeding, patch aggregate truth, and bounded predation conversion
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

### Soil-water derived-field cache

`SoilWaterSystem` caches water availability as one double per surface soil column
(8 × width × depth bytes). Recharge, evaporation, cadence, float conversion, and
row-major update order remain unchanged. Dirty columns are consumed with a monotonic
cursor over the sorted drained list rather than a binary search per column.

The cache key includes the water-map pointer, `SimulationWorld::water_map_revision()`,
soil width/depth, and voxel size. Replace water maps through `set_water_map()`;
water-map fields are static between replacements. The revision catches removal and
replacement even when an allocator reuses an old address. Future mutable water-map
operations must participate in invalidation before this invariant can change.

### Creature spatial-query traversal

`CreatureSpatialIndex` retains its 4 m grid and existing entity ordering within
cells. Rebuild also maintains sorted occupied cell keys (Z then X). A query bounds
that list to its row band and scans it when there are fewer occupied keys than
cells in the query rectangle; otherwise it uses the original rectangle probes.
Both paths preserve row-major callback order and read the same live components
and exact 3D squared distances. No sensory radius, update cadence, readiness rule,
or neighbor cap changes. The extra key storage is 8 bytes per occupied cell plus
vector capacity, and sorting is O(C log C) per rebuild for C occupied cells.

The query work is O(log C + min(B, R) + candidates), where B is occupied cells in
the query's row band and R is cells in its bounding rectangle. This avoids a large
number of empty hash lookups for wide social queries in sparse worlds, while
retaining direct rectangle traversal for small queries in dense worlds.
