# Evolution Product Runtime - Architecture Overview

## System Architecture

Evolution is an **interactive evolution sandbox product** with a deterministic C++ simulation core. The product runtime is shaped around:

- a Godot 4.x frontend as the product shell,
- the existing C++ deterministic simulation core,
- an explicit bridge API,
- immutable snapshot data for rendering and inspection,
- deterministic command submission for product tools,
- optional headless mode for validation, telemetry, batch runs, and regression checks.

The simulation core is still built on an **Entity Component System (ECS)** pattern with a 13-stage pipeline, a service facade (`SimulationWorld`), and deferred command semantics. Every scientific simulation tick remains deterministic and reproducible by default. Headless execution is a validation/runtime mode, not the product identity.

### Core Design Principles

1. **Deterministic Simulation** — Fixed timestep ensures bit-exact reproducibility across runs.
2. **Staged Pipeline** — 13 `FramePhase` stages separate world update, ecology, physics, population control, and accounting into strict execution order.
3. **Deferred Mutation** — Systems queue entity changes into a `FrameCommandBuffer`; mutations are applied when entering explicit commit phases and once after accounting, preventing iterator invalidation.
4. **Service Facade** — `SimulationWorld` owns all global services behind typed accessors; systems never reach into `registry.ctx<T>()`.
5. **Modular Builds** — Focused CMake targets allow linking only what a consumer needs.
6. **Product Boundary** — Engine frontends use `sim_api` snapshots, commands, and inspection APIs instead of direct registry access.

## Product Runtime Boundary

```
Godot frontend / product shell
  camera, UI, input, terrain/water visuals, creature visuals, god tools
        |
        v
game/native/evolution_sim / GDExtension layer
  translates Godot arrays/resources/commands to native C++ API
        |
        v
sim_api
  EvolutionSim, WorldSnapshot, SimCommand, EntityInspection
        |
        v
sim core
  SimulationApp, Scheduler, SimulationWorld, EnTT registry, systems
```

Rules:

- Godot must not directly mutate the EnTT registry.
- Rendering consumes immutable `WorldSnapshot` data or stable inspection APIs.
- Product interactions are submitted as `SimCommand` values and applied at deterministic tick boundaries.
- Stable product IDs (`EntityStableIdComponent`) are the public identity for creatures, plants, and future lineage/genome/species UI.
- The old OpenGL client is removed. Product rendering lives in Godot; headless validation remains separate.

## High-Level Architecture

```
┌──────────────────────────────────────────────────────────────────────┐
│                         SimulationApp  : IWorldTime                  │
│                                                                      │
│  ┌────────────┐   ┌────────────┐   ┌──────────────────────────────┐ │
│  │  Registry  │   │ Scheduler  │   │      SimulationWorld         │ │
│  │ (EnTT v3)  │   │ (13-stage) │   │                              │ │
│  │            │   │            │   │  Terrain          SoilGrid   │ │
│  │ entities   │   │ staged_    │   │  SoilVolume       BiomeMap   │ │
│  │ components │   │ systems_   │   │  WaterMap         PlantSpReg │ │
│  │            │   │ [13]       │   │  PlantSpatialIdx  CreaSpIdx  │ │
│  │            │   │            │   │  FeedStats   EnvStats        │ │
│  │            │   │            │   │  PopMonitor  PopEventCount   │ │
│  │            │   │            │   │  AdaptiveControlState        │ │
│  │            │   │            │   │  EvolTuning                  │ │
│  └────────────┘   └────────────┘   └──────────────────────────────┘ │
│          ▲               ▲                                           │
│          │               │                                           │
│          └───────┬───────┘                                           │
│                  │  tick() constructs SimulationContext              │
│                  ▼                                                   │
│  ┌──────────────────────────────────────────────────────────────────┐│
│  │                    SimulationContext                             ││
│  │  registry_  fixed_dt_  simulation_time_  tick_count_  phase_    ││
│  │  commands_  (FrameCommandBuffer)  world_  perception_  decisions_││
│  └──────────────────────────────────────────────────────────────────┘│
└──────────────────────────────────────────────────────────────────────┘

Pipeline (13 FramePhase stages):
  Bootstrap → WorldUpdate → ResolveWorld → CommitWorld →
  RefreshDerivedState → Decide → ResolveEcology → CommitEcology →
  Physics → RefreshPopulationState → ResolvePopulationControl →
  CommitPopulationControl → Accounting
```

## Module Structure

### 1. sim/core — SimulationApp, Scheduler, SimulationContext, FrameCommandBuffer

| File | Responsibility |
|------|---------------|
| `simulation_app.h/.cpp` | Application facade, owns Registry + Scheduler + SimulationWorld, drives tick loop |
| `scheduler.h/.cpp` | 13-stage system registry, `tick_systems()` dispatch |
| `simulation_context.h` | Tick-scoped accessor exposing registry, dt, time, phase, world, perception, decisions, command buffer |
| `frame_command_buffer.h/.cpp` | Deferred entity mutation queue (spawn, destroy, mutate) with immediate/deferred modes |

### 2. sim/physics — PhysicsSystem, IPhysicsBackend, SimplePhysicsBackend, collision pipeline

| File | Responsibility |
|------|---------------|
| `physics_system.h/.cpp` | System facade, delegates to an `IPhysicsBackend` |
| `physics/backend.h` | Abstract physics backend interface |
| `physics/simple_backend.*` | Deterministic CPU backend |
| `physics/broad_phase.*` | Broad-phase collision detection |
| `physics/narrow_phase.*` | Narrow-phase collision detection |
| `physics/solver.*` | Sequential impulse constraint solver |

### 3. sim/environment — Terrain, SoilGrid, SoilVolume, BiomeMap, WaterMap, PlantSpeciesRegistry, FeedingStatistics, EnvironmentStats, PlantSpatialIndex, CreatureSpatialIndex, EcologicalMemoryField

| File | Responsibility |
|------|---------------|
| `environment/environment.h/.cpp` | Terrain, SoilGrid, BiomeMap, WaterMap, PlantSpatialIndex, CreatureSpatialIndex, PlantSpeciesRegistry, FeedingStatistics, EnvironmentStats (all declared in one header) |
| `environment/environment_bootstrap.h/.cpp` | One-time terrain/soil/biome/water initialization and initial plant seeding |
| `environment/soil_system.h/.cpp` | Nutrient diffusion and regeneration per tick |
| `environment/soil_volume.h/.cpp` | 3D volumetric nutrient sampling (SoA storage) |
| `environment/plant_systems.h/.cpp` | PlantGrowthSystem, PlantSeedingSystem, PlantCleanupSystem |
| `environment/feeding_system.h/.cpp` | Herbivore trait-mediated feeding and carnivore predation |
| `environment/ecology.h` | Trait-mediated feeding compatibility, competition multipliers |
| `environment/ecological_memory.h/.cpp` | World-scale ecological trace field (traffic, grazing, danger, corpse nutrients) |
| `environment/creature_spatial_index.h/.cpp` | Spatial hash for creature radius queries |
| `environment/service_adapters.h` | Adapters: SoilGridField, SoilVolumeField, PlantSpatialQueryAdapter |

### 4. sim/ecology (CMake target `sim_ecology`) — BrainInferenceSystem, MotorSystem, MetabolismSystem, FitnessUpdateSystem, LifecycleUpdateSystem, ReproductionSystem, SpeciesIndexSystem, EvolutionPressureSystem, DerivedStateRefreshSystem, PopulationMonitor

Sources live in `sim/src/` (flat, no ecology subdirectory). Linked as CMake target `sim_ecology`.

| File | Responsibility |
|------|---------------|
| `brain_inference_system.h/.cpp` | Neural network inference for creature decisions |
| `motor_system.h/.cpp` | Translates actuation/decisions into movement |
| `metabolism_system.h/.cpp` | Energy expenditure, aging, starvation |
| `creature_death_settlement.h/.cpp` | Single deferred settlement path for biological deaths and non-recycling culls |
| `fitness_update_system.h/.cpp` | Fitness score computation per creature |
| `lifecycle_update_system.h/.cpp` | Creature aging and natural death |
| `reproduction_system.h/.cpp` | Mate selection, genome crossover/mutation, offspring spawning |
| `species_index_system.h/.cpp` | Genome clustering into species via compatibility distance |
| `evolution_pressure_system.h/.cpp` | Ecological selection pressure (shadow/active modes) |
| `derived_state_refresh_system.h/.cpp` | Recomputes derived components (heading, spatial indices, population snapshots) |
| `population_monitor.h/.cpp` | Population counting, rescue spawning, culling |

### 5. sim/perception — VisionSystem

| File | Responsibility |
|------|---------------|
| `perception/vision_system.h/.cpp` | Ray-cast vision per creature, populates `PerceptionCache` |
| `frame_ai_state.h` | Frame-scoped PerceptionCache, DecisionBuffer, RuntimeAiState |

### 6. sim/population — PopulationMonitor, AdaptiveControlSystem

PopulationMonitor is in `sim/src/population_monitor.cpp`. AdaptiveControlSystem is in `sim/src/adaptive_control_system.cpp`.

| File | Responsibility |
|------|---------------|
| `population_monitor.h/.cpp` | Tracks population counts, rescue spawning, culling |
| `adaptive_control_system.h/.cpp` | Adjusts simulation parameters to maintain target population ranges |

### 7. sim/telemetry — TelemetrySystem, StatsSystem, SQLite observability store

| File | Responsibility |
|------|---------------|
| `telemetry_system.h` | TelemetrySystem header |
| `telemetry/telemetry_system.cpp` | Writes per-run SQLite metrics, events, snapshots, timings, and anomalies |
| `stats_system.h/.cpp` | Periodic population/energy stats logging |
| `analysis/telemetry/evolution_telemetry/` | Python package: inspects SQLite runs and produces reports/quality gates |

### 8. sim/genetics — GenomeStorage, PhenotypeBuilder, BrainMlp, BrainNeat, GenomeOps, DerivedTraits, TraitExtraction, RNG

| File | Responsibility |
|------|---------------|
| `genome_storage.h/.cpp` | Genome data container (FlatBuffers, FNV-1a hashing) |
| `genome_ops.h/.cpp` | Crossover, mutation, compatibility distance |
| `phenotype_builder.h/.cpp` | Maps genome to creature phenotype (22+ ECS components) |
| `derived_traits.h/.cpp` | Compute phenotype traits from genomes |
| `trait_extraction.h/.cpp` | Trait vector extraction for preference/mating |
| `brain_mlp.h/.cpp` | Multi-layer perceptron brain implementation |
| `brain_neat.h/.cpp` | NEAT neuro-evolution brain implementation (recurrent) |
| `genome_types.h` | Core type aliases (GenomeId, DerivedTraits, PhenotypeBuildResult) |
| `rng.h/.cpp` | PCG32 deterministic RNG with jump-ahead and derive_seed |

### 9. sim/scenario — SimulationScenario, setup_scenario(), seed_initial_population(), preset functions

| File | Responsibility |
|------|---------------|
| `scenario.h` | `SimulationScenario` struct, public API declarations |
| `scenario.cpp` | `setup_scenario()`, `seed_initial_population()`, preset functions |

## Build-Time Modular Targets

| Target | Contents |
|--------|----------|
| `sim_runtime` | Scheduler + SimulationApp lifecycle |
| `sim_environment` | Terrain, soil, plant, feeding environment systems |
| `sim_physics` | Physics system and backend pipeline |
| `sim_ecology` | Brain, motor, metabolism, fitness, reproduction, species, scenario |
| `sim_telemetry` | Runtime stats + telemetry outputs |
| `sim_api` | Product-facing embeddable facade, snapshots, commands, inspection, stable IDs |
| `sim_core` | Compatibility aggregation target linking all modules above |

## Tick Execution Flow

`SimulationApp::tick()` constructs a `SimulationContext` spanning all 13 phases and iterates each one. The `FrameCommandBuffer` is applied when the scheduler enters each explicit `Commit*` phase and once more after all phases complete. Commands queued in a `Resolve*` phase therefore remain pending for later systems in that same phase and become visible after its commit barrier.

```
FramePhase::Bootstrap (0)
  (no systems registered — reserved for one-time setup)

FramePhase::WorldUpdate (1)
  SoilSystem
  PlantGrowthSystem

FramePhase::ResolveWorld (2)
  PlantSeedingSystem
  PlantCleanupSystem

[apply command buffer] ← flushes WorldUpdate + ResolveWorld commands
FramePhase::CommitWorld (3)

FramePhase::RefreshDerivedState (4)
  DerivedStateRefreshSystem
  VisionSystem

FramePhase::Decide (5)
  LifecycleUpdateSystem
  BrainInferenceSystem

FramePhase::ResolveEcology (6)
  MotorSystem
  FeedingSystem
  MetabolismSystem
  ReproductionSystem

[apply command buffer] ← flushes Decide + ResolveEcology commands
FramePhase::CommitEcology (7)

FramePhase::Physics (8)
  PhysicsSystem

FramePhase::RefreshPopulationState (9)
  PopulationSystem (SnapshotOnly)

FramePhase::ResolvePopulationControl (10)
  PopulationSystem (ControlOnly)

[apply command buffer] ← flushes population snapshot + control commands
FramePhase::CommitPopulationControl (11)

FramePhase::Accounting (12)
  DerivedStateRefreshSystem (SpatialAndPopulation)
  SpeciesIndexSystem
  FitnessUpdateSystem
  StatsSystem
  AdaptiveControlSystem
  TelemetrySystem

[apply command buffer] ← final flush for any remaining commands
```

## Service Access Pattern

All global services are owned by `SimulationWorld` as `unique_ptr` members. Systems access them through the world facade:

```cpp
context.world().terrain()
context.world().soil_grid()
context.world().soil_volume()
context.world().biome_map()
context.world().water_map()
context.world().plant_species_registry()
context.world().evolution_tuning()
context.world().plant_spatial_index()
context.world().creature_spatial_index()
context.world().feeding_statistics()
context.world().environment_stats()
context.world().population_monitor()
context.world().population_event_counters()
context.world().adaptive_control_state()
```

Non-owned pointers held by `SimulationWorld`:
- `TelemetrySystem* telemetry_system_`
- `const SpeciesIndexSystem* species_index_system_`

Systems do **not** use `registry.ctx<T>()` for service access.

## Deferred Commands

`FrameCommandBuffer` queues entity mutations during system execution and applies them at well-defined barriers:

| Method | Description |
|--------|-------------|
| `queue_registry_mutation()` | Queue arbitrary component mutation on an entity |
| `queue_destroy()` | Queue entity destruction |
| `queue_plant_spawn()` | Queue new plant entity creation |
| `queue_creature_spawn()` | Queue new creature entity creation |

Apply order within `apply()` is **category order** (not global FIFO): mutations (enqueue order) → destroys (sorted by entity ID) → plant spawns (enqueue order) → creature spawns (enqueue order).

Entity creation through `SimulationWorld` or the spawn queues assigns a monotonic `EntityStableIdComponent` before materialization. Product snapshots, commands, telemetry, and deterministic tie-breaking therefore share one simulation-owned identity authority.

The buffer supports **immediate mode** (tests) where commands execute synchronously, and **deferred mode** (production) where commands accumulate until the next barrier apply.

Barrier applies occur when entering each explicit commit phase and once after all phases:

| Entering Phase | Flushes Commands Queued Since |
|---|---|
| CommitWorld | Previous final flush through ResolveWorld |
| CommitEcology | CommitWorld systems through ResolveEcology |
| CommitPopulationControl | CommitEcology systems through ResolvePopulationControl |
| Final (after Accounting) | CommitPopulationControl systems through Accounting |

Systems in the same resolve phase see a stable registry. A plant spawn queued during `ResolveWorld`, for example, becomes visible when `CommitWorld` begins.

## Thread Safety Model

**Current state**: Single-threaded execution. All systems run sequentially within a single tick.

| Component | Thread Safety |
|-----------|--------------|
| `SimulationApp` | Not thread-safe |
| `Scheduler` | Not thread-safe (configure before first tick) |
| `SimulationContext` | Not thread-safe (one per tick) |
| `FrameCommandBuffer` | Not thread-safe (single-producer per tick) |
| Components | Not thread-safe (ECS-level synchronization needed for future parallelism) |
| `SimulationWorld` services | Not thread-safe |

## Performance Characteristics

### Time Complexity

| Operation | Complexity |
|-----------|-----------|
| `SimulationApp::tick()` | O(S + E×C) where S = systems, E = entities, C = avg components |
| `Scheduler::tick_systems()` | O(S) dispatch |
| `PhysicsSystem::tick()` | O(N + P) where N = bodies, P = contact pairs |
| `VisionSystem::tick()` | O(C × R) where C = creatures with vision, R = rays per creature |

### Space Complexity

| Storage | Complexity |
|---------|-----------|
| Registry | O(E × C) |
| Scheduler | O(S) — 13 buckets of system pointers |
| FrameCommandBuffer | O(Q) where Q = queued commands per tick |
| SimulationWorld services | O(W) — terrain grid, soil grids, spatial indices |

### Cache Performance

EnTT uses **Structure of Arrays (SoA)** layout. Components are stored contiguously in memory. Systems iterate via `registry.view<T...>()` which benefits from cache locality.

## Extension Points

### Adding a New System

1. Implement `ISystem` interface (`tick(SimulationContext&)`).
2. Register with `scheduler.add_system(FramePhase::YourStage, std::make_unique<YourSystem>())`.
3. Read/write components via `context.registry()`.
4. Access services via `context.world().your_service()`.
5. Queue entity changes via `context.commands().queue_*()`.

### Adding a New Component

1. Define component struct in the appropriate module header.
2. Systems query via `registry.view<YourComponent>()`.
3. Entities attach via `registry.emplace<YourComponent>(entity, ...)`.
4. Queue mutations via `context.commands().queue_registry_mutation()`.

### Adding a New Service

1. Define service class.
2. Add `std::unique_ptr<YourService>` to `SimulationWorld` with accessor method.
3. Initialize in `SimulationWorld` construction or `EnvironmentBootstrapSystem`.
4. Systems access via `context.world().your_service()`.

### Adding a New Pipeline Stage

1. Add entry to `FramePhase` enum in `simulation_context.h` (before `Count`).
2. Update `Scheduler::staged_systems_` array size (matches `FramePhase::Count`).
3. Add resolve/commit barrier handling in `SimulationApp::tick()` if needed.

## Dependencies

| Library | Version | Purpose |
|---------|---------|---------|
| EnTT | v3.12.2 | ECS framework (header-only) |
| spdlog | v1.13.0 | Structured logging |
| FlatBuffers | v24.3.25 | Genome serialization |
| SQLite | system package | Telemetry persistence |

### Build Requirements

- CMake 3.20+
- g++ 11.4.0+ (C++20)

## Key Components Reference

### Creature Components

| Component | Fields |
|-----------|--------|
| `TransformComponent` | Position, rotation |
| `KinematicsComponent` | Velocity, forces |
| `HeadingComponent` | Forward direction vector |
| `MetabolismComponent` | Energy, `max_age`, `age` |
| `HealthComponent` | Hit points, damage state |
| `CombatComponent` | `attack_power`, `attack_reach`, `conversion_efficiency`, cooldown |
| `VisionComponent` | Vision parameters (range, FOV, ray count) |
| `VisionResult` | Per-frame vision output |
| `ContactSenseComponent` | Proximity sensing |
| `PursuitComponent` | Active pursuit target |
| `ThreatComponent` | Perceived threat data |
| `MemoryComponent` | Short-term memory buffer |
| `LifecycleComponent` | Lifecycle stage, maturity |
| `BrainComponent` | Neural controller metadata |
| `ActuationComponent` | Brain output (movement, attack, eat) |
| `ReproductionComponent` | Cooldown, `density_sensitivity`, `ideal_local_density`, `density_query_radius`, `critical_density_pressure` |
| `DietComponent` | Herbivore/carnivore routing |
| `ForageRadiusConfig` | Per-species forage radius override |
| `GenomeHandleComponent` | Genome data reference |
| `NameComponent` | Debug label |

### Plant Components

| Component | Fields |
|-----------|--------|
| `PlantComponent` | Energy, `species_id`, `time_since_depleted` |
| `PlantSeedParams` | Reproduction parameters |

## File Organization

```
sim/
├── include/evolution/
│   ├── sim/
│   │   ├── components.h
│   │   ├── math_types.h
│   │   ├── scheduler.h
│   │   ├── simulation_app.h
│   │   ├── simulation_context.h
│   │   ├── simulation_world.h
│   │   ├── frame_command_buffer.h
│   │   ├── frame_ai_state.h
│   │   ├── runtime_contracts.h
│   │   ├── brain_inference_system.h
│   │   ├── motor_system.h
│   │   ├── metabolism_system.h
│   │   ├── fitness_update_system.h
│   │   ├── lifecycle_update_system.h
│   │   ├── reproduction_system.h
│   │   ├── species_index_system.h
│   │   ├── evolution_pressure_system.h
│   │   ├── evolution_tuning.h
│   │   ├── derived_state_refresh_system.h
│   │   ├── population_monitor.h
│   │   ├── adaptive_control_system.h
│   │   ├── lineage_registry.h
│   │   ├── temporal_bucketer.h
│   │   ├── scenario.h
│   │   ├── stats_system.h
│   │   ├── telemetry_system.h
│   │   ├── physics_system.h
│   │   ├── environment/
│   │   │   ├── environment.h
│   │   │   ├── environment_bootstrap.h
│   │   │   ├── soil_system.h
│   │   │   ├── soil_volume.h
│   │   │   ├── plant_systems.h
│   │   │   ├── feeding_system.h
│   │   │   ├── ecology.h
│   │   │   ├── ecological_memory.h
│   │   │   ├── creature_spatial_index.h
│   │   │   └── service_adapters.h
│   │   ├── physics/
│   │   │   ├── backend.h
│   │   │   ├── simple_backend.h
│   │   │   ├── broad_phase.h
│   │   │   ├── narrow_phase.h
│   │   │   ├── solver.h
│   │   │   └── physics_types.h
│   │   └── perception/
│   │       └── vision_system.h
│   ├── genetics/
│   │   ├── genome_storage.h
│   │   ├── genome_ops.h
│   │   ├── genome_types.h
│   │   ├── phenotype_builder.h
│   │   ├── derived_traits.h
│   │   ├── trait_extraction.h
│   │   ├── brain_mlp.h
│   │   ├── brain_neat.h
│   │   └── rng.h
│   └── sim_api/
│       ├── evolution_sim.h
│       ├── sim_command.h
│       ├── sim_config.h
│       ├── sim_inspection.h
│       ├── sim_result.h
│       └── sim_snapshot.h
├── src/
│   ├── main.cpp
│   ├── simulation_app.cpp
│   ├── scheduler.cpp
│   ├── simulation_world.cpp
│   ├── brain_inference_system.cpp
│   ├── motor_system.cpp
│   ├── metabolism_system.cpp
│   ├── fitness_update_system.cpp
│   ├── lifecycle_update_system.cpp
│   ├── reproduction_system.cpp
│   ├── species_index_system.cpp
│   ├── evolution_pressure_system.cpp
│   ├── derived_state_refresh_system.cpp
│   ├── population_monitor.cpp
│   ├── adaptive_control_system.cpp
│   ├── lineage_registry.cpp
│   ├── scenario.cpp
│   ├── stats_system.cpp
│   ├── job_system.cpp
│   ├── physics_system.cpp
│   ├── environment/
│   │   ├── environment.cpp
│   │   ├── environment_bootstrap.cpp
│   │   ├── soil_system.cpp
│   │   ├── soil_volume.cpp
│   │   ├── plant_systems.cpp
│   │   ├── feeding_system.cpp
│   │   ├── creature_spatial_index.cpp
│   │   └── ecological_memory.cpp
│   ├── physics/
│   │   ├── simple_backend.cpp
│   │   ├── broad_phase.cpp
│   │   ├── narrow_phase.cpp
│   │   └── solver.cpp
│   ├── perception/
│   │   └── vision_system.cpp
│   ├── telemetry/
│   │   └── telemetry_system.cpp
│   ├── genetics/
│   │   ├── genome_storage.cpp
│   │   ├── genome_ops.cpp
│   │   ├── phenotype_builder.cpp
│   │   ├── derived_traits.cpp
│   │   ├── trait_extraction.cpp
│   │   ├── brain_mlp.cpp
│   │   ├── brain_neat.cpp
│   │   └── rng.cpp
│   └── sim_api/
│       └── evolution_sim.cpp
└── (no CMakeLists.txt — build is from repo root CMakeLists.txt)
```
sim/
├── include/evolution/sim/
│   ├── components.h
│   ├── math_types.h
│   ├── scheduler.h
│   ├── simulation_app.h
│   ├── simulation_context.h
│   ├── simulation_world.h
│   ├── frame_command_buffer.h
│   ├── physics/
│   │   ├── backend.h
│   │   ├── simple_backend.h
│   │   ├── broad_phase.h
│   │   ├── narrow_phase.h
│   │   ├── solver.h
│   │   └── physics_types.h
│   ├── physics_system.h
│   └── environment/
│       ├── terrain.h
│       ├── soil_grid.h
│       ├── soil_volume.h
│       ├── biome_map.h
│       ├── water_map.h
│       └── plant_species_registry.h
├── src/
│   ├── simulation_app.cpp
│   ├── scheduler.cpp
│   ├── frame_command_buffer.cpp
│   ├── physics/
│   │   ├── simple_backend.cpp
│   │   ├── broad_phase.cpp
│   │   ├── narrow_phase.cpp
│   │   └── solver.cpp
│   ├── physics_system.cpp
│   ├── environment/
│   │   ├── terrain.cpp
│   │   ├── soil_grid.cpp
│   │   ├── soil_volume.cpp
│   │   ├── soil_system.cpp
│   │   ├── plant_systems.cpp
│   │   ├── feeding_system.cpp
│   │   └── environment_bootstrap.cpp
│   ├── ecology/
│   │   ├── brain_inference_system.cpp
│   │   ├── motor_system.cpp
│   │   ├── metabolism_system.cpp
│   │   ├── fitness_update_system.cpp
│   │   ├── lifecycle_update_system.cpp
│   │   ├── reproduction_system.cpp
│   │   └── species_index_system.cpp
│   ├── perception/
│   │   ├── vision_system.cpp
│   │   └── derived_state_refresh_system.cpp
│   ├── population/
│   │   ├── population_system.cpp
│   │   └── adaptive_control_system.cpp
│   ├── telemetry/
│   │   └── telemetry_system.cpp
│   ├── genetics/
│   │   ├── genome_storage.cpp
│   │   ├── phenotype_builder.cpp
│   │   ├── brain_mlp.cpp
│   │   ├── brain_neat.cpp
│   │   └── genome_ops.cpp
│   └── scenario/
│       └── simulation_scenario.cpp
└── CMakeLists.txt
```

## Related Documentation

- [Module Documentation](./modules/) — Detailed module specs
- [API Reference](./api/) — Complete API documentation
- [Data Contracts](./data-contracts/) — Inter-module data flow
