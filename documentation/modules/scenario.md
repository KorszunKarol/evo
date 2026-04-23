# Module: Scenario

## Overview

The scenario module provides the primary entry point for configuring and initializing evolution simulations. It bundles all simulation parameters into a single `SimulationScenario` struct and orchestrates complete system initialization via staged registration (`Scheduler::SystemStage` / `FramePhase`). This module sets up terrain, soil, plants, physics, biological systems, population control, adaptive control, and optional analytics in a deterministic, reproducible manner.

## Files

- `sim/include/evolution/sim/scenario.h` — `SimulationScenario` struct, public API declarations
- `sim/src/scenario.cpp` — `setup_scenario()`, `seed_initial_population()`, preset functions

## SimulationScenario Struct

POD-like configuration struct. Default initialization provides sensible defaults for all fields. Immutable after construction (typical usage).

### Fields

| Field | Type | Default | Description |
|---|---|---|---|
| `environment` | `EnvironmentConfig` | `{}` | Terrain, soil, biome, water, and plant configuration |
| `reproduction` | `genetics::ReproConfig` | `{}` | Crossover rates, mutation rates, gene weights, mate selection |
| `initial_population` | `std::size_t` | `24` | Number of randomly generated creatures at simulation start |
| `genome_seed` | `std::uint64_t` | `2025` | Seed for initial random genome generation |
| `reproduction_seed` | `std::uint64_t` | `0xBEEFu` | Global seed for reproduction system RNG |
| `enable_species_index` | `bool` | `true` | Enable species clustering system |
| `enable_population_system` | `bool` | `true` | Enable population management system |
| `population` | `PopulationConfig` | `{}` | Population system configuration |
| `telemetry` | `TelemetryConfig` | `{}` | SQLite telemetry profile, output path, run id, sampling, snapshot, and flush configuration |
| `species_index_interval_s` | `double` | `5.0` | Seconds between species index recomputation |
| `stats_interval_s` | `double` | `2.0` | Seconds between stats system logs |
| `enable_feeding_debug` | `bool` | `false` | Enable feeding system debug logging |
| `feeding_debug_interval_s` | `double` | `5.0` | Seconds between feeding debug reports |
| `enable_species_info_logs` | `bool` | `false` | Enable species info log output |
| `adaptive_control` | `AdaptiveControlConfig` | `{}` | Adaptive control system configuration |
| `predation_damage_scale` | `double` | `1.0` | Multiplier for predation damage |
| `predation_conversion_efficiency_scale` | `double` | `1.0` | Multiplier for energy gained from predation |
| `pursuit_timeout_scale` | `double` | `1.0` | Multiplier for pursuit timeout duration |
| `attack_cooldown_scale` | `double` | `1.0` | Multiplier for attack cooldown duration |
| `basal_rate_scale` | `double` | `8.0` | Multiplier for basal metabolic energy cost |
| `plant_growth_scale` | `double` | `0.18` | Multiplier for plant growth rate |
| `max_age_seconds` | `double` | `160.0` | Maximum creature lifespan in seconds |
| `starting_energy_fraction` | `double` | `0.40` | Fraction of max energy given at spawn |
| `heritable_diet` | `bool` | `true` | Whether diet preference is genetically inherited |
| `forage_radius` | `double` | `128.0` | Radius for foraging behavior |
| `motor_blend` | `double` | `0.0` | Blend factor for motor output (0.0 = default, 1.0 = full blend) |
| `brain_foraging` | `bool` | `true` | Whether brain inference drives foraging decisions |
| `asexual_fallback` | `bool` | `true` | Allow asexual reproduction when no mates available |

## Public API

### setup_scenario()

```cpp
void setup_scenario(SimulationApp& app,
                    genetics::GenomeStorage& storage,
                    const SimulationScenario& scenario);
```

Initializes the simulation app according to the supplied scenario. Called once at program startup.

**Workflow**:
1. Initialize environment (`initialize_environment`)
2. Seed initial plants (`seed_initial_plants`)
3. Seed initial population (`seed_initial_population`)
4. Register all systems in staged order (see System Registration below)
5. Post-registration world setup:
   - `app.world().ensure_population_state(population)`
   - `app.world().ensure_adaptive_control_state(adaptive_control)`
   - `app.world().set_telemetry_system(telemetry_ptr)`
   - `app.world().set_species_index_system(species_index_ptr)`
   - `app.world().set_forage_radius(forage_radius)`

### seed_initial_population() — Two overloads

```cpp
void seed_initial_population(entt::registry& registry,
                             genetics::GenomeStorage& storage,
                             const SimulationScenario& scenario);

void seed_initial_population(entt::registry& registry,
                             SimulationWorld& world,
                             genetics::GenomeStorage& storage,
                             const SimulationScenario& scenario);
```

Spawns `scenario.initial_population` creatures with random genomes. The second overload passes `SimulationWorld&` to `PhenotypeBuilder::build()` and spawns creatures near existing plants via `random_position_near_plants()` rather than random terrain positions. Logs diagnostics: avg/max nearest plant distance.

### Preset Functions

```cpp
SimulationScenario make_default_scenario();
SimulationScenario make_benchmark_scenario();
SimulationScenario make_profile_scenario();
```

| Preset | Terrain | Plants | Creatures | Telemetry | Species | Adaptive | Notable Tuning |
|---|---|---|---|---|---|---|---|
| **default** | 512×512 | 800 | 24 | on | on | on | `brain_foraging=true`, `motor_blend=0.0` |
| **benchmark** | 144×144 | 300 | 150 | off | off | off | Caller must set `motor_blend`/`brain_foraging` |
| **profile** | 144×144 | 250 | 120 | off | off | off | `basal=2.0`, `start=0.70`, `plant_growth=0.12`, `max_age=80s`, `motor_blend=1.0`, `brain_foraging=false` |

## System Registration

Systems are registered using `Scheduler::SystemStage` (=`FramePhase`) for staged, deterministic execution order:

| FramePhase | System | Constructor Args | Notes |
|---|---|---|---|
| **WorldUpdate** | `SoilSystem` | `tick_interval=0.1s` | Soil moisture and nutrient simulation |
| **WorldUpdate** | `PlantGrowthSystem` | `plant_growth_scale` | Plant energy accumulation and growth |
| **ResolveWorld** | `PlantSeedingSystem` | tuning params | New plant spawning |
| **ResolveWorld** | `PlantCleanupSystem` | — | Remove depleted/dead plants |
| **RefreshDerivedState** | `DerivedStateRefreshSystem` | — | Derived component refresh |
| **RefreshDerivedState** | `VisionSystem` | — | Visual perception updates |
| **Decide** | `LifecycleUpdateSystem` | `storage` | Lifecycle state transitions |
| **Decide** | `BrainInferenceSystem` | `storage, brain_foraging` | Neural network evaluation |
| **ResolveEcology** | `MotorSystem` | `35.0, 90.0, motor_blend` | Actuation to force conversion |
| **ResolveEcology** | `FeedingSystem` | tuning params | Herbivore/carnivore energy intake |
| **ResolveEcology** | `MetabolismSystem` | — | Basal energy consumption, death |
| **ResolveEcology** | `ReproductionSystem` | `storage, reproduction, reproduction_seed` | Mating, crossover, mutation, spawning |
| **Physics** | `PhysicsSystem` | `SimplePhysicsBackend` | Physics integration |
| **RefreshPopulationState** | `PopulationSystem` | `storage, population, genome_seed, SnapshotOnly` | Only if `enable_population_system` |
| **ResolvePopulationControl** | `PopulationSystem` | `storage, population, genome_seed, ControlOnly` | Only if `enable_population_system` |
| **Accounting** | `DerivedStateRefreshSystem` | `SpatialAndPopulation, population` | Population-aware derived state |
| **Accounting** | `SpeciesIndexSystem` | — | Only if `enable_species_index` |
| **Accounting** | `FitnessUpdateSystem` | — | Age and energy integral tracking |
| **Accounting** | `StatsSystem` | `stats_interval_s` | Periodic statistics logging |
| **Accounting** | `AdaptiveControlSystem` | `adaptive_control` | Adaptive parameter tuning |
| **Accounting** | `TelemetrySystem` | `telemetry` | Only if `telemetry.enabled` |

## Data Contracts

### Scenario → EnvironmentBootstrap

- `setup_scenario()` calls `initialize_environment(registry, scenario.environment)` and `seed_initial_plants(registry, scenario.environment)`
- Provides: `TerrainConfig`, `SoilConfig`, `BiomeConfig`, `WaterConfig`, `PlantBootstrapConfig`

### Scenario → GenomeStorage

- `seed_initial_population()` inserts `initial_population` genomes via `storage.create_random()`
- Reproduction system reads parent genomes and inserts offspring genomes
- Guarantees: all genomes have unique IDs, storage outlives all systems

### Scenario → ReproductionSystem

- `setup_scenario()` passes `scenario.reproduction` (ReproConfig) and `scenario.reproduction_seed` to ReproductionSystem
- Same seeds → identical mating/mutation patterns across runs

### Scenario → PopulationSystem

- Controlled by `enable_population_system` and `population` (PopulationConfig)
- Registered twice in separate stages: `SnapshotOnly` for state refresh, `ControlOnly` for population control actions

### Scenario → AdaptiveControlSystem

- Controlled by `adaptive_control` (AdaptiveControlConfig)
- Post-registration: `app.world().ensure_adaptive_control_state(adaptive_control)`

### Scenario → TelemetrySystem

- Controlled by `telemetry.enabled` and `telemetry.profile`
- Provides: SQLite output directory, run ID, capture modes, snapshot cadence, trace sample rates, and flush limits
- Post-registration: `app.world().set_telemetry_system(telemetry_ptr)`

### Scenario → SpeciesIndexSystem

- Controlled by `enable_species_index` and `species_index_interval_s`
- Post-registration: `app.world().set_species_index_system(species_index_ptr)`

### Scenario → Physics

- `PhysicsSystem` constructed with `SimplePhysicsBackend`
- Physics matches terrain geometry; deterministic

## Related Documentation

- [Core Simulation Module](./core_simulation.md) — SimulationApp, Scheduler, System infrastructure
- [Environment Module](./environment.md) — Terrain, soil, plant systems
- [Genome Module](./genome.md) — Genome storage and operations
- [Phenotype Module](./phenotype.md) — Entity building from genomes
- [Reproduction Module](./reproduction.md) — Mating, crossover, mutation system
- [Species Index Module](./species_index.md) — Species clustering system
- [Telemetry Module](./telemetry.md) — Event analytics pipeline
- [Data Contracts](../data-contracts/inter_module_contracts.md) — Inter-module communication
