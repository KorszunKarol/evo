# Evolution Simulation - Architecture Overview

## System Architecture

The Evolution Simulation is a **headless simulation server** built on an **Entity Component System (ECS)** pattern with a 13-stage pipeline, a service facade (`SimulationWorld`), and deferred command semantics. Every tick is deterministic and reproducible.

### Core Design Principles

1. **Deterministic Simulation** — Fixed timestep ensures bit-exact reproducibility across runs.
2. **Staged Pipeline** — 13 `FramePhase` stages separate world update, ecology, physics, population control, and accounting into strict execution order.
3. **Deferred Mutation** — Systems queue entity changes into a `FrameCommandBuffer`; mutations are only applied at resolve/commit barriers, preventing iterator invalidation.
4. **Service Facade** — `SimulationWorld` owns all global services behind typed accessors; systems never reach into `registry.ctx<T>()`.
5. **Modular Builds** — Focused CMake targets allow linking only what a consumer needs.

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

### 3. sim/environment — Terrain, SoilGrid, SoilVolume, BiomeMap, WaterMap, PlantSpeciesRegistry, EnvironmentBootstrapSystem, SoilSystem, PlantGrowthSystem, PlantSeedingSystem, PlantCleanupSystem, FeedingSystem, PlantSpatialIndex, CreatureSpatialIndex

| File | Responsibility |
|------|---------------|
| `environment/terrain.*` | Deterministic Perlin noise heightfield |
| `environment/soil_grid.*` | 2D nutrient grid with diffusion and regeneration |
| `environment/soil_volume.*` | 3D volumetric nutrient sampling |
| `environment/biome_map.*` | Biome classification grid |
| `environment/water_map.*` | Water availability map |
| `environment/plant_species_registry.*` | Plant species definitions and parameters |
| `environment/environment_bootstrap.*` | One-time terrain/soil initialization system |
| `environment/soil_system.*` | Nutrient diffusion and regeneration per tick |
| `environment/plant_systems.*` | Plant growth, seeding, and cleanup systems |
| `environment/feeding_system.*` | Herbivore plant consumption and carnivore predation |
| `environment/plant_spatial_index.*` | Spatial hash for plant lookups |
| `environment/creature_spatial_index.*` | Spatial hash for creature lookups |

### 4. sim/ecology — BrainInferenceSystem, MotorSystem, MetabolismSystem, FitnessUpdateSystem, LifecycleUpdateSystem, ReproductionSystem, SpeciesIndexSystem

| File | Responsibility |
|------|---------------|
| `brain_inference_system.*` | Neural network inference for creature decisions |
| `motor_system.*` | Translates actuation/decisions into movement |
| `metabolism_system.*` | Energy expenditure, aging, starvation |
| `fitness_update_system.*` | Fitness score computation per creature |
| `lifecycle_update_system.*` | Creature aging and natural death |
| `reproduction_system.*` | Mate selection, genome crossover/mutation, offspring spawning |
| `species_index_system.*` | Genome clustering into species via compatibility distance |

### 5. sim/perception — VisionSystem, PerceptionCache, DecisionBuffer, DerivedStateRefreshSystem

| File | Responsibility |
|------|---------------|
| `vision_system.*` | Ray-cast vision per creature, populates `PerceptionCache` |
| `perception_cache.*` | Frame-scoped cache of vision results and spatial queries |
| `decision_buffer.*` | Frame-scoped buffer for brain output decisions |
| `derived_state_refresh_system.*` | Recomputes derived components (heading, spatial indices, population snapshots) |

### 6. sim/population — PopulationSystem, PopulationMonitor, AdaptiveControlSystem

| File | Responsibility |
|------|---------------|
| `population_system.*` | Runs in two modes: SnapshotOnly (RefreshPopulationState) and ControlOnly (ResolvePopulationControl) |
| `population_monitor.*` | Tracks population counts, species distribution |
| `adaptive_control_system.*` | Adjusts simulation parameters to maintain target population ranges |

### 7. sim/telemetry — TelemetrySystem, SQLite observability store

| File | Responsibility |
|------|---------------|
| `telemetry_system.*` | Writes per-run SQLite metrics, events, snapshots, timings, and anomalies |
| `scripts/telemetry/*` | Inspects SQLite runs and produces reports/quality gates |

### 8. sim/genetics — GenomeStorage, PhenotypeBuilder, BrainMlp, BrainNeat, GenomeOps

| File | Responsibility |
|------|---------------|
| `genome_storage.*` | Genome data container |
| `phenotype_builder.*` | Maps genome to creature phenotype (brain, body parameters) |
| `brain_mlp.*` | Multi-layer perceptron brain implementation |
| `brain_neat.*` | NEAT neuro-evolution brain implementation |
| `genome_ops.*` | Crossover, mutation, compatibility distance |

### 9. sim/scenario — SimulationScenario, setup_scenario(), seed_initial_population(), preset functions

| File | Responsibility |
|------|---------------|
| `simulation_scenario.*` | High-level experiment configuration |
| `setup_scenario()` | Registers all systems into the 13-stage pipeline and bootstraps services |
| `seed_initial_population()` | Spawns initial creatures from randomly generated genomes |
| preset functions | Named parameter presets for experiments |

## Build-Time Modular Targets

| Target | Contents |
|--------|----------|
| `sim_runtime` | Scheduler + SimulationApp lifecycle |
| `sim_environment` | Terrain, soil, plant, feeding environment systems |
| `sim_physics` | Physics system and backend pipeline |
| `sim_ecology` | Brain, motor, metabolism, fitness, reproduction, species, scenario |
| `sim_telemetry` | Runtime stats + telemetry outputs |
| `sim_core` | Compatibility aggregation target linking all modules above |

## Tick Execution Flow

`SimulationApp::tick()` constructs a `SimulationContext` spanning all 13 phases and iterates each one. The `FrameCommandBuffer` is flushed at resolve and commit barriers.

```
FramePhase::Bootstrap (0)
  (no systems registered — reserved for one-time setup)

FramePhase::WorldUpdate (1)
  SoilSystem
  PlantGrowthSystem

FramePhase::ResolveWorld (2)        ← command buffer apply()
  PlantSeedingSystem
  PlantCleanupSystem

FramePhase::CommitWorld (3)         ← command buffer apply()

FramePhase::RefreshDerivedState (4)
  DerivedStateRefreshSystem
  VisionSystem

FramePhase::Decide (5)
  LifecycleUpdateSystem
  BrainInferenceSystem

FramePhase::ResolveEcology (6)      ← command buffer apply()
  MotorSystem
  FeedingSystem
  MetabolismSystem
  ReproductionSystem

FramePhase::CommitEcology (7)       ← command buffer apply()

FramePhase::Physics (8)
  PhysicsSystem

FramePhase::RefreshPopulationState (9)
  PopulationSystem (SnapshotOnly)

FramePhase::ResolvePopulationControl (10)  ← command buffer apply()
  PopulationSystem (ControlOnly)

FramePhase::CommitPopulationControl (11)   ← command buffer apply()

FramePhase::Accounting (12)
  DerivedStateRefreshSystem (SpatialAndPopulation)
  SpeciesIndexSystem
  FitnessUpdateSystem
  StatsSystem
  AdaptiveControlSystem
  TelemetrySystem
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

Apply order within `apply()`: mutations → destroys → plant spawns → creature spawns.

The buffer supports **immediate mode** (tests) where commands execute synchronously, and **deferred mode** (production) where commands accumulate until the next resolve/commit barrier.

Resolve/commit barriers occur at phases `ResolveWorld`, `CommitWorld`, `ResolveEcology`, `CommitEcology`, `ResolvePopulationControl`, and `CommitPopulationControl`.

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
