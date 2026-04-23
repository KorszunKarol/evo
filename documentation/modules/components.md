# Module: Components (ECS)

## Overview

The components module defines all Entity Component System (ECS) component types used throughout the simulation. Components are plain data structures that store entity state, following the composition-over-inheritance pattern via EnTT.

## Files

- `sim/include/evolution/sim/components.h`

---

## Component Types

---

### Spatial & Physics

#### TransformComponent

Stores the world-space position of an entity.

```cpp
struct TransformComponent {
    Vec3 position{0.0, 0.0, 0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `position` | `Vec3` | `{0.0, 0.0, 0.0}` | World-space position in meters |

**Data Contract**: Read by physics, rendering, spatial queries. Written by physics, movement, spawn systems.

---

#### KinematicsComponent

Velocity and force accumulation for Newtonian integration.

```cpp
struct KinematicsComponent {
    Vec3 linear_velocity{0.0, 0.0, 0.0};
    Vec3 accumulated_force{0.0, 0.0, 0.0};
    double inverse_mass{1.0};
    double linear_damping{0.05};
    double restitution{0.0};
    double friction{0.6};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `linear_velocity` | `Vec3` | `{0,0,0}` | Current velocity (m/s) |
| `accumulated_force` | `Vec3` | `{0,0,0}` | Forces this tick; reset after integration |
| `inverse_mass` | `double` | `1.0` | `0.0` = static; otherwise `1/mass` |
| `linear_damping` | `double` | `0.05` | Exponential velocity decay per second |
| `restitution` | `double` | `0.0` | Bounce coefficient `[0,1]` |
| `friction` | `double` | `0.6` | Surface friction coefficient |

**Data Contract**: Read by physics, collision systems. Written by physics (velocity, force reset), force-applying systems.

---

#### PhysicsMaterial

Per-collider material properties for collision response.

```cpp
struct PhysicsMaterial {
    double friction{0.6};
    double restitution{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `friction` | `double` | `0.6` | Combined via geometric mean during contact |
| `restitution` | `double` | `0.0` | Maximum of pair controls bounce |

---

#### CollisionFilter

Controls which colliders interact and whether they generate impulses.

```cpp
struct CollisionFilter {
    std::uint32_t category{0x1};
    std::uint32_t mask{0xFFFFFFFF};
    bool is_trigger{false};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `category` | `uint32_t` | `0x1` | Bitfield for this collider's layer |
| `mask` | `uint32_t` | `0xFFFFFFFF` | Bitmask of categories that interact |
| `is_trigger` | `bool` | `false` | If true, reports contacts but skips impulses |

---

#### ColliderComponent

Encapsulates shape, material, and filter data for collision detection. Uses a tagged union pattern — the `type` field indicates which shape sub-struct is active.

```cpp
enum class ShapeType { Sphere, Aabb, CapsuleY };

struct SphereCollider { double radius{0.5}; };
struct AabbCollider { Vec3 half_extents{0.5, 0.5, 0.5}; };
struct CapsuleYCollider { double radius{0.3}; double half_height{0.7}; };

struct ColliderComponent {
    ShapeType type{ShapeType::Sphere};
    Vec3 offset{0.0, 0.0, 0.0};
    PhysicsMaterial material{};
    CollisionFilter filter{};
    SphereCollider sphere{};
    AabbCollider aabb{};
    CapsuleYCollider capsule{};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `type` | `ShapeType` | `Sphere` | Which shape payload is active |
| `offset` | `Vec3` | `{0,0,0}` | Local offset from entity transform |
| `material` | `PhysicsMaterial` | `{0.6, 0.0}` | Surface properties for collision response |
| `filter` | `CollisionFilter` | `{0x1, 0xFFFFFFFF, false}` | Layer/trigger configuration |
| `sphere` | `SphereCollider` | `{0.5}` | Active when `type == Sphere` |
| `aabb` | `AabbCollider` | `{0.5, 0.5, 0.5}` | Active when `type == Aabb` |
| `capsule` | `CapsuleYCollider` | `{0.3, 0.7}` | Active when `type == CapsuleY` |

---

#### RigidbodyComponent

Flags that control how a body participates in physics resolution.

```cpp
struct RigidbodyComponent {
    bool is_static{false};
    bool is_kinematic{false};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `is_static` | `bool` | `false` | Body is immovable regardless of mass |
| `is_kinematic` | `bool` | `false` | Moved by script; no impulses from collisions |

---

### Plant & Environment

#### PlantComponent

Tracks the energetic state and lifecycle of a plant entity.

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

| Field | Type | Default | Description |
|---|---|---|---|
| `species_id` | `uint8_t` | `0` | Plant species identifier |
| `energy` | `double` | `10.0` | Current edible energy store |
| `max_energy` | `double` | `20.0` | Maximum energy capacity |
| `growth_rate` | `double` | `2.0` | Energy regenerated per second |
| `radius` | `double` | `0.6` | Edible/contact radius (m) |
| `seed_interval` | `double` | `20.0` | Seconds between seed attempts |
| `seed_timer` | `double` | `0.0` | Accumulates toward seeding |
| `time_since_depleted` | `double` | `0.0` | Time since energy hit zero |
| `cleanup_delay` | `double` | `10.0` | Delay before culling dead plant (s) |
| `alive` | `bool` | `true` | Fast filter for active plants |

**Data Contract**: Read by FeedingSystem, PlantGrowthSystem, PlantSeedingSystem, PlantCleanupSystem. Written by PlantGrowthSystem (energy), PlantSeedingSystem (energy, timer), FeedingSystem (energy, alive).

---

#### PlantSeedParams

Parameters controlling plant seed spawning behavior.

```cpp
struct PlantSeedParams {
    double seed_min_energy{12.0};
    double seed_cost{4.0};
    double seed_radius{6.0};
    double establish_probability{0.65};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `seed_min_energy` | `double` | `12.0` | Parent threshold to attempt seeding |
| `seed_cost` | `double` | `4.0` | Energy deducted from parent per seed |
| `seed_radius` | `double` | `6.0` | Max spawn distance from parent (m) |
| `establish_probability` | `double` | `0.65` | Chance a seed takes root `[0,1]` |

**Data Contract**: Read by PlantSeedingSystem. Written by spawn systems (initialization only). Immutable after creation.

---

#### ForageRadiusConfig

Global radius for plant foraging queries.

```cpp
struct ForageRadiusConfig {
    double radius{128.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `radius` | `double` | `128.0` | Spatial query radius for foraging (m) |

---

### Feeding & Diet

#### FeedingIntent

Declares that an entity attempts to feed from nearby food sources.

```cpp
struct FeedingIntent {
    bool request_eat{true};
    double reach{1.5};
    double rate{6.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `request_eat` | `bool` | `true` | Whether the entity wants to eat |
| `reach` | `double` | `1.5` | Maximum feeding distance (m) |
| `rate` | `double` | `6.0` | Maximum energy transfer per second |

**Data Contract**: Read by FeedingSystem. Written by brain systems, spawn systems.

---

#### HerbivoreTag

Empty tag marking entities that consume plants.

```cpp
struct HerbivoreTag {};
```

Used with `registry.view<HerbivoreTag, FeedingIntent>()` to filter herbivores in feeding queries.

---

#### CarnivoreTag

Empty tag marking entities that consume other creatures.

```cpp
struct CarnivoreTag {};
```

Used with `registry.view<CarnivoreTag, FeedingIntent, CombatComponent>()` to filter predators.

---

#### DietType / DietComponent

Enumerates and assigns an entity's feeding strategy.

```cpp
enum class DietType : std::uint8_t { Herbivore = 0, Carnivore = 1 };

struct DietComponent {
    DietType type{DietType::Herbivore};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `type` | `DietType` | `Herbivore` | Routes FeedingSystem to plant vs prey logic |

**Data Contract**: Read by FeedingSystem. Written by spawn systems. Immutable after creation.

---

#### CombatComponent

Tracks predator attack cooldowns, targeting, and damage output.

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

| Field | Type | Default | Description |
|---|---|---|---|
| `attack_cooldown` | `double` | `1.0` | Min seconds between attacks |
| `attack_timer` | `double` | `0.0` | Remaining cooldown (s) |
| `target` | `entt::entity` | `entt::null` | Current target entity |
| `damage_dealt` | `double` | `0.0` | Cumulative damage (telemetry) |
| `attack_power` | `double` | `12.0` | Damage per successful attack |
| `attack_reach` | `double` | `1.5` | Max attack distance (m) |
| `conversion_efficiency` | `double` | `0.65` | Fraction of damage converted to predator energy |

**Data Contract**: Read by FeedingSystem. Written by FeedingSystem (timer, target, damage_dealt).

---

### Metabolism & Lifecycle

#### MetabolismComponent

Tracks the energetic state and aging of a living entity.

```cpp
struct MetabolismComponent {
    double energy{100.0};
    double max_energy{100.0};
    double basal_rate{1.0};
    double max_age{0.0};
    double age{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `energy` | `double` | `100.0` | Current energy reserve |
| `max_energy` | `double` | `100.0` | Maximum energy capacity |
| `basal_rate` | `double` | `1.0` | Passive energy consumption per second |
| `max_age` | `double` | `0.0` | Maximum age before death (0 = unlimited) |
| `age` | `double` | `0.0` | Current age in seconds |

**Data Contract**: Read by metabolism, action, feeding systems. Written by metabolism system (energy, age), feeding systems (energy). Entity dies when `energy <= 0` or `age >= max_age` (if `max_age > 0`).

---

#### LifecycleComponent

Manages growth stages and maturation scaling for an entity.

```cpp
struct LifecycleComponent {
    double age{0.0};
    double base_max_energy{0.0};
    double energy_scale{1.0};
    double size_scale{1.0};
    double max_stage_age{60.0};
    std::uint32_t stage_index{0};
    bool reproduction_allowed{true};
    std::vector<double> gate_multipliers{};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `age` | `double` | `0.0` | Current lifecycle age (seconds) |
| `base_max_energy` | `double` | `0.0` | Reference max energy before scaling |
| `energy_scale` | `double` | `1.0` | Multiplier on max energy for current stage |
| `size_scale` | `double` | `1.0` | Multiplier on physical size for current stage |
| `max_stage_age` | `double` | `60.0` | Age threshold for stage transitions |
| `stage_index` | `uint32_t` | `0` | Current growth stage index |
| `reproduction_allowed` | `bool` | `true` | Whether entity can reproduce at current stage |
| `gate_multipliers` | `vector<double>` | `{}` | Per-stage scaling factors |

**Data Contract**: Read by lifecycle, reproduction, metabolism systems. Written by LifecycleSystem (age, stage_index, scales).

---

#### FitnessComponent

Accumulates deterministic fitness metrics for selection and reproduction.

```cpp
struct FitnessComponent {
    double age_seconds{0.0};
    double energy_int_accum{0.0};
    std::uint32_t offspring_count{0};
    double last_fitness{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `age_seconds` | `double` | `0.0` | Simulation age (s) |
| `energy_int_accum` | `double` | `0.0` | Time-integrated energy (energy·s) |
| `offspring_count` | `uint32_t` | `0` | Number of offspring produced |
| `last_fitness` | `double` | `0.0` | Computed scalar fitness score |

**Data Contract**: Read by species indexing, reproduction, selection, telemetry. Written by FitnessUpdateSystem (age, energy, score), reproduction systems (offspring_count).

---

### Perception & Senses

#### HeadingComponent

Stores the forward-facing direction of an entity.

```cpp
struct HeadingComponent {
    Vec3 forward{1.0, 0.0, 0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `forward` | `Vec3` | `{1,0,0}` | Unit forward direction vector |

**Data Contract**: Read by vision, movement, brain systems. Written by movement/steering systems.

---

#### VisionHitType

Enumeration of entity categories that a vision ray can intersect.

```cpp
enum class VisionHitType : std::uint8_t {
    Nothing = 0, Plant = 1, Herbivore = 2, Carnivore = 3, Terrain = 4,
};
```

---

#### VisionRaySample

Result of a single vision ray cast.

```cpp
struct VisionRaySample {
    double distance_normalized{1.0};
    VisionHitType hit_type{VisionHitType::Nothing};
    double hit_energy_fraction{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `distance_normalized` | `double` | `1.0` | Hit distance as fraction of max range `[0,1]` |
| `hit_type` | `VisionHitType` | `Nothing` | Category of the hit entity |
| `hit_energy_fraction` | `double` | `0.0` | Energy of hit entity as fraction of max `[0,1]` |

---

#### VisionComponent

Configuration for a creature's field of view and ray-cast parameters.

```cpp
struct VisionComponent {
    double fov_degrees{120.0};
    std::uint32_t num_rays{8};
    double max_range{15.0};
    double eye_height_offset{0.3};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `fov_degrees` | `double` | `120.0` | Horizontal field of view (degrees) |
| `num_rays` | `uint32_t` | `8` | Number of rays cast per update |
| `max_range` | `double` | `15.0` | Maximum ray distance (m) |
| `eye_height_offset` | `double` | `0.3` | Vertical offset of eye from entity origin (m) |

**Data Contract**: Read by VisionSystem. Written by spawn systems. Immutable after creation.

---

#### VisionResult

Stores the output of the most recent vision update.

```cpp
struct VisionResult {
    std::array<VisionRaySample, 64> rays{};
    std::array<double, 64 * 3> buffer{};
    std::uint32_t active_rays{0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `rays` | `array<VisionRaySample, 64>` | `{}` | Per-ray hit results |
| `buffer` | `array<double, 192>` | `{}` | Raw input buffer for brain consumption |
| `active_rays` | `uint32_t` | `0` | Number of valid rays populated |

**Data Contract**: Written by VisionSystem. Read by BrainInferenceSystem (as sensor input).

---

#### ContactSenseComponent

Aggregated contact information from physics collisions.

```cpp
struct ContactSenseComponent {
    std::uint32_t contact_count{0};
    Vec3 contact_normal_sum{0.0, 0.0, 0.0};
    double contact_force_magnitude{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `contact_count` | `uint32_t` | `0` | Number of active contacts |
| `contact_normal_sum` | `Vec3` | `{0,0,0}` | Sum of contact normals (un-normalized) |
| `contact_force_magnitude` | `double` | `0.0` | Total contact force magnitude |

**Data Contract**: Written by physics/contact systems. Read by brain systems (as sensor input).

---

#### ThreatComponent

Records the most recent perceived threat to an entity.

```cpp
struct ThreatComponent {
    entt::entity attacker_entity{entt::null};
    Vec3 threat_direction{0.0, 0.0, 0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `attacker_entity` | `entt::entity` | `entt::null` | Entity that posed the threat |
| `threat_direction` | `Vec3` | `{0,0,0}` | Direction from entity to threat source |

**Data Contract**: Written by combat/threat-detection systems. Read by brain/flee systems.

---

#### PursuitComponent

Tracks active chase behavior toward a target entity.

```cpp
struct PursuitComponent {
    entt::entity target_entity{entt::null};
    double pursuit_time{0.0};
    double max_pursuit_time{5.0};
    double engage_distance{64.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `target_entity` | `entt::entity` | `entt::null` | Entity being pursued |
| `pursuit_time` | `double` | `0.0` | Time spent in current pursuit (s) |
| `max_pursuit_time` | `double` | `5.0` | Give-up threshold (s) |
| `engage_distance` | `double` | `64.0` | Squared distance to start pursuit (m²) |

**Data Contract**: Read by pursuit/steering systems. Written by pursuit system (target, time).

---

#### MemoryComponent

Short-term memory of recent events for decision-making.

```cpp
struct MemoryComponent {
    double last_feed_bearing{0.0};
    std::uint32_t ticks_since_feed{0};
    double last_threat_bearing{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `last_feed_bearing` | `double` | `0.0` | Compass bearing to last food source (rad) |
| `ticks_since_feed` | `uint32_t` | `0` | Ticks since last successful feeding |
| `last_threat_bearing` | `double` | `0.0` | Compass bearing to last threat (rad) |

**Data Contract**: Written by feeding, threat-detection systems. Read by brain systems.

---

### Health & Combat

#### HealthComponent

Tracks entity health points and regeneration.

```cpp
struct HealthComponent {
    double health{100.0};
    double max_health{100.0};
    double regen_rate{0.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `health` | `double` | `100.0` | Current hit points |
| `max_health` | `double` | `100.0` | Maximum hit points |
| `regen_rate` | `double` | `0.0` | HP regenerated per second |

**Data Contract**: Read by combat, death systems. Written by combat system (damage), metabolism system (regen).

---

### Brain & Actuation

#### BrainComponent

Runtime metadata for the neural controller attached to an entity.

```cpp
struct BrainComponent {
    enum class Kind : std::uint8_t { MLP, NEAT };
    Kind kind{Kind::MLP};
    std::uint32_t input_count{0};
    std::uint32_t output_count{0};
    double update_interval{0.1};
    double accumulator{0.0};
    std::uint32_t storage_index{std::numeric_limits<std::uint32_t>::max()};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `kind` | `Kind` | `MLP` | Inference backend (MLP or NEAT) |
| `input_count` | `uint32_t` | `0` | Number of sensor inputs |
| `output_count` | `uint32_t` | `0` | Number of actuator outputs |
| `update_interval` | `double` | `0.1` | Target time between inferences (s) |
| `accumulator` | `double` | `0.0` | Time since last inference (s) |
| `storage_index` | `uint32_t` | `max()` | Index into backend storage buffers |

**Data Contract**: Read by BrainInferenceSystem. Written by spawn systems (kind, counts), BrainInferenceSystem (accumulator).

---

#### ActuationComponent

Pending actuation commands produced by neural controllers.

```cpp
struct ActuationComponent {
    double impulse_x{0.0};
    double impulse_z{0.0};
    bool jump{false};
    bool eat{false};
    bool attack{false};
    int update_skip{0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `impulse_x` | `double` | `0.0` | Planar impulse along X (N·s) |
| `impulse_z` | `double` | `0.0` | Planar impulse along Z (N·s) |
| `jump` | `bool` | `false` | Jump impulse request |
| `eat` | `bool` | `false` | Feeding request |
| `attack` | `bool` | `false` | Attack request (carnivores) |
| `update_skip` | `int` | `0` | Brain-controlled update throttle |

**Data Contract**: Written by BrainInferenceSystem. Read by MotorSystem. Reset by MotorSystem after applying.

---

### Genetics & Identity

#### GenomeHandleComponent

Associates an entity with a genome stored in external storage.

```cpp
struct GenomeHandleComponent {
    std::uint64_t id{0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `id` | `uint64_t` | `0` | Genome lookup key (`0` = invalid/uninitialized) |

**Data Contract**: Read by genome, reproduction, evolution systems. Written by spawn, reproduction systems.

---

#### NameComponent

Optional human-readable name for debug visualization.

```cpp
struct NameComponent {
    std::string value;
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `value` | `std::string` | `""` | UTF-8 debug label |

**Data Contract**: Read by debug, logging, visualization systems. Written by spawn, debug tools. Optional — entities can exist without this component.

---

### Reproduction

#### ReproductionComponent

Reproduction policy, cooldown state, and density-dependent controls.

```cpp
struct ReproductionComponent {
    double cooldown{5.0};
    double timer{0.0};
    double mate_radius{3.0};
    double energy_threshold{120.0};
    double density_sensitivity{0.8};
    double ideal_local_density{6.0};
    double density_query_radius{4.0};
    double critical_density_pressure{3.0};
};
```

| Field | Type | Default | Description |
|---|---|---|---|
| `cooldown` | `double` | `5.0` | Min time between attempts (s) |
| `timer` | `double` | `0.0` | Time remaining before allowed (s) |
| `mate_radius` | `double` | `3.0` | Spatial query radius for mates (m) |
| `energy_threshold` | `double` | `120.0` | Min energy required to reproduce |
| `density_sensitivity` | `double` | `0.8` | How much local density suppresses reproduction |
| `ideal_local_density` | `double` | `6.0` | Target neighbor count for density regulation |
| `density_query_radius` | `double` | `4.0` | Radius for local density queries (m) |
| `critical_density_pressure` | `double` | `3.0` | Density multiplier at which reproduction is fully suppressed |

**Data Contract**: Read by ReproductionSystem. Written by spawn systems (initialization), ReproductionSystem (timer).

---

## Component Relationships

### Required Combinations

| Archetype | Components |
|---|---|
| **Physics Entity** | `TransformComponent` + `KinematicsComponent` |
| **Collidable Entity** | Physics Entity + `ColliderComponent` + `RigidbodyComponent` |
| **Plant Entity** | `TransformComponent` + `PlantComponent` + `ColliderComponent` |
| **Living Creature** | `TransformComponent` + `KinematicsComponent` + `MetabolismComponent` + `GenomeHandleComponent` |
| **Evolving Creature** | Living Creature + `FitnessComponent` |
| **Herbivore** | Living Creature + `FeedingIntent` + `DietComponent` + `HerbivoreTag` |
| **Carnivore** | Living Creature + `FeedingIntent` + `DietComponent` + `CombatComponent` + `CarnivoreTag` |
| **Perceiving Creature** | Living Creature + `VisionComponent` + `VisionResult` + `HeadingComponent` |
| **Brain-Driven Creature** | Living Creature + `BrainComponent` + `ActuationComponent` |
| **Reproducing Creature** | Living Creature + `ReproductionComponent` |
| **Named Entity** | Any + `NameComponent` (optional) |

### Component Dependencies

- **No hard dependencies**: Components are independent data structs.
- **Logical dependencies**: Systems query multiple components via `registry.view<C1, C2, ...>()`.
- **Optional components**: Entities may have a subset of components.

---

## Related Documentation

- [Core Simulation Module](./core_simulation.md) — How components are stored
- [Physics System Module](./physics_system.md) — Component usage in physics
- [Environment Module](./environment.md) — Plant and feeding component usage
- [Math Types](./math_types.md) — Vec3 type used by components
