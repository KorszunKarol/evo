# API Reference: Complete Function Signatures

## SimulationApp

### Construction

```cpp
explicit SimulationApp(SimulationConfig config = {});
```

**Parameters**:
- `config`: `SimulationConfig` (optional, default-constructed)
  - `double fixed_dt`: Timestep duration in seconds (default: 1/60.0)

**Returns**: `SimulationApp` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick();
```

**Parameters**: None

**Returns**: `void`

**Exceptions**: May propagate exceptions from registered systems

**Complexity**: O(S) where S = number of registered systems

**Side Effects**:
- Advances simulation by one timestep
- Updates `simulation_time_` by `fixed_dt_`
- Increments `tick_count_`

---

### run_for_steps()

```cpp
void run_for_steps(std::size_t steps);
```

**Parameters**:
- `steps`: `std::size_t` - Number of ticks to execute
  - Range: `[1, SIZE_MAX]`
  - Precondition: `steps > 0` (undefined behavior if 0)

**Returns**: `void`

**Exceptions**: May propagate exceptions from registered systems

**Complexity**: O(S × steps) where S = number of registered systems

**Side Effects**: Calls `tick()` `steps` times

---

### registry()

```cpp
[[nodiscard]] entt::registry& registry();
```

**Parameters**: None

**Returns**: `entt::registry&` - Mutable reference to internal registry

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Lifetime**: Valid for lifetime of `SimulationApp`

---

### scheduler()

```cpp
[[nodiscard]] Scheduler& scheduler();
```

**Parameters**: None

**Returns**: `Scheduler&` - Reference to internal scheduler

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Lifetime**: Valid for lifetime of `SimulationApp`

---

### pipeline()

```cpp
[[nodiscard]] Scheduler& pipeline();
```

**Parameters**: None

**Returns**: `Scheduler&` - Reference to internal scheduler (alias for `scheduler()`)

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Lifetime**: Valid for lifetime of `SimulationApp`

---

### world()

```cpp
[[nodiscard]] SimulationWorld& world() noexcept;
```

**Parameters**: None

**Returns**: `SimulationWorld&` - Reference to internal simulation world

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Lifetime**: Valid for lifetime of `SimulationApp`

---

### simulation_time()

```cpp
[[nodiscard]] double simulation_time() const;
```

**Parameters**: None

**Returns**: `double` - Current simulation time in seconds
  - Range: `[0.0, ∞)`
  - Precision: Double precision floating point

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe (value may change)

---

### fixed_dt()

```cpp
[[nodiscard]] double fixed_dt() const;
```

**Parameters**: None

**Returns**: `double` - Fixed timestep duration in seconds
  - Immutable: Set at construction, never changes
  - Typical: `1/60.0` (60 Hz) or `1/120.0` (120 Hz)

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Thread-safe (read-only constant)

---

### tick_count()

```cpp
[[nodiscard]] std::size_t tick_count() const noexcept;
```

**Parameters**: None

**Returns**: `std::size_t` - Number of completed simulation ticks

**Exceptions**: None

**Complexity**: O(1)

---

## Scheduler

### SystemStage / FramePhase

```cpp
using SystemStage = FramePhase;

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

**Description**: Fine-grained execution phases for frame-pipeline scheduling. Systems run in phase order, preserving insertion order within each phase. `SystemStage` is an alias for `FramePhase`.

---

### add_system()

```cpp
void add_system(std::unique_ptr<ISystem> system);
```

**Parameters**:
- `system`: `std::unique_ptr<ISystem>` - Ownership-transferring pointer
  - Precondition: `system != nullptr` (undefined behavior if null)
  - Ownership: Transferred to scheduler

**Returns**: `void`

**Exceptions**: May throw `std::bad_alloc` if vector reallocation fails

**Complexity**: O(1) amortized

**Side Effects**: Adds system to execution list (preserves order)

**Thread Safety**: Not thread-safe (setup phase only)

---

### add_system() (staged)

```cpp
void add_system(SystemStage stage, std::unique_ptr<ISystem> system);
```

**Parameters**:
- `stage`: `SystemStage` - Target execution stage
- `system`: `std::unique_ptr<ISystem>` - Ownership-transferring pointer

**Returns**: `void`

**Exceptions**: May throw `std::bad_alloc` if stage vector reallocation fails

**Complexity**: O(1) amortized

**Side Effects**: Adds system to specified stage queue

**Thread Safety**: Not thread-safe (setup phase only)

---

### tick_systems()

```cpp
void tick_systems(SimulationContext& context);
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state
  - Precondition: Context references valid registry
  - Lifetime: Must outlive method call

**Returns**: `void`

**Exceptions**: May propagate exceptions from system `tick()` methods

**Complexity**: O(N) where N = number of registered systems

**Side Effects**: Invokes `tick()` on all registered systems sequentially

**Thread Safety**: Not thread-safe (execution phase only)

---

## SimulationContext

### Constructor (basic)

```cpp
SimulationContext(entt::registry& registry, double fixed_dt, double sim_time);
```

**Parameters**:
- `registry`: `entt::registry&` - Reference to ECS registry
  - Lifetime: Must outlive context
- `fixed_dt`: `double` - Timestep duration in seconds
  - Range: `(0.0, ∞)`
- `sim_time`: `double` - Current simulation time in seconds
  - Range: `[0.0, ∞)`

**Returns**: `SimulationContext` instance

**Exceptions**: None

**Complexity**: O(1)

---

### Constructor (full)

```cpp
SimulationContext(entt::registry& registry, double fixed_dt, double sim_time,
                  std::size_t tick_count, FramePhase phase,
                  FrameCommandBuffer* command_buffer, SimulationWorld* world = nullptr);
```

**Parameters**:
- `registry`: `entt::registry&` - Reference to ECS registry
- `fixed_dt`: `double` - Timestep duration in seconds
- `sim_time`: `double` - Current simulation time in seconds
- `tick_count`: `std::size_t` - Current tick number
- `phase`: `FramePhase` - Current frame phase
- `command_buffer`: `FrameCommandBuffer*` - Pointer to command buffer (non-owning)
- `world`: `SimulationWorld*` - Pointer to simulation world (optional, non-owning)

**Returns**: `SimulationContext` instance

**Exceptions**: None

**Complexity**: O(1)

---

### registry()

```cpp
[[nodiscard]] entt::registry& registry();
```

**Parameters**: None

**Returns**: `entt::registry&` - Mutable registry reference

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

---

### fixed_dt()

```cpp
[[nodiscard]] double fixed_dt() const;
```

**Parameters**: None

**Returns**: `double` - Timestep duration in seconds

**Exceptions**: None

**Complexity**: O(1)

---

### simulation_time()

```cpp
[[nodiscard]] double simulation_time() const;
```

**Parameters**: None

**Returns**: `double` - Current simulation time in seconds

**Exceptions**: None

**Complexity**: O(1)

---

### tick_count()

```cpp
[[nodiscard]] std::size_t tick_count() const noexcept;
```

**Parameters**: None

**Returns**: `std::size_t` - Current tick number

**Exceptions**: None

**Complexity**: O(1)

---

### phase()

```cpp
[[nodiscard]] FramePhase phase() const noexcept;
```

**Parameters**: None

**Returns**: `FramePhase` - Current frame phase

**Exceptions**: None

**Complexity**: O(1)

---

### commands()

```cpp
[[nodiscard]] FrameCommandBuffer& commands() noexcept;
```

**Parameters**: None

**Returns**: `FrameCommandBuffer&` - Reference to the frame command buffer

**Exceptions**: None

**Complexity**: O(1)

---

### world()

```cpp
[[nodiscard]] SimulationWorld& world() noexcept;
```

**Parameters**: None

**Returns**: `SimulationWorld&` - Reference to the simulation world

**Exceptions**: None

**Complexity**: O(1)

---

### perception()

```cpp
[[nodiscard]] PerceptionCache& perception() noexcept;
```

**Parameters**: None

**Returns**: `PerceptionCache&` - Reference to the perception cache

**Exceptions**: None

**Complexity**: O(1)

---

### decisions()

```cpp
[[nodiscard]] DecisionBuffer& decisions() noexcept;
```

**Parameters**: None

**Returns**: `DecisionBuffer&` - Reference to the decision buffer

**Exceptions**: None

**Complexity**: O(1)

---

### set_phase()

```cpp
void set_phase(FramePhase phase) noexcept;
```

**Parameters**:
- `phase`: `FramePhase` - New frame phase

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1)

---

### prepare_caches()

```cpp
void prepare_caches();
```

**Parameters**: None

**Returns**: `void`

**Exceptions**: None

**Complexity**: Implementation-defined (depends on cache initialization)

**Side Effects**: Initializes or resets internal caches for the current frame

---

## ISystem Interface

### tick()

```cpp
virtual void tick(SimulationContext& context) = 0;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: Implementation-defined

**Complexity**: Implementation-defined (typically O(N) where N = entities)

**Pure Virtual**: Must be implemented by derived classes

---

### name()

```cpp
virtual std::string_view name() const = 0;
```

**Parameters**: None

**Returns**: `std::string_view` - System name identifier

**Exceptions**: None

**Complexity**: O(1)

**Pure Virtual**: Must be implemented by derived classes

---

### Destructor

```cpp
virtual ~ISystem() = default;
```

**Parameters**: None

**Returns**: None

**Exceptions**: None

**Virtual**: Allows safe polymorphic deletion

---

## PhysicsSystem

### Constructor

```cpp
explicit PhysicsSystem(std::unique_ptr<IPhysicsBackend> backend);
```

**Parameters**:
- `backend`: `std::unique_ptr<IPhysicsBackend>` – transfer of ownership to the system

**Returns**: `PhysicsSystem`

**Exceptions**: `std::invalid_argument` if `backend == nullptr`

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` – registry/timing handle for the current tick

**Returns**: `void`

**Exceptions**: Propagates backend failures

**Complexity**: O(N + P) where N = body count, P = active contact pairs

**Side Effects**: Calls backend `sync_from_registry()` and `step()`, updates cached statistics

---

### name()

```cpp
[[nodiscard]] std::string_view name() const override noexcept;
```

**Returns**: `std::string_view` – always `"physics"`

**Exceptions**: None

**Complexity**: O(1)

---

### stats()

```cpp
[[nodiscard]] const IPhysicsBackend::Stats& stats() const noexcept;
```

**Returns**: Cached backend statistics from the previous tick

**Exceptions**: None

**Complexity**: O(1)

---

## MetabolismSystem

### Constructor

```cpp
explicit MetabolismSystem(bool destroy_on_zero = true) noexcept;
```

**Parameters**:
- `destroy_on_zero`: `bool` – Whether entities are destroyed once `energy <= 0`

**Returns**: `MetabolismSystem`

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` – Registry/timing handle for current tick

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with `MetabolismComponent`

**Side Effects**:
- Clamps `MetabolismComponent::energy`
- Optionally destroys entities depleted of energy

---

### name()

```cpp
[[nodiscard]] std::string_view name() const override noexcept;
```

**Returns**: `std::string_view` literal `"metabolism"`

**Exceptions**: None

**Complexity**: O(1)

---

### set_destroy_on_zero()

```cpp
void set_destroy_on_zero(bool enabled) noexcept;
```

**Parameters**:
- `enabled`: `bool` – Enables or disables destruction of depleted entities

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1)

**Side Effects**: Updates internal policy applied on subsequent ticks

---

## FitnessUpdateSystem

### Constructor

```cpp
explicit FitnessUpdateSystem(FitnessWeights weights = {}) noexcept;
```

**Parameters**:
- `weights`: `FitnessWeights` – Coefficients applied to age, energy integral, and offspring count  
  (`double age_weight`, `double energy_weight`, `double offspring_weight`)

**Returns**: `FitnessUpdateSystem`

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` – Provides registry access and timing metadata

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities containing both `FitnessComponent` and `MetabolismComponent`

**Side Effects**:
- Increments `FitnessComponent::age_seconds` and `energy_int_accum`
- Recomputes `FitnessComponent::last_fitness`

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"fitness_update"`

**Exceptions**: None

**Complexity**: O(1)

---

## StatsSystem

### Constructor

```cpp
explicit StatsSystem(double interval_seconds = 1.0) noexcept;
```

**Parameters**:
- `interval_seconds`: `double` – Seconds between log statements (`<= 0` → every tick)

**Returns**: `StatsSystem`

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` – Registry/timing handle for the current tick

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with `MetabolismComponent`

**Side Effects**: Emits `spdlog::info` messages when the interval elapses

---

### name()

```cpp
[[nodiscard]] std::string_view name() const override noexcept;
```

**Returns**: `std::string_view` literal `"stats"`

**Exceptions**: None

**Complexity**: O(1)

---

### set_interval()

```cpp
void set_interval(double interval_seconds) noexcept;
```

**Parameters**:
- `interval_seconds`: `double` – Seconds between log statements (`<= 0` → every tick)

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1)

**Side Effects**: Updates scheduling cadence for subsequent ticks

---

## BrainInferenceSystem

### Constructor

```cpp
explicit BrainInferenceSystem(genetics::GenomeStorage& storage,
                              bool enable_hardcoded_foraging = true) noexcept;
```

**Parameters**:
- `storage`: `genetics::GenomeStorage&` - Reference to genome storage (must outlive system)
- `enable_hardcoded_foraging`: `bool` - Whether to use hardcoded foraging behavior as fallback (default: true)

**Returns**: `BrainInferenceSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with `GenomeHandleComponent`

**Side Effects**: Writes inference results to both `DecisionBuffer` and `ActuationComponent` for each creature

**Component Requirements**: `GenomeHandleComponent`, `TransformComponent`, `MetabolismComponent`

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"brain_inference"`

**Exceptions**: None

**Complexity**: O(1)

---

## MotorSystem

### Constructor

```cpp
explicit MotorSystem(double impulse_scale = 35.0, double jump_impulse = 90.0,
                     double motor_blend = 0.0) noexcept;
```

**Parameters**:
- `impulse_scale`: `double` - Scaling factor applied to movement impulses (default: 35.0)
- `jump_impulse`: `double` - Impulse magnitude for jump actions (default: 90.0)
- `motor_blend`: `double` - Blending factor for motor output interpolation (default: 0.0)

**Returns**: `MotorSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with `ActuationComponent`

**Side Effects**: Applies impulses to physics bodies based on actuation input

**Component Requirements**: `ActuationComponent`, `TransformComponent`, `KinematicsComponent`

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"motor"`

**Exceptions**: None

**Complexity**: O(1)

---

## DerivedStateRefreshSystem

### Constructor (default)

```cpp
DerivedStateRefreshSystem() = default;
```

**Parameters**: None

**Returns**: `DerivedStateRefreshSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### Constructor (SpatialAndPopulation mode)

```cpp
explicit DerivedStateRefreshSystem(SimulationWorld* world);
```

**Parameters**:
- `world`: `SimulationWorld*` - Non-owning pointer to simulation world for spatial index refresh

**Returns**: `DerivedStateRefreshSystem` instance

**Exceptions**: None

**Complexity**: O(1)

**Note**: When constructed with a world pointer, also refreshes spatial and population-derived state

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with derived components

**Side Effects**: Recomputes derived/cached state from primary components

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"derived_state_refresh"`

**Exceptions**: None

**Complexity**: O(1)

---

## VisionSystem

### Constructor

```cpp
VisionSystem() = default;
```

**Parameters**: None

**Returns**: `VisionSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N × V) where N = entities with vision, V = visible entities per observer

**Side Effects**: Populates perception cache with nearby entity observations

**Component Requirements**: `TransformComponent`, `VisionComponent`

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"vision"`

**Exceptions**: None

**Complexity**: O(1)

---

## LifecycleUpdateSystem

### Constructor

```cpp
explicit LifecycleUpdateSystem(genetics::GenomeStorage& storage);
```

**Parameters**:
- `storage`: `genetics::GenomeStorage&` - Reference to genome storage (must outlive system)

**Returns**: `LifecycleUpdateSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities with lifecycle components

**Side Effects**: Updates age, maturity, and lifecycle transitions for entities

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"lifecycle_update"`

**Exceptions**: None

**Complexity**: O(1)

---

## PopulationSystem

### Mode enum

```cpp
enum class Mode {
    SnapshotOnly,
    ControlOnly
};
```

**Values**:
- `SnapshotOnly`: Only records population snapshots
- `ControlOnly`: Only performs population control actions

---

### Constructor

```cpp
PopulationSystem(genetics::GenomeStorage& storage,
                 PopulationConfig config,
                 uint64_t seed,
                 Mode mode);
```

**Parameters**:
- `storage`: `genetics::GenomeStorage&` - Reference to genome storage (must outlive system)
- `config`: `PopulationConfig` - Population control parameters
- `seed`: `uint64_t` - Seed for deterministic operations
- `mode`: `Mode` - Operating mode (SnapshotOnly or ControlOnly)

**Returns**: `PopulationSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entity count

**Side Effects**: Records population snapshots and/or enforces population limits depending on mode

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"population"`

**Exceptions**: None

**Complexity**: O(1)

---

## AdaptiveControlSystem

### Constructor

```cpp
explicit AdaptiveControlSystem(AdaptiveControlConfig config);
```

**Parameters**:
- `config`: `AdaptiveControlConfig` - Configuration for adaptive control parameters

**Returns**: `AdaptiveControlSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N) where N = entities subject to adaptive control

**Side Effects**: Adjusts control parameters adaptively based on population and ecology state

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Returns**: `std::string_view` literal `"adaptive_control"`

**Exceptions**: None

**Complexity**: O(1)

---

## FrameCommandBuffer

### queue_registry_mutation()

```cpp
void queue_registry_mutation(RegistryMutation mutation);
```

**Parameters**:
- `mutation`: `RegistryMutation` - Mutation operation to queue

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1) amortized

**Side Effects**: Queues a generic registry mutation for deferred application

---

### queue_destroy()

```cpp
void queue_destroy(entt::entity entity, DestroyCallback callback = {});
```

**Parameters**:
- `entity`: `entt::entity` - Entity to destroy
- `callback`: `DestroyCallback` - Optional callback invoked after destruction (default: empty)

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1) amortized

**Side Effects**: Queues entity destruction for deferred application

---

### queue_plant_spawn()

```cpp
void queue_plant_spawn(SpawnMaterializer materialize);
```

**Parameters**:
- `materialize`: `SpawnMaterializer` - Function that creates the plant entity components

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1) amortized

**Side Effects**: Queues a plant spawn for deferred application

---

### queue_creature_spawn()

```cpp
void queue_creature_spawn(SpawnMaterializer materialize);
```

**Parameters**:
- `materialize`: `SpawnMaterializer` - Function that creates the creature entity components

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1) amortized

**Side Effects**: Queues a creature spawn for deferred application

---

### apply()

```cpp
void apply(entt::registry& registry);
```

**Parameters**:
- `registry`: `entt::registry&` - Registry to apply all queued operations against

**Returns**: `void`

**Exceptions**: May propagate exceptions from queued operations

**Complexity**: O(N) where N = number of queued operations

**Side Effects**: Executes all queued mutations, destroys, and spawns against the registry

---

## SimulationWorld

### Accessors

```cpp
[[nodiscard]] Terrain& terrain() noexcept;
[[nodiscard]] SoilGrid& soil_grid() noexcept;
[[nodiscard]] SpatialIndex& plant_spatial_index() noexcept;
[[nodiscard]] SpatialIndex& creature_spatial_index() noexcept;
[[nodiscard]] TelemetrySystem& telemetry_system() noexcept;
[[nodiscard]] SpeciesIndexSystem& species_index_system() noexcept;
```

**Returns**: Mutable references to internal world subsystems

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Lifetime**: Valid for lifetime of `SimulationWorld`

---

## IPhysicsBackend

Interface declared in `sim/include/evolution/sim/physics/backend.h`.

### configure()

```cpp
virtual void configure(const Config& config) = 0;
```

**Parameters**:
- `config`: `const Config&` – cell size, solver iterations, Baumgarte factor, slop threshold

**Returns**: `void`

---

### sync_from_registry()

```cpp
virtual void sync_from_registry(entt::registry& registry) = 0;
```

**Parameters**:
- `registry`: `entt::registry&` – ECS storage providing physics components

**Returns**: `void`

**Complexity**: O(N) where N = registered bodies

---

### step()

```cpp
virtual void step(entt::registry& registry, double dt) = 0;
```

**Parameters**:
- `registry`: `entt::registry&` – ECS storage to mutate
- `dt`: `double` – timestep in seconds

**Returns**: `void`

**Complexity**: O(N + P)

---

### raycast()

```cpp
[[nodiscard]] virtual std::optional<ContactEvent>
raycast(const Vec3& origin, const Vec3& direction, double max_distance) const = 0;
```

**Parameters**:
- `origin`: `const Vec3&`
- `direction`: `const Vec3&` – normalized ray direction
- `max_distance`: `double` – maximum query distance

**Returns**: Closest hit if supported, otherwise `std::nullopt`

---

### contact_events()

```cpp
[[nodiscard]] virtual std::span<const ContactEvent> contact_events() const = 0;
```

**Returns**: Span of per-tick contact events (valid until next `step()`)

---

### stats()

```cpp
[[nodiscard]] virtual Stats stats() const = 0;
```

**Returns**: Aggregated diagnostics (body count, pair count, contact count, iterations)

---

## SimplePhysicsBackend

Declared in `sim/include/evolution/sim/physics/simple_backend.h`.

### Constructor

```cpp
explicit SimplePhysicsBackend(const SimplePhysicsConfig& config);
```

**Parameters**:
- `config`: `const SimplePhysicsConfig&` – gravity, ground height, and core solver settings

**Returns**: `SimplePhysicsBackend`

**Exceptions**: None

---

### set_gravity()

```cpp
void set_gravity(const Vec3& gravity) noexcept;
```

**Parameters**:
- `gravity`: `const Vec3&` – acceleration applied during force integration

**Returns**: `void`

---

### set_ground_height()

```cpp
void set_ground_height(double ground_y) noexcept;
```

**Parameters**:
- `ground_y`: `double` – world-space Y coordinate of the infinite plane

**Returns**: `void`

---

## Vec3

### Constructor (default)

```cpp
constexpr Vec3() = default;
```

**Parameters**: None

**Returns**: `Vec3` initialized to `{0.0, 0.0, 0.0}`

**Exceptions**: None

**Complexity**: O(1)

---

### Constructor (from components)

```cpp
constexpr Vec3(double x_, double y_, double z_);
```

**Parameters**:
- `x_`: `double` - X component
- `y_`: `double` - Y component
- `z_`: `double` - Z component

**Returns**: `Vec3` with specified components

**Exceptions**: None

**Complexity**: O(1)

---

### operator+=()

```cpp
Vec3& operator+=(const Vec3& rhs);
```

**Parameters**:
- `rhs`: `const Vec3&` - Right-hand operand

**Returns**: `Vec3&` - Reference to `*this` after modification

**Exceptions**: None

**Complexity**: O(1)

**Side Effects**: Adds `rhs` components to `*this`

---

### operator-=()

```cpp
Vec3& operator-=(const Vec3& rhs);
```

**Parameters**:
- `rhs`: `const Vec3&` - Right-hand operand

**Returns**: `Vec3&` - Reference to `*this` after modification

**Exceptions**: None

**Complexity**: O(1)

**Side Effects**: Subtracts `rhs` components from `*this`

---

### operator*=()

```cpp
Vec3& operator*=(double scalar);
```

**Parameters**:
- `scalar`: `double` - Scaling factor

**Returns**: `Vec3&` - Reference to `*this` after modification

**Exceptions**: None

**Complexity**: O(1)

**Side Effects**: Multiplies all components by `scalar`

---

### length_squared()

```cpp
[[nodiscard]] double length_squared() const;
```

**Parameters**: None

**Returns**: `double` - Squared Euclidean length (x² + y² + z²)

**Exceptions**: None

**Complexity**: O(1)

---

### length()

```cpp
[[nodiscard]] double length() const;
```

**Parameters**: None

**Returns**: `double` - Euclidean length (√(x² + y² + z²))

**Exceptions**: None

**Complexity**: O(1)

**Note**: Uses `std::sqrt()`, may be slower than `length_squared()`

---

### operator+() (free function)

```cpp
Vec3 operator+(Vec3 lhs, const Vec3& rhs);
```

**Parameters**:
- `lhs`: `Vec3` - Left-hand operand (copied)
- `rhs`: `const Vec3&` - Right-hand operand

**Returns**: `Vec3` - Component-wise sum

**Exceptions**: None

**Complexity**: O(1)

---

### operator-() (free function)

```cpp
Vec3 operator-(Vec3 lhs, const Vec3& rhs);
```

**Parameters**:
- `lhs`: `Vec3` - Left-hand operand (copied)
- `rhs`: `const Vec3&` - Right-hand operand

**Returns**: `Vec3` - Component-wise difference

**Exceptions**: None

**Complexity**: O(1)

---

### operator*() (vector × scalar)

```cpp
Vec3 operator*(Vec3 lhs, double scalar);
```

**Parameters**:
- `lhs`: `Vec3` - Vector operand (copied)
- `scalar`: `double` - Scaling factor

**Returns**: `Vec3` - Scaled vector

**Exceptions**: None

**Complexity**: O(1)

---

### operator*() (scalar × vector)

```cpp
Vec3 operator*(double scalar, Vec3 rhs);
```

**Parameters**:
- `scalar`: `double` - Scaling factor
- `rhs`: `Vec3` - Vector operand (copied)

**Returns**: `Vec3` - Scaled vector

**Exceptions**: None

**Complexity**: O(1)

---

## Component Access (EnTT Registry)

### get()

```cpp
template<typename Component>
Component& registry.get<Component>(entt::entity entity);
```

**Parameters**:
- `entity`: `entt::entity` - Entity identifier
  - Precondition: Entity must have `Component` attached

**Returns**: `Component&` - Reference to component

**Exceptions**: Throws if component not attached

**Complexity**: O(1)

---

### emplace()

```cpp
template<typename Component, typename... Args>
Component& registry.emplace<Component>(entt::entity entity, Args&&... args);
```

**Parameters**:
- `entity`: `entt::entity` - Entity identifier
- `args...`: `Args&&...` - Constructor arguments for component

**Returns**: `Component&` - Reference to newly created component

**Exceptions**: May throw `std::bad_alloc`

**Complexity**: O(1) amortized

**Side Effects**: Attaches component to entity (creates if not exists)

---

### view()

```cpp
template<typename... Component>
auto registry.view<Component...>();
```

**Parameters**: None (template parameters specify component types)

**Returns**: View object for iterating entities with specified components

**Exceptions**: None

**Complexity**: O(1) to create view, O(N) to iterate N entities

**Usage**:
```cpp
auto view = registry.view<TransformComponent, KinematicsComponent>();
view.each([](TransformComponent& transform, KinematicsComponent& kinematics) {
    // Process entities
});
```

---

## Terrain

### Constructor

```cpp
explicit Terrain(const TerrainConfig& config);
```

**Parameters**:
- `config`: `TerrainConfig` - Configuration for heightfield generation
  - `width_cells`: `int` - Grid width (default: 512)
  - `height_cells`: `int` - Grid height (default: 512)
  - `cell_size`: `double` - World-space cell size in meters (default: 1.0)
  - `elevation_scale`: `double` - Maximum height amplitude (default: 20.0)
  - `seed`: `unsigned int` - Noise seed (default: 1337)
  - `octaves`: `int` - Fractal noise octaves (default: 5)
  - `base_frequency`: `double` - Base frequency (default: 0.005)
  - `lacunarity`: `double` - Frequency multiplier (default: 2.0)
  - `gain`: `double` - Amplitude multiplier (default: 0.5)

**Returns**: `Terrain` instance

**Exceptions**: May throw `std::bad_alloc` if memory allocation fails

**Complexity**: O(W×H) where W×H = grid resolution

**Side Effects**: Generates heightfield samples from noise

---

### height()

```cpp
double height(double x, double z) const noexcept;
```

**Parameters**:
- `x`: `double` - World-space X coordinate in meters
- `z`: `double` - World-space Z coordinate in meters

**Returns**: `double` - Terrain elevation in meters

**Exceptions**: None (noexcept)

**Complexity**: O(1) - bilinear interpolation

**Warning**: Heights queried outside domain are clamped to edge values

---

### normal()

```cpp
Vec3 normal(double x, double z) const noexcept;
```

**Parameters**:
- `x`: `double` - World-space X coordinate
- `z`: `double` - World-space Z coordinate

**Returns**: `Vec3` - Unit-length surface normal vector

**Exceptions**: None (noexcept)

**Complexity**: O(1) - central differences

---

## SoilGrid

### Constructor

```cpp
explicit SoilGrid(const SoilConfig& config);
```

**Parameters**:
- `config`: `SoilConfig` - Grid configuration
  - `width_cells`: `int` - Grid width (default: 256)
  - `height_cells`: `int` - Grid height (default: 256)
  - `cell_size`: `double` - World-space cell size (default: 2.0)
  - `max_nutrient`: `float` - Upper bound per cell (default: 10.0)
  - `diffusion_rate`: `float` - Diffusion coefficient (default: 0.5)
  - `regeneration_rate`: `float` - Baseline regen per second (default: 0.05)
  - `baseline_nutrient`: `float` - Floor value (default: 4.0)

**Returns**: `SoilGrid` instance

**Exceptions**: May throw `std::bad_alloc`

**Complexity**: O(W×H) for grid allocation

---

### sample()

```cpp
float sample(double x, double z) const noexcept;
```

**Parameters**:
- `x`: `double` - World-space X coordinate in meters
- `z`: `double` - World-space Z coordinate in meters

**Returns**: `float` - Bilinearly interpolated nutrient value

**Exceptions**: None (noexcept)

**Complexity**: O(1)

---

### diffuse()

```cpp
void diffuse(double dt) noexcept;
```

**Parameters**:
- `dt`: `double` - Simulation timestep in seconds

**Returns**: `void`

**Exceptions**: None (noexcept)

**Complexity**: O(W×H) - five-point stencil

**Note**: Uses internal scratch buffer; conserves mass except for clamping

---

### regenerate()

```cpp
void regenerate(double dt) noexcept;
```

**Parameters**:
- `dt`: `double` - Simulation timestep in seconds

**Returns**: `void`

**Exceptions**: None (noexcept)

**Complexity**: O(W×H)

**Note**: Regenerates nutrients toward baseline value

---

## SoilVolume

### Constructor

```cpp
explicit SoilVolume(const SoilVolumeConfig& config);
```

**Parameters**:
- `config`: `SoilVolumeConfig` - Volume configuration
  - `width`: `int` - Grid width (default: 64)
  - `height`: `int` - Grid height (default: 16)
  - `depth`: `int` - Grid depth (default: 64)
  - `voxel_size`: `double` - World-space voxel size (default: 1.0)
  - `diffusion_rate`: `float` - Diffusion coefficient (default: 0.1)

**Returns**: `SoilVolume` instance

**Exceptions**: May throw `std::bad_alloc`

**Complexity**: O(W×H×D) for voxel allocation

---

### at()

```cpp
SoilVoxel& at(int x, int y, int z);
```

**Parameters**:
- `x`: `int` - X index in [0, width)
- `y`: `int` - Y index in [0, height)
- `z`: `int` - Z index in [0, depth)

**Returns**: `SoilVoxel&` - Mutable voxel reference

**Exceptions**: None

**Complexity**: O(1)

**Warning**: No bounds checking; invalid indices are undefined behavior

---

### sample()

```cpp
SoilVoxel sample(const Vec3& pos) const;
```

**Parameters**:
- `pos`: `Vec3` - World-space position in meters

**Returns**: `SoilVoxel` - Trilinearly interpolated voxel values

**Exceptions**: None

**Complexity**: O(1)

**Note**: Positions are clamped to volume bounds

---

### diffuse()

```cpp
void diffuse(double dt);
```

**Parameters**:
- `dt`: `double` - Simulation timestep in seconds

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(W×H×D) - 6-neighbor stencil

**Note**: Uses a scratch buffer to avoid read/write conflicts

---

### regenerate()

```cpp
void regenerate(double dt, const BiomeMap* biome_map, double climate_mult);
```

**Parameters**:
- `dt`: `double` - Simulation timestep in seconds
- `biome_map`: `BiomeMap*` - Optional biome map (nullable)
- `climate_mult`: `double` - Climate multiplier for regeneration rates

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(W×H×D)

**Note**: Regeneration applies to nitrogen only as a nutrient proxy

---

## EnvironmentBootstrapSystem

### Constructor

```cpp
explicit EnvironmentBootstrapSystem(const TerrainConfig& terrain_config, const SoilConfig& soil_config);
```

**Parameters**:
- `terrain_config`: `TerrainConfig` - Terrain generation parameters
- `soil_config`: `SoilConfig` - Soil grid parameters

**Returns**: `EnvironmentBootstrapSystem` instance

**Exceptions**: May propagate exceptions from terrain/soil construction

**Complexity**: O(W×H) for terrain + soil initialization

**Side Effects**: Creates terrain and soil grid, stores in `registry.ctx()`

**Note**: Runs once on first tick, then disables itself

---

## FeedingSystem

### Tuning struct

```cpp
struct Tuning {
    bool enable_debug{true};
    double debug_interval_s{1.0};
    double predation_damage_scale{1.0};
    double predation_conversion_efficiency_scale{1.0};
    double pursuit_timeout_scale{1.0};
    double attack_cooldown_scale{1.0};
};
```

**Fields**:
- `enable_debug`: `bool` - Enable debug logging (default: true)
- `debug_interval_s`: `double` - Seconds between debug log emissions (default: 1.0)
- `predation_damage_scale`: `double` - Multiplier for predation damage (default: 1.0)
- `predation_conversion_efficiency_scale`: `double` - Multiplier for energy conversion efficiency (default: 1.0)
- `pursuit_timeout_scale`: `double` - Multiplier for pursuit timeout duration (default: 1.0)
- `attack_cooldown_scale`: `double` - Multiplier for attack cooldown duration (default: 1.0)

---

### Constructor

```cpp
explicit FeedingSystem(const Tuning& tuning) noexcept;
```

**Parameters**:
- `tuning`: `const Tuning&` - Feeding behavior tuning parameters

**Returns**: `FeedingSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: May propagate exceptions from registry access

**Complexity**: O(H × P_avg + C × N) where H = herbivores, C = carnivores, N = prey candidates

**Side Effects**:
- Transfers energy from plants or prey to feeders based on diet
- Updates `MetabolismComponent::energy` (predator/prey) and `PlantComponent::energy`
- Marks plants dead if energy depleted
- Updates `CombatComponent` cooldown and target after successful predation

**Component Requirements**:
- Herbivore: `TransformComponent`, `MetabolismComponent`, `FeedingIntent`, `DietComponent`
- Carnivore: `TransformComponent`, `MetabolismComponent`, `FeedingIntent`, `DietComponent`, `CombatComponent` (optional for cooldown)
- Optional: `ActuationComponent` (attack gating for carnivores)
- Plant: `TransformComponent`, `PlantComponent`

---

## PlantGrowthSystem

### Constructor

```cpp
PlantGrowthSystem() = default;
```

**Parameters**: None

**Returns**: `PlantGrowthSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: May propagate exceptions from registry access

**Complexity**: O(N) where N = plant count

**Side Effects**: Increases plant energy based on soil nutrients

**Component Requirements**: `TransformComponent`, `PlantComponent`

---

## PlantSeedingSystem

### Constructor

```cpp
PlantSeedingSystem() = default;
```

**Parameters**: None

**Returns**: `PlantSeedingSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: May propagate exceptions from registry access

**Complexity**: O(N) with occasional spawns

**Side Effects**: Spawns new plants when parent conditions met

**Component Requirements**: `TransformComponent`, `PlantComponent`, `PlantSeedParams`

---

## PlantCleanupSystem

### Constructor

```cpp
PlantCleanupSystem() = default;
```

**Parameters**: None

**Returns**: `PlantCleanupSystem` instance

**Exceptions**: None

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: May propagate exceptions from registry access

**Complexity**: O(N) where N = dead plant count

**Side Effects**: Destroys dead plant entities after delay

**Component Requirements**: `PlantComponent`

---

## SoilSystem

### Constructor

```cpp
explicit SoilSystem(double diffusion_interval = 0.1) noexcept;
```

**Parameters**:
- `diffusion_interval`: `double` - Time between diffusion updates (default: 0.1s)

**Returns**: `SoilSystem` instance

**Exceptions**: None (noexcept)

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Tick-scoped simulation state

**Returns**: `void`

**Exceptions**: May propagate exceptions from registry access

**Complexity**: O(W×H) when diffusion runs (sub-sampled)

**Side Effects**: Updates soil nutrient diffusion and regeneration

**Service Requirements**: `SoilGrid` in `registry.ctx()`
---

## TelemetrySystem

### Construction

```cpp
explicit TelemetrySystem(TelemetryConfig config);
TelemetrySystem(const std::filesystem::path& output_dir,
                std::string_view run_id = "default");
```

**Parameters**:
- `config`: `TelemetryConfig` - SQLite telemetry profile, output path, sampling, snapshot, and flush configuration
- `output_dir`: `std::filesystem::path` - Output root for telemetry databases
- `run_id`: `std::string_view` - Identifier for the run

**Returns**: `TelemetrySystem` instance

**Exceptions**: Handles SQLite/filesystem setup failures according to `TelemetryConfig::fail_on_db_error`

**Complexity**: O(1)

---

### tick()

```cpp
void tick(SimulationContext& context);
```

**Parameters**:
- `context`: `SimulationContext&` - Registry access and timing metadata

**Returns**: `void`

**Exceptions**: None (errors are logged)

**Complexity**: O(S + E) where S = species count, E = entity count

**Side Effects**:
- Emits rollup snapshots on cadence
- Emits movement metrics
- Flushes buffered events when buffer size threshold is reached

---

### emit_event()

```cpp
bool emit_event(const TelemetryEvent& event, bool force_capture = false);
```

**Parameters**:
- `event`: `TelemetryEvent` - Event record to buffer
- `force_capture`: `bool` - If true, bypass sampling/targeting filters

**Returns**: `bool` - True when event is captured

**Exceptions**: None

**Complexity**: O(1) amortized

---

### flush()

```cpp
void flush();
```

**Parameters**: None

**Returns**: `void`

**Exceptions**: `std::filesystem::filesystem_error` on write failure

**Complexity**: O(N) where N = buffered events

---

### should_capture()

```cpp
[[nodiscard]] bool should_capture(entt::entity entity,
                                  SpeciesId species_id = 0,
                                  genetics::GenomeId genome_id = 0) const noexcept;
```

**Parameters**:
- `entity`: `entt::entity` - Entity identifier
- `species_id`: `SpeciesId` - Species identifier (optional)
- `genome_id`: `genetics::GenomeId` - Genome identifier (optional)

**Returns**: `bool` - True when entity matches targeting rules

**Exceptions**: None

**Complexity**: O(1)

---

### should_sample()

```cpp
[[nodiscard]] bool should_sample() const noexcept;
```

**Parameters**: None

**Returns**: `bool` - True when non-targeted sampling should occur

**Exceptions**: None

**Complexity**: O(1)

---

### flush()

```cpp
void flush();
```

**Parameters**: None

**Returns**: `void`

**Exceptions**: Handles SQLite commit failures according to `TelemetryConfig::fail_on_db_error`

**Complexity**: O(1)

---

## ReproductionSystem

### Constructor

```cpp
explicit ReproductionSystem(genetics::GenomeStorage& storage,
                            const genetics::ReproConfig& config,
                            std::uint64_t global_seed) noexcept;
```

**Parameters**:
- `storage`: `genetics::GenomeStorage&` - Reference to genome storage (must outlive system)
  - Precondition: Storage must outlive system instance
- `config`: `const genetics::ReproConfig&` - Reproduction configuration parameters
- `global_seed`: `std::uint64_t` - Global seed for deterministic operations

**Returns**: `ReproductionSystem` instance

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Warning**: Passing dangling storage reference results in undefined behavior

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Simulation context with registry and timing

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N × M) where N = eligible entities, M = candidates in radius

**Thread Safety**: Not thread-safe

**Side Effects**: Creates new offspring entities with mutated genomes

**Component Requirements**: `ReproductionComponent`, `GenomeHandleComponent`, `TransformComponent`, `MetabolismComponent`

**Note**: Only processes entities with ReproductionComponent and GenomeHandleComponent

**Warning**: Must run after MetabolismSystem to ensure energy thresholds accurate

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Parameters**: None

**Returns**: `std::string_view` - Literal name `"reproduction"`

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Thread-safe for concurrent reads

---

### set_asexual_fallback()

```cpp
void set_asexual_fallback(bool enabled) noexcept;
```

**Parameters**:
- `enabled`: `bool` - Whether asexual reproduction is allowed when no mate found

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Note**: Default is false (sexual reproduction only)

---

## SpeciesIndexSystem

### Constructor

```cpp
explicit SpeciesIndexSystem(genetics::GenomeStorage& storage,
                           const genetics::ReproConfig& config,
                           std::size_t target_species_count = 10,
                           double initial_threshold = 3.0,
                           double update_interval_s = 0.0,
                           bool verbose_logs = false) noexcept;
```

**Parameters**:
- `storage`: `genetics::GenomeStorage&` - Reference to genome storage (must outlive system)
  - Precondition: Storage must outlive system instance
- `config`: `const genetics::ReproConfig&` - Reproduction configuration for distance computation
- `target_species_count`: `std::size_t` - Target number of species to maintain (default: 10)
- `initial_threshold`: `double` - Initial compatibility distance threshold (default: 3.0)
- `update_interval_s`: `double` - Minimum seconds between species re-evaluation (default: 0.0, every tick)
- `verbose_logs`: `bool` - Enable verbose logging of species assignments (default: false)

**Returns**: `SpeciesIndexSystem` instance

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Note**: Threshold auto-adjusts to maintain target species count

**Warning**: Storage must outlive system

---

### tick()

```cpp
void tick(SimulationContext& context) override;
```

**Parameters**:
- `context`: `SimulationContext&` - Simulation context (unused but required by interface)

**Returns**: `void`

**Exceptions**: None

**Complexity**: O(N²) where N = genome count (distance matrix computation)

**Thread Safety**: Not thread-safe

**Side Effects**: Updates species assignments for all genomes

**Warning**: Expensive for large populations; consider running periodically

---

### name()

```cpp
[[nodiscard]] std::string_view name() const noexcept override;
```

**Parameters**: None

**Returns**: `std::string_view` - Literal name `"species_index"`

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Thread-safe for concurrent reads

---

### get_species()

```cpp
[[nodiscard]] SpeciesId get_species(genetics::GenomeId genome_id) const noexcept;
```

**Parameters**:
- `genome_id`: `genetics::GenomeId` - Genome identifier

**Returns**: `SpeciesId` - Species ID, or 0 if not found

**Exceptions**: None

**Complexity**: O(1) average

**Thread Safety**: Not thread-safe

**Note**: Returns 0 for unknown genomes

---

### species_count()

```cpp
[[nodiscard]] std::size_t species_count() const noexcept;
```

**Parameters**: None

**Returns**: `std::size_t` - Number of distinct species

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Note**: Updated after each tick() call

---

### threshold()

```cpp
[[nodiscard]] double threshold() const noexcept;
```

**Parameters**: None

**Returns**: `double` - Current compatibility threshold value

**Exceptions**: None

**Complexity**: O(1)

**Thread Safety**: Not thread-safe

**Note**: Auto-adjusted to maintain target species count

---

## SpeciesId

```cpp
using SpeciesId = std::uint32_t;
```

**Type**: Type alias for `std::uint32_t`

**Purpose**: Species identifier type used throughout the simulation

---

## SpeciesIndexContext

```cpp
struct SpeciesIndexContext {
    SpeciesIndexSystem* system{nullptr};
};
```

**Fields**:
- `system`: `SpeciesIndexSystem*` - Pointer to the species index system (default: nullptr)

**Purpose**: Registry context wrapper providing access to the species index system

---

## SimulationScenario

```cpp
struct SimulationScenario {
    EnvironmentConfig environment{};
    genetics::ReproConfig reproduction{};
    std::size_t initial_population{24};
    std::uint64_t genome_seed{2025};
    std::uint64_t reproduction_seed{0xBEEFu};
    bool enable_species_index{true};
    TelemetryConfig telemetry{};
};
```

**Purpose**: High-level configuration for running an evolution experiment

**Fields**:
- `environment`: `EnvironmentConfig` - Terrain/soil/plants configuration (default: {})
- `reproduction`: `genetics::ReproConfig` - Reproduction and mutation parameters (default: {})
- `initial_population`: `std::size_t` - Number of randomly generated creatures at start (default: 24)
- `genome_seed`: `std::uint64_t` - Seed for initial genome generation (default: 2025)
- `reproduction_seed`: `std::uint64_t` - Global reproduction system seed (default: 0xBEEFu)
- `enable_species_index`: `bool` - Run species clustering system (default: true)
- `telemetry`: `TelemetryConfig` - SQLite telemetry configuration

---

## setup_scenario()

```cpp
void setup_scenario(SimulationApp& app,
                    genetics::GenomeStorage& storage,
                    const SimulationScenario& scenario);
```

**Parameters**:
- `app`: `SimulationApp&` - Simulation application to configure
- `storage`: `genetics::GenomeStorage&` - Genome storage that outlives registered systems
  - Precondition: Storage must outlive registered systems
- `scenario`: `const SimulationScenario&` - Scenario configuration (environment + evolution settings)

**Returns**: `void`

**Exceptions**: May propagate exceptions from system construction or registration

**Complexity**: O(1) for system registration + O(N) for initial environment setup

**Side Effects**:
- Registers environment bootstrap systems
- Registers telemetry system if enabled
- Registers species index system if enabled
- Registers reproduction system

**Note**: Initializes the simulation app according to the supplied scenario

---

## seed_initial_population()

```cpp
void seed_initial_population(entt::registry& registry,
                             genetics::GenomeStorage& storage,
                             const SimulationScenario& scenario);
```

**Parameters**:
- `registry`: `entt::registry&` - Registry receiving the entities
- `storage`: `genetics::GenomeStorage&` - Genome storage used to create genomes
  - Precondition: Storage must remain valid for entity lifetimes
- `scenario`: `const SimulationScenario&` - Scenario configuration for spawn counts

**Returns**: `void`

**Exceptions**: May propagate exceptions from genome storage or registry operations

**Complexity**: O(N) where N = `scenario.initial_population`

**Side Effects**:
- Creates new entities in registry
- Generates random genomes using `scenario.genome_seed`
- Assigns initial components (Transform, Kinematics, Metabolism, etc.)

**Note**: Seeds an initial population of randomly generated genomes
