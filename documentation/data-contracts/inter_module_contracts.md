# Data Contracts: Inter-Module Communication

## Overview

This document defines the data contracts between modules — what data flows between systems, what formats are used, and what guarantees are provided. The simulation uses a 13-stage `FramePhase` pipeline with a `SimulationWorld` facade for service access, `FrameCommandBuffer` for deferred mutations, and frame-scoped `PerceptionCache`/`DecisionBuffer` for AI state.

## Contract Types

### 1. Component Access Contracts

Define how systems read and write component data.

### 2. System Execution Contracts

Define the order and dependencies of system execution across the 13-stage pipeline.

### 3. SimulationWorld Service Contracts

Define how systems access world services via the `SimulationWorld` facade.

### 4. Context Propagation Contracts

Define how tick-scoped data flows through the system.

---

## Pipeline Architecture

### FramePhase Enum

The simulation tick is divided into 13 ordered phases. Systems are registered into a specific phase bucket and execute sequentially within that bucket. Barrier phases apply deferred commands before their systems run.

```
FramePhase::Bootstrap                (0)  — One-time environment setup
FramePhase::WorldUpdate              (1)  — Soil, plant growth
FramePhase::ResolveWorld             (2)  — Plant seeding, cleanup [APPLY COMMANDS before phase]
FramePhase::CommitWorld              (3)  — Apply pending world commands [APPLY COMMANDS before phase]
FramePhase::RefreshDerivedState      (4)  — Spatial indexes, vision
FramePhase::Decide                   (5)  — Brain inference, lifecycle
FramePhase::ResolveEcology           (6)  — Motor, feeding, metabolism, reproduction [APPLY COMMANDS before phase]
FramePhase::CommitEcology            (7)  — Apply ecology commands [APPLY COMMANDS before phase]
FramePhase::Physics                  (8)  — Physics integration
FramePhase::RefreshPopulationState   (9)  — Population snapshot
FramePhase::ResolvePopulationControl (10) — Population control actions [APPLY COMMANDS before phase]
FramePhase::CommitPopulationControl  (11) — Apply population commands [APPLY COMMANDS before phase]
FramePhase::Accounting               (12) — Fitness, stats, telemetry, species index
```

Barrier phases (`CommitWorld`, `CommitEcology`, `CommitPopulationControl`, and final apply) call `context.commands().apply(registry)` before executing their systems. A final `apply()` runs after all phases complete.

---

## SimulationWorld Facade

### Service Access Pattern

All world services are accessed through `context.world()` instead of `registry.ctx<T>()`:

| Service | Access Pattern |
|---|---|
| Terrain | `context.world().terrain()` |
| SoilGrid | `context.world().soil_grid()` |
| SoilVolume | `context.world().soil_volume()` |
| BiomeMap | `context.world().biome_map()` |
| WaterMap | `context.world().water_map()` |
| PlantSpatialIndex | `context.world().plant_spatial_index()` |
| CreatureSpatialIndex | `context.world().creature_spatial_index()` |
| PlantSpeciesRegistry | `context.world().plant_species_registry()` |
| EvolutionTuning | `context.world().evolution_tuning()` |
| TelemetrySystem | `context.world().telemetry_system()` |
| SpeciesIndexSystem | `context.world().species_index_system()` |
| FeedingStatistics | `context.world().feeding_statistics()` |
| EnvironmentStats | `context.world().environment_stats()` |
| PopulationMonitor | `context.world().population_monitor()` |
| PopulationEventCounters | `context.world().population_event_counters()` |
| AdaptiveControlState | `context.world().adaptive_control_state()` |
| Forage radius | `context.world().forage_radius()` |

### Ownership Model

`SimulationWorld` owns `std::unique_ptr` storage for terrain, soil grid, soil volume, biome map, water map, plant species registry, evolution tuning, spatial indexes, feeding statistics, environment stats, population monitor, population event counters, and adaptive control state. Non-owning pointers are stored for `TelemetrySystem` and `SpeciesIndexSystem` (owned by the scheduler).

### Construction

`SimulationContext` creates an inline `SimulationWorld` bound to the registry. The `SimulationApp` constructs an external `SimulationWorld`, binds it to the registry, and passes it through the context constructor. Systems always use `context.world()` — never `registry.ctx<T>()`.

---

## Deferred Command Buffer

### FrameCommandBuffer

Systems queue structural mutations through `context.commands()` instead of modifying the registry directly during execution.

**Queue Methods**:
- `queue_registry_mutation(RegistryMutation)` — arbitrary registry mutation lambda
- `queue_destroy(entity, callback)` — destroy entity with optional pre-destroy callback
- `queue_plant_spawn(materialize)` — create and configure a plant entity
- `queue_creature_spawn(materialize)` — create and configure a creature entity

**Immediate Mode**: When a `FrameCommandBuffer` is constructed with an `immediate_registry` pointer, commands execute immediately on the calling thread. This is used for unit tests and standalone `SimulationContext` instances, **not** for `SimulationApp::tick()` contexts (which always use deferred mode).

**Deferred Mode**: When `immediate_registry` is `nullptr`, commands are queued and applied at barrier phases.

### Application Order

When `apply(registry)` is called, commands are processed in strict order:

1. **Registry mutations** — all queued `RegistryMutation` lambdas
2. **Destroys** — sorted by entity ID (stable), with optional pre-destroy callback
3. **Plant spawns** — each materializer creates and configures a plant entity
4. **Creature spawns** — each materializer creates and configures a creature entity

### Barrier Phases

`commands().apply(registry)` runs **before** each resolve/commit barrier phase so queued mutations are visible to systems in that phase. A final apply runs after all phases complete.

```
for each FramePhase:
    if is_resolve_or_commit_stage(phase):
        context.commands().apply(registry)
    execute systems in phase
final: context.commands().apply(registry)
```

| Before Phase | Flushes Commands Queued During |
|---|---|
| ResolveWorld (2) | WorldUpdate |
| CommitWorld (3) | ResolveWorld |
| ResolveEcology (6) | Decide |
| CommitEcology (7) | ResolveEcology |
| ResolvePopulationControl (10) | RefreshPopulationState |
| CommitPopulationControl (11) | ResolvePopulationControl |
| Final (after Accounting) | Accounting |

**Example**: A plant spawn queued during `WorldUpdate` is applied before `ResolveWorld` begins, so `PlantSeedingSystem` and `PlantCleanupSystem` can see the new entity.

---

## PerceptionCache and DecisionBuffer

### Frame-Scoped AI State

`SimulationContext` carries two frame-scoped caches populated and consumed within a single tick:

**PerceptionCache** (`context.perception()`):
- Maps entity → `PerceptionSnapshot`
- Populated by `VisionSystem` and `DerivedStateRefreshSystem` (RefreshDerivedState phase)
- Consumed by `BrainInferenceSystem`, `FeedingSystem`, `MotorSystem`

**DecisionBuffer** (`context.decisions()`):
- Maps entity → `DecisionSnapshot`
- Populated by `BrainInferenceSystem` (Decide phase)
- Consumed by `MotorSystem`, `FeedingSystem`
- `mark_all_stale()` called at tick start; `fresh_this_tick` set on new decisions

### PerceptionSnapshot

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
    double pursuit_distance_norm;
    double pursuit_bearing;
    double nearest_plant_bearing_rel;
    double nearest_plant_dist_norm;
    double plant_ray_fraction;
    double nearest_prey_bearing_rel;
    double nearest_prey_dist_norm;
    double prey_ray_fraction;
};
```

### DecisionSnapshot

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

### Cache Lifecycle

1. `context.prepare_caches()` — resizes internal vectors to registry capacity
2. `context.decisions().mark_all_stale()` — marks all decisions stale
3. Systems populate perception during RefreshDerivedState
4. Brain reads perception, writes decisions during Decide
5. Motor/feeding systems read decisions during ResolveEcology
6. Caches persist for the tick duration, cleared on next `prepare_caches()`

---

## Component Access Contracts

### TransformComponent Access

**Read Contract**:
- **Readers**: Physics systems, rendering systems, spatial queries, movement systems
- **Read Fields**: `position` (Vec3)
- **Read Frequency**: Every tick (physics), on-demand (queries)
- **Thread Safety**: Not thread-safe (single-threaded execution)

**Write Contract**:
- **Writers**: Physics systems (integration), spawn systems (initialization), movement systems (direct)
- **Write Fields**: `position` (Vec3)
- **Write Frequency**: Every tick (physics), once (spawn)
- **Thread Safety**: Not thread-safe
- **Validation**: None (caller responsible for valid values)

**Data Format**:
```cpp
struct TransformComponent {
    Vec3 position;
};
```

**Guarantees**:
- Position is always valid (finite values)
- Position represents entity center point
- Position updates atomically (no partial updates)

---

### KinematicsComponent Access

**Read Contract**:
- **Readers**: Physics systems, collision systems, movement systems
- **Read Fields**: `linear_velocity`, `accumulated_force`, `inverse_mass`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**:
  - Physics systems: `linear_velocity` (integration), `accumulated_force` (reset)
  - Force systems: `accumulated_force` (accumulation)
  - Spawn systems: All fields (initialization)
- **Write Frequency**: Every tick
- **Thread Safety**: Not thread-safe
- **Validation**: `inverse_mass >= 0.0` (caller responsibility)

**Data Format**:
```cpp
struct KinematicsComponent {
    Vec3 linear_velocity;
    Vec3 accumulated_force;
    double inverse_mass;
};
```

**Force Accumulation Contract**:
1. **Accumulation Phase**: Systems add forces to `accumulated_force`
   - Pattern: `kinematics.accumulated_force += force_vector`
   - Order: Systems run in registration order
   - No guarantees: Order-dependent (forces applied sequentially)

2. **Integration Phase**: Physics system reads `accumulated_force`
   - Pattern: `acceleration = (gravity + accumulated_force) * inverse_mass`
   - Timing: After all force-accumulating systems run
   - Assumption: All forces accumulated before physics tick

3. **Reset Phase**: Physics system resets `accumulated_force`
   - Pattern: `accumulated_force = {0, 0, 0}`
   - Timing: After integration completes
   - Guarantee: Always reset to zero after use

**Guarantees**:
- `accumulated_force` reset to zero each tick (after physics)
- `inverse_mass == 0.0` implies static body (no integration)
- Velocity updates atomically (no partial updates)

---

### MetabolismComponent Access

**Read Contract**:
- **Readers**: Metabolism systems, action systems, death systems, lifecycle systems
- **Read Fields**: `energy`, `max_energy`, `basal_rate`, `max_age`, `age`
- **Read Frequency**: Every tick (metabolism), on-demand (actions)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**:
  - Metabolism systems: `energy` (consumption), `age` (aging)
  - Feeding systems: `energy` (addition)
  - Lifecycle systems: `max_energy` (stage scaling)
  - Spawn systems: All fields (initialization)
- **Write Frequency**: Every tick (metabolism), on-demand (feeding)
- **Thread Safety**: Not thread-safe
- **Validation**: `energy` should be in `[0, max_energy]` (caller responsibility)

**Data Format**:
```cpp
struct MetabolismComponent {
    double energy;
    double max_energy;
    double basal_rate;
    double max_age;
    double age;
};
```

**Energy Consumption Contract**:
1. **Basal Consumption**: Metabolism system consumes `basal_rate * dt` each tick
   - Pattern: `energy -= basal_rate * dt`
   - Clamping: `energy = std::max(0.0, energy)` after consumption
   - Frequency: Every tick

2. **Action Consumption**: Action systems consume energy before actions
   - Pattern: `if (energy >= cost) { energy -= cost; perform_action(); }`
   - Validation: Caller checks sufficient energy
   - Failure: Action skipped if insufficient energy

3. **Energy Addition**: Feeding systems add energy
   - Pattern: `energy = std::min(max_energy, energy + amount)`
   - Clamping: Never exceeds `max_energy`
   - Frequency: On-demand (when feeding occurs)

**Guarantees**:
- `energy` never negative (clamped to 0.0)
- `energy` never exceeds `max_energy` (clamped)
- `basal_rate` applied consistently each tick
- `age` incremented by `dt` each tick
- `max_age == 0.0` means no age-based death

---

### DietComponent Access

**Read Contract**:
- **Readers**: FeedingSystem
- **Read Fields**: `type`
- **Read Frequency**: Every tick (feeding)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: Spawn systems (initialization)
- **Write Fields**: `type`
- **Write Frequency**: Once per entity lifetime
- **Thread Safety**: Not thread-safe
- **Validation**: Must be `DietType::Herbivore` or `DietType::Carnivore`

**Data Format**:
```cpp
struct DietComponent {
    DietType type;
};
```

**Guarantees**:
- `type` remains stable after initialization

---

### CombatComponent Access

**Read Contract**:
- **Readers**: FeedingSystem
- **Read Fields**: `attack_cooldown`, `attack_timer`, `target`, `damage_dealt`, `attack_power`, `attack_reach`, `conversion_efficiency`
- **Read Frequency**: Every tick (feeding)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: FeedingSystem
- **Write Fields**: `attack_timer`, `target`, `damage_dealt`
- **Write Frequency**: On successful predation or cooldown updates
- **Thread Safety**: Not thread-safe
- **Validation**: `attack_timer` must remain in `[0, attack_cooldown]`

**Data Format**:
```cpp
struct CombatComponent {
    double attack_cooldown;
    double attack_timer;
    entt::entity target;
    double damage_dealt;
    double attack_power;
    double attack_reach;
    double conversion_efficiency;
};
```

**Guarantees**:
- Cooldown timer never negative after update
- `attack_power` determines damage-per-second dealt to prey `HealthComponent`
- `attack_reach` is maximum distance for attack connection (meters)
- `conversion_efficiency` is fraction of prey energy converted on kill (0.0–1.0)

---

### HealthComponent Access

**Read Contract**:
- **Readers**: FeedingSystem (predation damage), death systems
- **Read Fields**: `health`, `max_health`, `regen_rate`
- **Read Frequency**: Every tick (combat)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: FeedingSystem (damage application), spawn systems (initialization)
- **Write Fields**: `health`
- **Write Frequency**: On combat events
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct HealthComponent {
    double health;
    double max_health;
    double regen_rate;
};
```

**Guarantees**:
- `health` clamped to `[0, max_health]`
- Entity dies when `health <= 0`
- `regen_rate` applied each tick if > 0

---

### HeadingComponent Access

**Read Contract**:
- **Readers**: VisionSystem (ray direction), BrainInferenceSystem (bearing), FeedingSystem (pursuit bearing)
- **Read Fields**: `forward`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: MotorSystem (heading update), spawn systems (initialization)
- **Write Fields**: `forward`
- **Write Frequency**: Every tick (motor)
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct HeadingComponent {
    Vec3 forward;
};
```

**Guarantees**:
- `forward` is a normalized planar direction in XZ space
- Updated by motor system based on impulse direction

---

### VisionComponent Access

**Read Contract**:
- **Readers**: VisionSystem
- **Read Fields**: `fov_degrees`, `num_rays`, `max_range`, `eye_height_offset`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: Spawn systems (initialization), phenotype builder
- **Write Fields**: All fields
- **Write Frequency**: Once per entity lifetime
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct VisionComponent {
    double fov_degrees;
    std::uint32_t num_rays;
    double max_range;
    double eye_height_offset;
};
```

**VisionResult** (per-tick output):
```cpp
struct VisionResult {
    std::array<VisionRaySample, 64> rays;
    std::array<double, 64 * 3> buffer;
    std::uint32_t active_rays;
};
```

**VisionRaySample**:
```cpp
struct VisionRaySample {
    double distance_normalized;
    VisionHitType hit_type;
    double hit_energy_fraction;
};
```

**VisionHitType**: `Nothing`, `Plant`, `Herbivore`, `Carnivore`, `Terrain`

**Guarantees**:
- Vision config is immutable after spawn
- VisionResult written each tick by VisionSystem
- Ray data flows into `PerceptionSnapshot` for brain consumption

---

### ContactSenseComponent Access

**Read Contract**:
- **Readers**: DerivedStateRefreshSystem, BrainInferenceSystem
- **Read Fields**: `contact_count`, `contact_normal_sum`, `contact_force_magnitude`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: Physics system (contact aggregation), spawn systems (initialization)
- **Write Fields**: All fields
- **Write Frequency**: Every tick (physics)
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct ContactSenseComponent {
    std::uint32_t contact_count;
    Vec3 contact_normal_sum;
    double contact_force_magnitude;
};
```

**Guarantees**:
- Reset each tick before physics contact aggregation
- Flows into `PerceptionSnapshot::contact_count_norm`, `contact_normal_sum`, `contact_force_norm`

---

### PursuitComponent Access

**Read Contract**:
- **Readers**: FeedingSystem (predation targeting), DerivedStateRefreshSystem
- **Read Fields**: `target_entity`, `pursuit_time`, `max_pursuit_time`, `engage_distance`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: FeedingSystem (pursuit state), spawn systems (initialization)
- **Write Fields**: `target_entity`, `pursuit_time`
- **Write Frequency**: Every tick (active pursuit)
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct PursuitComponent {
    entt::entity target_entity;
    double pursuit_time;
    double max_pursuit_time;
    double engage_distance;
};
```

**Guarantees**:
- `target_entity == entt::null` means no active pursuit
- `pursuit_time` resets when target changes or pursuit times out
- Pursuit timeout scaled by `scenario.pursuit_timeout_scale`

---

### ThreatComponent Access

**Read Contract**:
- **Readers**: DerivedStateRefreshSystem, BrainInferenceSystem
- **Read Fields**: `attacker_entity`, `threat_direction`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: FeedingSystem (threat application), spawn systems (initialization)
- **Write Fields**: `attacker_entity`, `threat_direction`
- **Write Frequency**: On predation events
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct ThreatComponent {
    entt::entity attacker_entity;
    Vec3 threat_direction;
};
```

**Guarantees**:
- Applied to prey when a predator targets them
- `threat_direction` points from prey toward predator
- Flows into `PerceptionSnapshot::threat_present`, `threat_direction`

---

### MemoryComponent Access

**Read Contract**:
- **Readers**: BrainInferenceSystem (extra neural inputs)
- **Read Fields**: `last_feed_bearing`, `ticks_since_feed`, `last_threat_bearing`
- **Read Frequency**: Every tick (brain inference)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: FeedingSystem (successful feeds), BrainInferenceSystem (threat perception)
- **Write Fields**: `last_feed_bearing`, `ticks_since_feed`, `last_threat_bearing`
- **Write Frequency**: On feeding/threat events
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct MemoryComponent {
    double last_feed_bearing;
    std::uint32_t ticks_since_feed;
    double last_threat_bearing;
};
```

**Guarantees**:
- Bearings are heading-relative, normalized to `[-1, 1]`
- `ticks_since_feed` increments each tick, resets on successful feed
- Used as supplementary neural inputs for foraging and threat avoidance

---

### LifecycleComponent Access

**Read Contract**:
- **Readers**: LifecycleUpdateSystem, BrainInferenceSystem, FeedingSystem, ReproductionSystem
- **Read Fields**: `age`, `base_max_energy`, `energy_scale`, `size_scale`, `max_stage_age`, `stage_index`, `reproduction_allowed`, `gate_multipliers`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: LifecycleUpdateSystem (stage transitions), spawn systems (initialization)
- **Write Fields**: `age`, `energy_scale`, `size_scale`, `stage_index`, `reproduction_allowed`, `gate_multipliers`
- **Write Frequency**: Every tick (lifecycle update)
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct LifecycleComponent {
    double age;
    double base_max_energy;
    double energy_scale;
    double size_scale;
    double max_stage_age;
    std::uint32_t stage_index;
    bool reproduction_allowed;
    std::vector<double> gate_multipliers;
};
```

**Guarantees**:
- `stage_index` derived from genome life stage table
- `energy_scale` applied to `MetabolismComponent::max_energy` each tick
- `reproduction_allowed` gates reproduction based on current life stage
- `gate_multipliers` sized by module count; applied post-gating network

---

### ActuationComponent Access

**Read Contract**:
- **Readers**: FeedingSystem, MotorSystem
- **Read Fields**: `attack`, `eat`, `impulse_x`, `impulse_z`, `jump`, `update_skip`
- **Read Frequency**: Every tick
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**: BrainInferenceSystem (inference output)
- **Write Fields**: All fields
- **Write Frequency**: Every inference update
- **Thread Safety**: Not thread-safe

**Data Format**:
```cpp
struct ActuationComponent {
    double impulse_x;
    double impulse_z;
    bool jump;
    bool eat;
    bool attack;
    int update_skip;
};
```

**Guarantees**:
- Reset every tick by motor system after applying impulses
- Fields are unnormalized; downstream systems clamp as needed
- `update_skip` allows brain-controlled throttle for inference frames

---

### GenomeHandleComponent Access

**Read Contract**:
- **Readers**: Genome systems, reproduction systems, evolution systems
- **Read Fields**: `id` (std::uint64_t)
- **Read Frequency**: On-demand (genome lookup, reproduction)
- **Thread Safety**: Not thread-safe

**Write Contract**:
- **Writers**:
  - Spawn systems: `id` (initialization)
  - Reproduction systems: `id` (inheritance/modification)
- **Write Frequency**: Once per entity lifetime (typically)
- **Thread Safety**: Not thread-safe
- **Validation**: `id == 0` means invalid/uninitialized

**Data Format**:
```cpp
struct GenomeHandleComponent {
    std::uint64_t id;
};
```

**Guarantees**:
- `id` is immutable after entity creation (unless reproduction)
- `id == 0` indicates no genome assigned
- Valid `id` values reference existing genome storage entries

---

## System Execution Contracts

### System Registration Contract

**Registration Phase**:
- **Timing**: Before first `tick()` call
- **Method**: `Scheduler::add_system(FramePhase stage, std::unique_ptr<ISystem>)`
- **Default Stage**: `add_system(system)` registers to `FramePhase::ResolveEcology`
- **Order**: Systems execute in registration order within each stage bucket
- **Ownership**: Scheduler owns system instances
- **Thread Safety**: Single-threaded (setup phase)

**Guarantees**:
- Systems registered before first tick remain registered
- System order preserved within each FramePhase bucket
- Systems destroyed when scheduler destroyed

---

### System Execution Contract

**Execution Phase**:
- **Timing**: During `SimulationApp::tick()`
- **Method**: `Scheduler::tick_systems(context)`
- **Order**: Sequential across FramePhase stages, sequential within each stage
- **Context**: Same `SimulationContext` passed to all systems
- **Thread Safety**: Single-threaded (execution phase)

**Execution Flow**:
```
1. SimulationApp::tick() called
2. FrameCommandBuffer frame_commands created
3. SimulationContext created (registry, fixed_dt, sim_time, tick_count, phase, commands, world)
4. context.prepare_caches()
5. context.decisions().mark_all_stale()
6. For each FramePhase [0..12]:
   a. context.set_phase(phase)
   b. If phase is a resolve/commit barrier (ResolveWorld, CommitWorld, ResolveEcology, CommitEcology, ResolvePopulationControl, CommitPopulationControl):
      context.commands().apply(registry)
   c. For each system in phase bucket:
      system->tick(context)
7. context.commands().apply(registry)
8. tick_count++, sim_time += fixed_dt
```

**Guarantees**:
- All systems execute exactly once per tick
- Systems execute in deterministic order (phase bucket, then registration order)
- Same context passed to all systems
- Exceptions propagate to caller (no exception handling)
- Deferred commands applied at barrier phases and at tick end

---

### System-to-Phase Assignment

| FramePhase | Systems |
|---|---|
| **Bootstrap** | `EnvironmentBootstrapSystem` (first tick only) |
| **WorldUpdate** | `SoilSystem`, `PlantGrowthSystem` |
| **ResolveWorld** | `PlantSeedingSystem`, `PlantCleanupSystem` |
| **CommitWorld** | *(barrier — applies commands before phase)* |
| **RefreshDerivedState** | `DerivedStateRefreshSystem`, `VisionSystem` |
| **Decide** | `LifecycleUpdateSystem`, `BrainInferenceSystem` |
| **ResolveEcology** | `MotorSystem`, `FeedingSystem`, `MetabolismSystem`, `ReproductionSystem` |
| **CommitEcology** | *(barrier — applies commands before phase)* |
| **Physics** | `PhysicsSystem` |
| **RefreshPopulationState** | `PopulationSystem` (SnapshotOnly mode) |
| **ResolvePopulationControl** | `PopulationSystem` (ControlOnly mode) |
| **CommitPopulationControl** | *(barrier — applies commands before phase)* |
| **Accounting** | `DerivedStateRefreshSystem` (SpatialAndPopulation), `SpeciesIndexSystem`, `FitnessUpdateSystem`, `StatsSystem`, `AdaptiveControlSystem`, `TelemetrySystem` |

**Conditional Systems**:
- `PopulationSystem` — registered when `scenario.enable_population_system == true`
- `SpeciesIndexSystem` — registered when `scenario.enable_species_index == true`
- `TelemetrySystem` — registered when `scenario.telemetry.enabled == true`

**Dependencies**:
- **Implicit dependencies**: Systems may depend on other systems' outputs
- **PlantSeedingSystem**: Must run after `SoilSystem` (soil state)
- **VisionSystem**: Must run after `DerivedStateRefreshSystem` (spatial indexes)
- **BrainInferenceSystem**: Must run after `VisionSystem` (perception data)
- **MotorSystem**: Must run after `BrainInferenceSystem` (actuation output)
- **FeedingSystem**: Must run after `MotorSystem` (position updates) and `BrainInferenceSystem` (eat/attack intent)
- **PhysicsSystem**: Must run after all force-accumulating systems
- **ReproductionSystem**: Must run after `MetabolismSystem` (energy thresholds)

---

### Context Propagation Contract

**Context Creation**:
- **Creator**: `SimulationApp::tick()`
- **Lifetime**: Single tick duration
- **Contents**: Registry reference, fixed_dt, simulation_time, tick_count, FramePhase, FrameCommandBuffer, SimulationWorld, PerceptionCache, DecisionBuffer
- **Thread Safety**: Not thread-safe

**Context Distribution**:
- **Path**: `SimulationApp` → `Scheduler` → `ISystem::tick()`
- **Sharing**: Same context instance passed to all systems
- **Modifications**: Systems queue mutations via `context.commands()` or read services via `context.world()`

**Guarantees**:
- Context valid for entire tick duration
- Registry reference remains valid throughout tick
- Timing data (dt, time) immutable during tick
- PerceptionCache and DecisionBuffer scoped to single tick

---

## Registry Access Contracts

### Component Query Contract

**View Creation**:
- **Method**: `registry.view<ComponentTypes...>()`
- **Returns**: View object for iteration
- **Complexity**: O(1) to create, O(N) to iterate
- **Thread Safety**: Not thread-safe

**Iteration Contract**:
- **Method**: `view.each(lambda)`
- **Lambda Signature**: `[](ComponentType&...) { ... }`
- **Order**: Entity iteration order (implementation-defined)
- **Modifications**: Components can be modified during iteration

**Guarantees**:
- View includes all entities with specified components
- Iteration order deterministic (but implementation-defined)
- Component modifications visible immediately

---

### Component Access Contract

**Get Component**:
- **Method**: `registry.get<Component>(entity)`
- **Returns**: `Component&` reference
- **Precondition**: Entity must have component attached
- **Exceptions**: Throws if component not attached
- **Thread Safety**: Not thread-safe

**Emplace Component**:
- **Method**: `registry.emplace<Component>(entity, args...)`
- **Returns**: `Component&` reference
- **Side Effects**: Attaches component to entity
- **Exceptions**: May throw `std::bad_alloc`
- **Thread Safety**: Not thread-safe

**Guarantees**:
- Component references valid until entity destroyed or component removed
- Component storage uses Structure of Arrays (SoA) layout
- Component access is O(1) amortized

---

## Data Flow Diagrams

### Tick Execution Flow

```
SimulationApp::tick()
    │
    ├─> Create FrameCommandBuffer
    ├─> Create SimulationContext
    │   ├─> registry reference
    │   ├─> fixed_dt, sim_time, tick_count
    │   ├─> FramePhase pointer
    │   ├─> FrameCommandBuffer pointer
    │   ├─> SimulationWorld pointer
    │   ├─> PerceptionCache
    │   └─> DecisionBuffer
    │
    ├─> context.prepare_caches()
    ├─> context.decisions().mark_all_stale()
    │
    └─> Scheduler::tick_systems(context)
            │
            ├─> [Bootstrap]         (reserved)
            ├─> [WorldUpdate]       SoilSystem → PlantGrowthSystem
            ├─> APPLY COMMANDS → [ResolveWorld]      PlantSeedingSystem → PlantCleanupSystem
            ├─> APPLY COMMANDS → [CommitWorld]
            ├─> [RefreshDerived]    DerivedStateRefreshSystem → VisionSystem
            ├─> [Decide]            LifecycleUpdateSystem → BrainInferenceSystem
            ├─> APPLY COMMANDS → [ResolveEcology]    MotorSystem → FeedingSystem → MetabolismSystem → ReproductionSystem
            ├─> APPLY COMMANDS → [CommitEcology]
            ├─> [Physics]           PhysicsSystem
            ├─> [RefreshPopState]   PopulationSystem (SnapshotOnly)
            ├─> APPLY COMMANDS → [ResolvePopCtrl]    PopulationSystem (ControlOnly)
            ├─> APPLY COMMANDS → [CommitPopCtrl]
            └─> [Accounting]        DerivedStateRefreshSystem → SpeciesIndexSystem →
                                     FitnessUpdateSystem → StatsSystem → AdaptiveControlSystem →
                                     TelemetrySystem
            │
            └─> APPLY REMAINING COMMANDS
```

### Force Accumulation Flow

```
MotorSystem (ResolveEcology)
    └─> Write KinematicsComponent::accumulated_force += impulse
         │
PhysicsSystem (Physics)
         ├─> Read accumulated_force
         ├─> Apply integration
         └─> Reset accumulated_force = {0, 0, 0}
```

### Energy Flow

```
MetabolismSystem (ResolveEcology)
    ├─> Read MetabolismComponent::energy
    ├─> Consume: energy -= basal_rate * dt
    ├─> Age: age += dt
    └─> Clamp: energy = max(0.0, energy)

FeedingSystem (ResolveEcology)
    ├─> Herbivore path:
    │   ├─> Query: context.world().plant_spatial_index() for nearby plants
    │   ├─> Read: PlantComponent::energy, ActuationComponent::eat
    │   ├─> Transfer: amount = min(plant.energy, rate * dt)
    │   ├─> Write: MetabolismComponent::energy += transfer (clamped)
    │   └─> Write: PlantComponent::energy -= transfer
    ├─> Carnivore path:
    │   ├─> Gate: ActuationComponent::attack + DecisionSnapshot::attack
    │   ├─> Check: CombatComponent::attack_timer (cooldown)
    │   ├─> Damage: HealthComponent::health -= attack_power * dt
    │   ├─> On kill: energy transfer via conversion_efficiency
    │   └─> Update CombatComponent + PursuitComponent + ThreatComponent
    └─> Update MemoryComponent on successful feed
```

### Perception → Decision Flow

```
DerivedStateRefreshSystem (RefreshDerivedState)
    ├─> Rebuild spatial indexes via context.world()
    └─> Populate PerceptionCache: contacts, threats, pursuit state

VisionSystem (RefreshDerivedState)
    ├─> Read VisionComponent config
    ├─> Read HeadingComponent forward direction
    ├─> Query spatial indexes via context.world()
    ├─> Write VisionResult per entity
    └─> Populate PerceptionSnapshot: vision_rays, bearings, nearest entities

BrainInferenceSystem (Decide)
    ├─> Read PerceptionSnapshot from context.perception()
    ├─> Read MemoryComponent for extra inputs
    ├─> Run neural inference
    └─> Write DecisionSnapshot to context.decisions()
        + Write ActuationComponent

MotorSystem (ResolveEcology)
    ├─> Read ActuationComponent impulse
    └─> Write KinematicsComponent accumulated_force

FeedingSystem (ResolveEcology)
    ├─> Read ActuationComponent eat/attack
    └─> Read DecisionSnapshot fresh_this_tick
```

### Terrain ↔ Physics Contract

**Contract**: Physics backend queries terrain heightfield for ground collisions.

**Data Flow**:
```
Physics Backend (narrow-phase)
    ├─> Query: context.world().terrain()
    │
    ├─> If terrain exists:
    │   ├─> terrain->height(x, z) → ground elevation
    │   ├─> terrain->normal(x, z) → surface normal
    │   └─> Apply collision with local normal
    │
    └─> If terrain absent:
        └─> Use flat ground_height plane
```

**Preconditions**:
- Terrain created by `EnvironmentBootstrapSystem` during Bootstrap phase
- Terrain owned by `SimulationWorld` via `set_terrain()`

**Postconditions**:
- Bodies collide with terrain surface (not penetrate)
- Collision response uses local surface normal

**Thread Safety**: Terrain queries are read-only and thread-safe; physics runs on simulation thread.

### BiomeMap Service Contract

**Contract**: `EnvironmentBootstrapSystem` generates a deterministic biome classification (`BiomeMap`) and stores it via `context.world().set_biome_map()` for the duration of the simulation.

**Data Flow**:
- **Writer**: Environment bootstrap allocates `BiomeMap` after the terrain is created so both share the same seed and grid sizing.
- **Readers**:
  - `SoilSystem` / `SoilGrid::regenerate_by_biome()` to apply biome-specific regeneration rates.
  - Plant seeding and growth systems to enforce biome masks per species.
  - Telemetry/viewer subsystems to colorize terrain or aggregate per-biome metrics.

**Access**: `context.world().biome_map()`

**Guarantees**:
- `sample(x, z)` is O(1) using bilinear interpolation over cached samples.
- Same config + seed → identical biome layout (verified in `tests/sim/test_biome_water_determinism.cpp`).
- Biome count stays within the requested 2–4 range; each requested biome appears in the generated mask.

### WaterMap Service Contract

**Contract**: Environment bootstrap computes water level, lakes, rivers, and shoreline distances (`WaterMap`) and stores it via `context.world().set_water_map()`.

**Data Flow**:
- **Writer**: `initialize_environment()` derives water depth from the terrain percentile and flow accumulation, then precomputes a shoreline distance field.
- **Readers**:
  - Plant systems classify aquatic/shoreline/terrestrial zones using `depth()` and `shore_distance()`.
  - Soil telemetry and acceptance tests consume `water_level()` and land fraction metrics.
  - The render client draws a translucent water overlay using the map data.

**Access**: `context.world().water_map()`

**Guarantees**:
- `depth(x, z) >= 0` and matches `is_water(x, z)`.
- Shore distance equals zero in water and grows smoothly on land.
- Deterministic per seed; at least 20% of sampled cells remain above water (see tests).

### EnvironmentStats Service Contract

**Contract**: `EnvironmentStats` is a lightweight telemetry cache owned by `SimulationWorld` and refreshed via `update_environment_stats()`.

**Data Flow**:
- **Writers**:
  - `StatsSystem` invokes `update_environment_stats()` at its logging cadence.
  - The render client also calls the helper every frame (since the viewer pauses the simulation loop).
- **Readers**:
  - HUD/telemetry code queries `context.world().environment_stats()` to render per-biome biomass, species counts, soil mean, and land fraction.

**Access**: `context.world().environment_stats()`

**Guarantees**:
- Helper recomputes aggregates from live ECS data (plant view, soil grid, biome/water maps).
- Arrays are reset before each update to avoid drift.
- Consumers treat the struct as read-only between updates.

---

### SpeciesIndexSystem Service Contract

**Contract**: `SpeciesIndexSystem` provides species clustering, accessed via `context.world().species_index_system()` when `scenario.enable_species_index` is true.

**Read Contract**:
- **Readers**: Telemetry systems (species rollups), evolutionary analysis systems
- **Read Frequency**: On-demand (when species classification needed)
- **Thread Safety**: Not thread-safe (simulation thread only)

**Write Contract**:
- **Writers**: Scenario setup via `context.world().set_species_index_system()`
- **Write Frequency**: Once during setup
- **Thread Safety**: Not thread-safe
- **Validation**: Pointer only set when `scenario.enable_species_index == true`

**Performance Considerations**:
- **Cost**: `SpeciesIndexSystem::tick()` is O(N²) where N = genome count (distance matrix computation)
- **Recommendation**: Configured via `species_index_interval_s` to run periodically
- **Access**: `system->get_species(genome_id)` provides O(1) average species lookup

**Guarantees**:
- Pointer is valid for the lifetime of the simulation (when enabled)
- `nullptr` indicates species indexing disabled
- Species IDs are deterministic for a given threshold and genome set
- System maintains species count within configured target range via dynamic threshold adjustment

### Plants ↔ Soil Contract

**Contract**: Plants sample soil nutrients for growth.

**Data Flow**:
```
PlantGrowthSystem (WorldUpdate)
    ├─> Read: TransformComponent::position
    ├─> Read: context.world().soil_volume()->sample(pos) when available
    ├─> Fallback: context.world().soil_grid()->sample(x, z) when SoilVolume is absent
    ├─> Compute: growth = growth_rate * dt * soil_factor
    └─> Write: PlantComponent::energy += growth (clamped to max_energy)
```

**Preconditions**:
- Soil grid owned by `SimulationWorld` via `set_soil_grid()`
- Soil volume may be owned by `SimulationWorld` via `set_soil_volume()`
- Plant has `TransformComponent` and `PlantComponent`

**Postconditions**:
- Plant energy increases based on soil availability
- Energy clamped to `[0, max_energy]`

**Synchronization**: Soil updates (WorldUpdate) occur before plant growth in system order.

### Feeding ↔ Plants ↔ Metabolism Contract

**Contract**: Feeding transfers energy from plants or prey based on diet, using spatial indexes and combat/pursuit state.

**Data Flow**:
```
FeedingSystem (ResolveEcology)
    ├─> Read: DietComponent::type
    ├─> Herbivore path:
    │   ├─> Gate: ActuationComponent::eat or DecisionSnapshot::eat
    │   ├─> Query: context.world().plant_spatial_index() for plants near herbivore
    │   ├─> For each plant in radius:
    │   │   ├─> Check: distance <= reach + plant.radius
    │   │   ├─> Read: PlantComponent::energy, FeedingIntent::rate
    │   │   ├─> Compute: transfer = min(plant.energy, rate * dt)
    │   │   ├─> Write: MetabolismComponent::energy += transfer (clamped)
    │   │   └─> Write: PlantComponent::energy -= transfer
    │   ├─> Update MemoryComponent::last_feed_bearing, ticks_since_feed on success
    │   └─> Mark plant dead if energy <= 0
    ├─> Carnivore path:
    │   ├─> Gate: ActuationComponent::attack + DecisionSnapshot::attack
    │   ├─> Check: CombatComponent::attack_timer (cooldown)
    │   ├─> Read: PursuitComponent::target_entity, engage_distance
    │   ├─> Query: context.world().creature_spatial_index() for prey
    │   ├─> Damage: HealthComponent::health -= attack_power * dt
    │   ├─> On kill (health <= 0):
    │   │   ├─> transfer = prey.energy * conversion_efficiency
    │   │   ├─> Write: MetabolismComponent::energy += transfer (predator, clamped)
    │   │   └─> Write: prey MetabolismComponent::energy -= transfer
    │   ├─> Apply: ThreatComponent to prey
    │   └─> Update CombatComponent cooldown/target, PursuitComponent pursuit_time
    └─> Update CombatComponent cooldown and target on successful attack
```

**Preconditions**:
- Feeder has `FeedingIntent`, `MetabolismComponent`, `DietComponent`
- Plant has `PlantComponent` with `alive == true`
- `PlantSpatialIndex` rebuilt in RefreshDerivedState before feeding queries
- `CreatureSpatialIndex` rebuilt in RefreshDerivedState before predation queries
- Carnivores have `ActuationComponent`, `CombatComponent`, `PursuitComponent`

**Postconditions**:
- Energy never < 0 (clamped)
- Predator energy never > max_energy (clamped)
- Plant marked dead if energy depleted
- Prey entity may be destroyed via `context.commands().queue_destroy()` when health depleted

**Energy Conservation**: Energy transferred atomically; conversion_efficiency accounts for loss during predation.

**Thread Safety**: Not thread-safe; all mutations occur during feeding system tick.

---

## Contract Violations

### Undefined Behavior

- Accessing component that doesn't exist (use `try_get()` instead)
- Modifying registry from multiple threads
- Calling `tick()` before systems registered
- Passing `nullptr` to `add_system()`
- Directly modifying registry during system tick (use `context.commands()` instead)

### Precondition Violations

- `inverse_mass < 0.0` (should be >= 0.0)
- `energy < 0.0` or `energy > max_energy` (should be clamped)
- `fixed_dt <= 0.0` (should be positive)

### Postcondition Guarantees

- `accumulated_force` always reset after physics tick
- `energy` always in `[0, max_energy]` after metabolism tick
- `position` always finite after physics tick
- `health` always in `[0, max_health]` after feeding tick
- Deferred commands applied at barrier phases and tick end

---

## Telemetry Contracts

### Telemetry System Access

**Read Contract**:
- **Readers**: Systems emitting events (FeedingSystem, MetabolismSystem, ReproductionSystem, SpeciesIndexSystem, BrainInferenceSystem, MotorSystem)
- **Access**: `context.world().telemetry_system()`
- **Read Frequency**: Event-triggered
- **Thread Safety**: Not thread-safe (simulation thread only)

**Write Contract**:
- **Writers**: Scenario setup via `context.world().set_telemetry_system()`
- **Write Frequency**: Once during setup
- **Thread Safety**: Not thread-safe

**Guarantees**:
- Pointer is valid for the lifetime of the simulation (when enabled)
- `nullptr` indicates telemetry disabled

---

### Telemetry Output Database

Telemetry writes one SQLite database per run:

```text
<telemetry.output_dir>/<telemetry.run_id>/telemetry.sqlite
```

Primary tables:

- `runs`: run metadata and resolved telemetry config.
- `ticks`: per-tick population, energy, soil, event, and wall-time metrics.
- `system_timings`: scheduler timing samples, including telemetry self-time.
- `events`: indexed domain events with JSON payload details.
- `entity_snapshots`: periodic/anomaly-triggered entity state snapshots.
- `brain_traces`: sampled brain outputs.
- `reproduction_funnel`: per-tick reproduction readiness counters.
- `anomalies`: detected runtime anomalies.

**Guarantees**:
- `schema_version` increments on breaking schema changes
- `run_id` is stable across all records within a run
