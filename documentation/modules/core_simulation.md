# Module: Core Simulation

## Overview

The core simulation module provides the foundational infrastructure for the evolution system. It manages the simulation lifecycle, frame-phased system execution, deferred command buffers, and per-tick AI state (perception/decision caches). Systems are organized into 13 ordered `FramePhase` stages, with barriers that apply deferred commands between phases to avoid mid-frame mutation hazards.

## Files

### Headers

- `sim/include/evolution/sim/simulation_app.h`
- `sim/include/evolution/sim/scheduler.h`
- `sim/include/evolution/sim/simulation_context.h`
- `sim/include/evolution/sim/frame_command_buffer.h`
- `sim/include/evolution/sim/frame_ai_state.h`
- `sim/include/evolution/sim/simulation_world.h`
- `sim/include/evolution/sim/metabolism_system.h`
- `sim/include/evolution/sim/fitness_update_system.h`
- `sim/include/evolution/sim/stats_system.h`
- `sim/include/evolution/sim/brain_inference_system.h`
- `sim/include/evolution/sim/motor_system.h`
- `sim/include/evolution/sim/environment/soil_system.h`
- `sim/include/evolution/sim/environment/feeding_system.h`
- `sim/include/evolution/sim/perception/vision_system.h`
- `sim/include/evolution/sim/lifecycle_update_system.h`
- `sim/include/evolution/sim/reproduction_system.h`
- `sim/include/evolution/sim/physics_system.h`
- `sim/include/evolution/sim/derived_state_refresh_system.h`
- `sim/include/evolution/sim/species_index_system.h`
- `sim/include/evolution/sim/adaptive_control_system.h`
- `sim/include/evolution/sim/telemetry_system.h`

### Sources

- `sim/src/simulation_app.cpp`
- `sim/src/scheduler.cpp`
- `sim/src/simulation_world.cpp`
- `sim/src/metabolism_system.cpp`
- `sim/src/fitness_update_system.cpp`
- `sim/src/stats_system.cpp`
- `sim/src/brain_inference_system.cpp`
- `sim/src/motor_system.cpp`
- `sim/src/environment/soil_system.cpp`
- `sim/src/environment/feeding_system.cpp`
- `sim/src/perception/vision_system.cpp`
- `sim/src/lifecycle_update_system.cpp`
- `sim/src/reproduction_system.cpp`
- `sim/src/physics_system.cpp`
- `sim/src/derived_state_refresh_system.cpp`
- `sim/src/species_index_system.cpp`
- `sim/src/adaptive_control_system.cpp`
- `sim/src/telemetry/telemetry_system.cpp`

## Classes

### SimulationApp

**Purpose**: High-level facade managing simulation lifecycle, world state, and system execution.

**Responsibilities**:
- Owns the ECS registry, `Scheduler`, and `SimulationWorld`
- Manages simulation time progression via `fixed_dt` increments
- Orchestrates frame-phased system execution through `begin_tick()` / `end_tick()`
- Implements `IWorldTime` interface for time queries

**Public API**:

```cpp
struct SimulationConfig {
    double fixed_dt{1.0 / 60.0};
};

class SimulationApp : public IWorldTime {
public:
    explicit SimulationApp(SimulationConfig config = {});
    void tick();
    void run_for_steps(std::size_t steps);
    [[nodiscard]] entt::registry& registry();
    [[nodiscard]] Scheduler& scheduler();
    [[nodiscard]] Scheduler& pipeline();
    [[nodiscard]] SimulationWorld& world() noexcept;
    [[nodiscard]] const SimulationWorld& world() const noexcept;
    [[nodiscard]] double simulation_time() const noexcept override;
    [[nodiscard]] double fixed_dt() const noexcept override;
    [[nodiscard]] std::size_t tick_count() const noexcept override;
};
```

**State Management**:

| Field | Type | Description |
|---|---|---|
| `registry_` | `entt::registry` | Owned ECS registry |
| `scheduler_` | `Scheduler` | Owned system scheduler with staged execution |
| `world_` | `SimulationWorld` | Owned world state |
| `fixed_dt_` | `double` | Timestep duration, set from config, immutable after construction |
| `simulation_time_` | `double` | Accumulated time, incremented each `end_tick()` |
| `tick_count_` | `std::size_t` | Total ticks executed, incremented each `end_tick()` |

**Lifecycle**:

1. **Construction**: Initialize registry, scheduler, world, time counters
2. **Setup Phase**: Register systems via `scheduler().add_system(stage, system)`
3. **Execution Phase**: Call `tick()` or `run_for_steps()` repeatedly
4. **Destruction**: Automatic cleanup of all owned resources

`tick()` calls `begin_tick()`, iterates all 13 `FramePhase` stages via the scheduler (with command-buffer barriers between phases), then calls `end_tick()`. `scheduler()` and `pipeline()` return the same `Scheduler&` (alias).

### FramePhase Enum

**Purpose**: Defines the 13 ordered execution stages within each simulation tick. Systems are bucketed into these stages; deferred command buffers are flushed at specific barriers between phases.

```cpp
enum class FramePhase : std::size_t {
    Bootstrap = 0,
    WorldUpdate = 1,
    ResolveWorld = 2,
    CommitWorld = 3,
    RefreshDerivedState = 4,
    Decide = 5,
    ResolveEcology = 6,
    CommitEcology = 7,
    Physics = 8,
    RefreshPopulationState = 9,
    ResolvePopulationControl = 10,
    CommitPopulationControl = 11,
    Accounting = 12,
    Count = 13
};
```

**Stage Descriptions**:

| Phase | Systems | Purpose |
|---|---|---|
| **Bootstrap** (0) | *(none currently)* | One-time or per-tick bootstrap hooks |
| **WorldUpdate** (1) | SoilSystem, PlantGrowthSystem | Advance world state (soil, plant growth) |
| **ResolveWorld** (2) | PlantSeedingSystem, PlantCleanupSystem | Resolve pending world changes; **barrier**: apply deferred commands queued during WorldUpdate |
| **CommitWorld** (3) | *(none currently)* | Finalize world mutations; **barrier**: apply remaining deferred commands |
| **RefreshDerivedState** (4) | DerivedStateRefreshSystem, VisionSystem | Recompute derived/cached state and perception data |
| **Decide** (5) | LifecycleUpdateSystem, BrainInferenceSystem | AI decision-making and neural inference |
| **ResolveEcology** (6) | MotorSystem, FeedingSystem, MetabolismSystem, ReproductionSystem | Execute ecological interactions; **barrier**: apply deferred ecology commands |
| **CommitEcology** (7) | *(none currently)* | Finalize ecology mutations; **barrier**: apply deferred ecology commands |
| **Physics** (8) | PhysicsSystem | Physics simulation step |
| **RefreshPopulationState** (9) | PopulationSystem (SnapshotOnly) | Snapshot current population metrics |
| **ResolvePopulationControl** (10) | PopulationSystem (ControlOnly) | Apply population control decisions; **barrier**: apply population control commands |
| **CommitPopulationControl** (11) | *(none currently)* | Finalize population control; **barrier**: apply final population commands |
| **Accounting** (12) | DerivedStateRefreshSystem (SpatialAndPopulation), SpeciesIndexSystem, FitnessUpdateSystem, StatsSystem, AdaptiveControlSystem, TelemetrySystem | Telemetry, fitness, stats, and adaptive control |

**Deferred Command Barriers**:

Commands queued into `FrameCommandBuffer` during a phase are applied at the next barrier phase:

- **ResolveWorld** (2): flush commands from WorldUpdate
- **CommitWorld** (3): flush remaining deferred commands
- **ResolveEcology** (6): flush deferred ecology commands
- **CommitEcology** (7): flush deferred ecology commands
- **ResolvePopulationControl** (10): flush population control commands
- **CommitPopulationControl** (11): flush final population commands

### Scheduler

**Purpose**: Manages ordered execution of registered systems across `FramePhase` stages.

**Public API**:

```cpp
class Scheduler {
public:
    using SystemStage = FramePhase;
    void add_system(std::unique_ptr<ISystem> system);
    void add_system(SystemStage stage, std::unique_ptr<ISystem> system);
    void tick_systems(SimulationContext& context);
};
```

**State**:

- `staged_systems_`: `std::array<std::vector<std::unique_ptr<ISystem>>, 13>` — stage-indexed buckets. Systems execute in registration order within each stage, and stages execute in numeric order.

**Execution Model**:

```
for phase in [0..12]:
    update SimulationContext phase
    for system in staged_systems_[phase]:
        system->tick(context)
```

**Parameters**:

- `add_system(std::unique_ptr<ISystem> system)`: Adds to default stage (implementation-defined).
- `add_system(SystemStage stage, std::unique_ptr<ISystem> system)`: Adds to specified stage bucket. Ownership transfers to the scheduler.
- `tick_systems(SimulationContext& context)`: Executes all systems across all stages sequentially.

### ISystem Interface

**Purpose**: Abstract interface all simulation systems must implement.

```cpp
class ISystem {
public:
    virtual ~ISystem() = default;
    virtual void tick(SimulationContext& context) = 0;
    virtual std::string_view name() const = 0;
};
```

- `tick(context)`: Called once per simulation tick. Systems read/write the registry and other context state.
- `name()`: Returns a stable string identifier for logging and diagnostics.

### SimulationContext

**Purpose**: Bundles all per-tick state passed to systems — registry, timing, current phase, command buffer, world, perception cache, and decision buffer.

**Public API**:

```cpp
class SimulationContext {
public:
    SimulationContext(entt::registry& registry, double fixed_dt, double sim_time);
    SimulationContext(entt::registry& registry, double fixed_dt, double sim_time,
                      std::size_t tick_count, FramePhase phase,
                      FrameCommandBuffer* command_buffer, SimulationWorld* world = nullptr);

    [[nodiscard]] entt::registry& registry();
    [[nodiscard]] const entt::registry& registry() const;
    [[nodiscard]] double fixed_dt() const;
    [[nodiscard]] double simulation_time() const;
    [[nodiscard]] std::size_t tick_count() const noexcept;
    [[nodiscard]] FramePhase phase() const noexcept;
    [[nodiscard]] FrameCommandBuffer& commands() noexcept;
    [[nodiscard]] const FrameCommandBuffer& commands() const noexcept;
    [[nodiscard]] SimulationWorld& world() noexcept;
    [[nodiscard]] const SimulationWorld& world() const noexcept;
    [[nodiscard]] PerceptionCache& perception() noexcept;
    [[nodiscard]] const PerceptionCache& perception() const noexcept;
    [[nodiscard]] DecisionBuffer& decisions() noexcept;
    [[nodiscard]] const DecisionBuffer& decisions() const noexcept;
    void set_phase(FramePhase phase) noexcept;
    void prepare_caches();
};
```

**Constructors**:

- **Minimal**: Takes registry reference, `fixed_dt`, and `sim_time`. Used for testing or simple contexts.
- **Full**: Takes all fields including `tick_count`, `phase`, `command_buffer` pointer, and optional `world` pointer. Used by `SimulationApp` during normal tick execution.

**Key Accessors**:

| Accessor | Returns | Notes |
|---|---|---|
| `registry()` | `entt::registry&` | Mutable access to ECS registry |
| `fixed_dt()` | `double` | Timestep duration (immutable per tick) |
| `simulation_time()` | `double` | Current accumulated time |
| `tick_count()` | `std::size_t` | Monotonic tick counter |
| `phase()` | `FramePhase` | Current execution phase |
| `commands()` | `FrameCommandBuffer&` | Deferred command buffer for this tick |
| `world()` | `SimulationWorld&` | World state |
| `perception()` | `PerceptionCache&` | Entity-indexed perception snapshots |
| `decisions()` | `DecisionBuffer&` | Entity-indexed decision snapshots |
| `set_phase()` | `void` | Updates current phase (called by scheduler between stages) |
| `prepare_caches()` | `void` | Pre-allocates/resizes perception and decision caches for current entity set |

**Lifetime**: Created at the start of `SimulationApp::tick()`, destroyed at tick end.

### FrameCommandBuffer

**Purpose**: Buffers deferred mutations (spawns, destroys, arbitrary registry mutations) so that systems can schedule structural changes without invalidating mid-frame iteration. Applied at phase barriers.

**Public API**:

```cpp
class FrameCommandBuffer {
public:
    using RegistryMutation = std::function<void(entt::registry&)>;
    using DestroyCallback = std::function<void(entt::registry&, entt::entity)>;
    using SpawnMaterializer = std::function<bool(entt::registry&, entt::entity)>;

    explicit FrameCommandBuffer(entt::registry* immediate_registry = nullptr);
    [[nodiscard]] bool deferred() const noexcept;
    void queue_registry_mutation(RegistryMutation mutation);
    void queue_destroy(entt::entity entity, DestroyCallback callback = {});
    void queue_plant_spawn(SpawnMaterializer materialize);
    void queue_creature_spawn(SpawnMaterializer materialize);
    void apply(entt::registry& registry);
    void clear();
};
```

**Deferred vs Immediate Mode**:

- **Deferred** (`immediate_registry == nullptr`): Commands are queued and only applied when `apply()` is called. This is the normal mode during simulation ticks.
- **Immediate** (`immediate_registry != nullptr`): Commands execute directly against the registry. Useful for tests or non-phased contexts.

`deferred()` returns `true` when in deferred mode.

**Command Types**:

| Method | Description |
|---|---|
| `queue_registry_mutation(mutation)` | Queue an arbitrary lambda that receives the registry |
| `queue_destroy(entity, callback)` | Queue entity destruction with optional pre-destroy callback |
| `queue_plant_spawn(materialize)` | Queue a plant spawn; materializer receives (registry, entity) and returns success |
| `queue_creature_spawn(materialize)` | Queue a creature spawn; same signature as plant spawn |

**Apply Order**:

`apply(registry)` flushes queued commands in the order they were enqueued, then calls `clear()`. Systems should not assume a specific interleaving of mutation types — only FIFO ordering within each category.

### PerceptionCache and DecisionBuffer

**Purpose**: Per-entity caches that store AI perception data and brain decision outputs for the current tick. Allocated and sized via `SimulationContext::prepare_caches()`.

**PerceptionSnapshot** (per entity):

```cpp
struct PerceptionSnapshot {
    Vec3 heading_forward{1.0, 0.0, 0.0};
    std::array<VisionRaySample, 64> vision_rays{};
    std::array<double, 64 * 3> vision_buffer{};
    std::uint32_t active_ray_count{0};
    double contact_count_norm{0.0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_norm{0.0};
    bool threat_present{false};
    Vec3 threat_direction{0.0, 0.0, 0.0};
    entt::entity pursuit_target{entt::null};
    double pursuit_distance_norm{0.0};
    double pursuit_bearing{0.0};
    double nearest_plant_bearing_rel{0.0};
    double nearest_plant_dist_norm{1.0};
    double plant_ray_fraction{0.0};
    double nearest_prey_bearing_rel{0.0};
    double nearest_prey_dist_norm{1.0};
    double prey_ray_fraction{0.0};
};
```

Captures vision ray results, contact normals, threat presence/direction, pursuit target, and nearest food/prey bearings. Written by `VisionSystem` and `DerivedStateRefreshSystem` during `RefreshDerivedState`, consumed by `BrainInferenceSystem` during `Decide`.

**DecisionSnapshot** (per entity):

```cpp
struct DecisionSnapshot {
    double impulse_x{0.0};
    double impulse_z{0.0};
    bool jump{false};
    bool eat{false};
    bool attack{false};
    bool fresh_this_tick{false};
};
```

Stores motor commands output by brain inference. Written by `BrainInferenceSystem`, consumed by `MotorSystem` and `FeedingSystem` during `ResolveEcology`.

**Container types**:

- `PerceptionCache`: Entity-indexed vector of `PerceptionSnapshot`
- `DecisionBuffer`: Entity-indexed vector of `DecisionSnapshot`

### MetabolismSystem

**Purpose**: Provide the baseline life-support loop by draining metabolic energy and pruning depleted entities.

**Responsibilities**:
- Iterate all entities with `MetabolismComponent`
- Consume `basal_rate * dt` from `energy`
- Clamp `energy` to `[0, max_energy]`
- Destroy entities whose reserves reach zero (configurable)

**Public API**:

```cpp
explicit MetabolismSystem(bool destroy_on_zero = true) noexcept;
void tick(SimulationContext& context) override;
[[nodiscard]] std::string_view name() const override noexcept;
void set_destroy_on_zero(bool enabled) noexcept;
```

**Parameters**:

- `destroy_on_zero` (constructor): `bool`, default `true`. Whether to destroy entities when energy reaches zero.
- `enabled` (`set_destroy_on_zero`): Toggle for depletion-driven destruction.

**Returns**: `name()` returns `"metabolism"`.

**State**: `destroy_on_zero_` (policy flag), `recycle_bin_` (scratch buffer for batched destruction).

**Performance**: O(N) where N = entities with `MetabolismComponent`.

### FitnessUpdateSystem

**Purpose**: Integrate age and energy metrics into a scalar fitness score for deterministic selection.

**Responsibilities**:
- Iterate all entities possessing both `FitnessComponent` and `MetabolismComponent`
- Increment `FitnessComponent::age_seconds` by the fixed timestep
- Accumulate `energy * dt` into `FitnessComponent::energy_int_accum`
- Recompute `FitnessComponent::last_fitness` using configured weights

**Public API**:

```cpp
explicit FitnessUpdateSystem(FitnessWeights weights = {}) noexcept;
void tick(SimulationContext& context) override;
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `name()` returns `"fitness_update"`.

**State**: `weights_` — immutable coefficients for fitness computation.

**Execution Order**: Runs in the Accounting phase, after cleanup and before species indexing/reproduction.

**Performance**: O(N) where N = entities with `{FitnessComponent, MetabolismComponent}`.

### StatsSystem

**Purpose**: Emit periodic health metrics (entity counts, mean metabolic energy) for headless diagnostics.

**Responsibilities**:
- Track elapsed time against a reporting interval
- Sample registry metrics when interval elapses
- Log values through `spdlog`

**Public API**:

```cpp
explicit StatsSystem(double interval_seconds = 1.0) noexcept;
void tick(SimulationContext& context) override;
[[nodiscard]] std::string_view name() const override noexcept;
void set_interval(double interval_seconds) noexcept;
```

**Parameters**:

- `interval_seconds`: Seconds between logs. `<= 0` logs every tick. Default `1.0`.

**Returns**: `name()` returns `"stats"`.

**State**: `interval_` (cadence), `accumulator_` (elapsed since last log).

**Performance**: O(M) where M = entities with `MetabolismComponent`; logging cost dominated by `spdlog::info`.

## Data Contracts

### SimulationApp → Scheduler

**Contract**: `SimulationApp` owns `Scheduler`, provides access via `scheduler()` (aliased as `pipeline()`).

**Data Flow**:
- Setup: `SimulationApp` → `Scheduler::add_system(stage, system)`
- Execution: `SimulationApp::tick()` iterates phases, calls `Scheduler::tick_systems(context)`

### SimulationApp → SimulationContext

**Contract**: `SimulationApp` constructs a `SimulationContext` each tick with all required state and passes it through the scheduler to systems.

**Data Flow**:
- `begin_tick()` creates `SimulationContext` with registry, timing, `FrameCommandBuffer`, `SimulationWorld`
- Context phase is updated between stages via `set_phase()`
- `end_tick()` destroys context

### SimulationContext → FrameCommandBuffer

**Contract**: Systems queue deferred mutations via `context.commands()`. Barriers between phases call `commands().apply(registry)` to flush.

**Ownership**: `SimulationApp` owns the `FrameCommandBuffer`; `SimulationContext` holds a pointer.

### SimulationContext → PerceptionCache / DecisionBuffer

**Contract**: `prepare_caches()` sizes both caches to the current entity set. Vision/derived-state systems write perception; brain systems write decisions; motor/feeding systems consume decisions.

**Lifetime**: Caches are valid for the duration of a single tick.

### Scheduler → ISystem

**Contract**: `Scheduler` owns system instances via `unique_ptr`, invokes `tick()` in stage order.

**Ownership**: `Scheduler` owns all registered systems.

### Systems → Registry

**Contract**: Systems access the ECS registry via `context.registry()` using EnTT views.

**Access Pattern**: Systems use `registry.view<Components...>()` for iteration. Structural changes (create/destroy) must go through `FrameCommandBuffer` during phased execution.

### MetabolismSystem → MetabolismComponent

- **Read**: `energy`, `max_energy`, `basal_rate`
- **Write**: `energy` (clamped to `[0, max_energy]`)
- **Side Effects**: Optional `registry.destroy(entity)` when energy depleted

### StatsSystem → Registry

- **Read**: `registry.alive()`, `MetabolismComponent::energy`
- **Write**: None

## Dependencies

### Internal

- `sim/components`: Component definitions (MetabolismComponent, FitnessComponent, etc.)
- `sim/systems`: System interfaces (`ISystem`)
- `sim/environment`: SoilSystem, FeedingSystem
- `sim/perception`: VisionSystem
- `sim/telemetry`: TelemetrySystem

### External

- **EnTT**: ECS framework (`entt::registry`, `entt::entity`)
- **spdlog**: Logging (`spdlog::trace`, `spdlog::info`)
- **genetics**: Genome storage and brain inference (via `sim_genetics` library)

## Related Documentation

- [Brain Module](brain.md) — Brain inference and neural network details
- [Components](components.md) — ECS component definitions
- [Environment](environment.md) — Soil, feeding, and plant systems
- [Physics System](physics_system.md) — Physics integration
- [Reproduction](reproduction.md) — Reproduction lifecycle
- [Scenario](scenario.md) — System registration and scenario configuration
- [Species Index](species_index.md) — Species tracking and indexing
- [Telemetry](telemetry.md) — Telemetry and adaptive control
