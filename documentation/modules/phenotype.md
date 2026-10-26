# Module: Phenotype Builder

## Overview

The phenotype builder transforms serialized genomes into runnable ECS entities. It materializes the physical, metabolic, behavioral, ecological, feeding-experience, lifecycle, reproduction, and lineage-facing components required by the runtime, then computes derived traits via the `DerivedTraits` system.

## Files

- `sim/include/evolution/genetics/phenotype_builder.h`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/include/evolution/genetics/derived_traits.h`
- `sim/src/genetics/derived_traits.cpp`

## Classes

### PhenotypeBuilder

**Purpose**: Stateless helper that builds ECS entities from genomes.

**Responsibilities**:
- Read genome data from storage (with optional cached traits)
- Create/update ECS components
- Compute derived traits (mass, basal_rate, brain_cost, trait_latent)
- Apply EvolutionTuning overrides when a SimulationWorld is provided
- Determine diet (Herbivore/Carnivore) from genome or tuning
- Validate phenotype constraints

**Public API**:

```cpp
class PhenotypeBuilder {
public:
    static PhenotypeBuildResult build(GenomeId id,
                                      entt::registry& registry,
                                      entt::entity entity,
                                      const GenomeStorage& storage,
                                      const evolution::sim::SimulationWorld* world = nullptr) noexcept;
};
```

**Parameters**:

- `build(id, registry, entity, storage, world)`:
  - **Input**:
    - `id`: Genome identifier to instantiate
    - `registry`: Destination ECS registry
    - `entity`: Target entity handle (must be valid)
    - `storage`: Source genome storage
    - `world`: Optional SimulationWorld providing EvolutionTuning overrides
  - **Returns**: `PhenotypeBuildResult` with success flag, error message, and derived traits
  - **Complexity**: O(C + W) where C = component writes, W = brain weight count
  - **Side Effects**: Creates/overrides components on entity

**EvolutionTuning Integration**:

When `world` is provided, the builder reads `world->evolution_tuning()` for:

| Field | Effect |
|---|---|
| `basal_rate_scale` | Multiplied into `MetabolismComponent.basal_rate` |
| `max_age_seconds` | Sets `MetabolismComponent.max_age` (when > 0) |
| `starting_energy_fraction` | Sets initial energy as fraction of max_energy |
| `heritable_diet` | When true, diet is determined by genome `mass_density` (> 575 = Carnivore); when false, diet is random (ID-based) |

**Component Creation**:

The builder creates the following components:

1. **TransformComponent**: Position initialized to `{0, 0, 0}` (caller should set spawn location)

2. **KinematicsComponent**:
   - `inverse_mass`: `1.0 / mass` (0.0 if mass negligible)
   - `linear_velocity`: `{0, 0, 0}`
   - `accumulated_force`: `{0, 0, 0}`
   - `linear_damping`: `0.18`
   - `restitution`: `0.05`
   - `friction`: `0.6`

3. **ColliderComponent**:
   - `type`: From genome body shape
   - `sphere`: Radius from body size.x (if Sphere, min 0.1)
   - `capsule`: Radius and half_height from body size (if CapsuleY, min 0.1)
   - `aabb`: Half extents from body size (if Box, min 0.1)
   - `material.friction`: `0.8`
   - `material.restitution`: `0.05`

   Body extents are in metres. Founder ranges are authored at
   `kBodyLengthScale` (0.4, `genome_types.h`) of the original ranges, so most
   founders stand roughly 0.5-1 m tall. `ComputeMass` divides volume by
   `kBodyLengthScale^3` and species body distance divides by `kBodyLengthScale`,
   so mass, every mass-derived trait and clustering are unchanged by the scale.

4. **RigidbodyComponent**: Default-constructed

5. **MetabolismComponent**:
   - `max_energy`: `max(50.0, mass * 140.0)`, then scaled by lifecycle `energy_scale`
   - `energy`: `max_energy * starting_energy_fraction` (1.0 if no world)
   - `basal_rate`: `max(0.05, traits.basal_rate)`, then multiplied by `basal_rate_scale`.
     The derived basal rate already includes bounded neural maintenance; `brain_cost`
     remains an exposed component of that rate and is not charged a second time.
   - `max_age`: Set from `tuning->max_age_seconds` when > 0

6. **FeedingIntent**:
   - `request_eat`: `false`; `MotorSystem` refreshes current brain intent every tick
   - `reach`: Clamped `[1.0, 3.0]`, derived from mass and trait_latent
   - `rate`: Clamped `[2.0, 14.0]`, derived from mass and trait_latent

7. **EcologicalTraitComponent** + **EcologySignatureComponent** + **EcologicalFitnessLedgerComponent** + **FeedingExperienceComponent**:
   - `EcologicalTraitComponent`: Derived from mass, latent morphology/color traits, density, and brain/module complexity.
   - Useful traits carry costs through basal metabolism or movement efficiency tradeoffs.
   - `EcologySignatureComponent`: Default-constructed passive observation buffer for resource use, damage, biome time, access, and competition.
   - `EcologicalFitnessLedgerComponent`: Default-constructed observational evidence for ecological selection.
   - `FeedingExperienceComponent`: Default-constructed authoritative successful-feed history for reproduction, brain inputs, export, and telemetry.

8. **BrainComponent**:
   - `kind`: MLP or NEAT (from genome)
   - `input_count`: From genome brain definition, then expanded to minimum required sensor count
   - `output_count`: From genome brain definition, minimum 5
   - `update_interval`: `1.0 / update_rate_hz` (from genome)
   - `accumulator`: `0.0`

9. **ActuationComponent**: Default-constructed

10. **GenomeHandleComponent**: Contains genome ID

11. **VisionComponent**:
    - `fov_degrees`: Clamped `[70.0, 170.0]`, derived from trait_latent
    - `num_rays`: Clamped `[8, 16]`, derived from trait_latent; then clamped to fit brain input budget
    - `max_range`: Clamped `[8.0, 20.0]`, derived from trait_latent
    - `eye_height_offset`: Clamped `[0.2, 1.2]`, derived from mass

12. **VisionResult**: Default-constructed (stores raycast results at runtime)

13. **HeadingComponent**: Default-constructed (from genome heading)

14. **ContactSenseComponent**: Default-constructed (initialized empty)

15. **ReproductionComponent**:
    - `cooldown`: `max(3.0, mass * 1.0)`
    - `timer`: Set to cooldown (or infinity if reproduction not allowed by lifecycle)
    - No stored offspring-energy field: a successful reproduction event atomically debits the parents' usable metabolic energy while preserving their survival reserves
    - `mate_radius`: Clamped `[2.0, 8.0]`, derived from mass and trait_latent
    - `energy_threshold`: Legacy compatibility value `max(60.0, mass * 40.0)`; it does not price offspring
    - `density_sensitivity`: Clamped `[0.1, 2.0]`, from trait_latent
    - `ideal_local_density`: Clamped `[2.0, 20.0]`, from trait_latent and mass
    - `density_query_radius`: Clamped `[2.0, 8.0]`, from trait_latent and mass
    - `critical_density_pressure`: `3.0`

16. **HealthComponent**:
    - `max_health`: `max(40.0, mass * 80.0)`
    - `health`: Set to `max_health`
    - `regen_rate`: `0.0`

17. **LifecycleComponent** (initialized from genome life stage table):
    - `age`: `0.0`
    - `base_max_energy`: From metabolism max_energy (pre-lifecycle scaling)
    - `energy_scale`: From first life stage entry (default `1.0`)
    - `size_scale`: From first life stage entry (default `1.0`)
    - `max_stage_age`: From last life stage age + 10 (min `60.0`)
    - `stage_index`: `0`
    - `reproduction_allowed`: From first life stage entry (default `true`)
    - `gate_multipliers`: From first life stage gate_multipliers (fallback `{1.0}` if empty)

18. **MemoryComponent**: Default-constructed (initialized empty)

19. **FitnessComponent**:
    - `age_seconds`: `0.0`
    - `energy_int_accum`: `0.0`
    - `offspring_count`: `0`
    - `last_fitness`: `0.0`

20. **DietComponent** + diet tag:
    - If carnivore: `DietType::Carnivore` + `CarnivoreTag` + `CombatComponent` + `PursuitComponent`
    - If herbivore: `DietType::Herbivore` + `HerbivoreTag`
    - Diet determination: When `heritable_diet` is true, `mass_density > 575` → Carnivore; otherwise random (ID-based)

21. **CombatComponent** (carnivores only):
    - `attack_cooldown`: Clamped `[0.2, 1.5]`, derived from trait_latent
    - `attack_timer`: `0.0`
    - `attack_power`: Clamped `[15.0, 120.0]`, derived from mass and trait_latent
    - `attack_reach`: Clamped `[1.5, 5.0]`, derived from trait_latent and mass
    - `conversion_efficiency`: Clamped `[0.35, 0.9]`, derived from trait_latent

22. **PursuitComponent** (carnivores only): Default-constructed

**Validation**:

- Body size bounds: Clamped to `[0.1, 10.0]` meters (via collider configure)
- Mass density: Clamped to `[50.0, 2000.0]` kg/m³ (in ComputeMass)
- Brain input/output counts: Expanded to minimum required sensor/action counts
- Component count: Ensures all required components present

**Error Handling**:

- Missing genome: Returns `{ok: false, msg: "Genome not found in storage"}`
- Registry errors: Propagated (EnTT exceptions)

### DerivedTraits

**Purpose**: Compute derived properties from genome data.

**Structure**:

```cpp
struct DerivedTraits {
    double mass{1.0};
    double basal_rate{1.0};
    double brain_cost{0.0};
    double brain_params{0.0};
    std::size_t module_count{1};
    std::array<double, 8> trait_latent{0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
};
```

**Computation**:

- **Mass**: `max(0.5, clamp(density, 50, 2000) * volume * 0.001)`
  - Sphere: `(4/3) * pi * radius^3`
  - CapsuleY: `pi * radius^2 * (2*half_height) + (4/3)*pi*radius^3`
  - Box: `8 * half_extents.x * half_extents.y * half_extents.z`

- **Body Maintenance**: `max(0.1, 0.025 * mass^0.75)`
- **Neural Maintenance**: `min(brain_cost * 0.5, body_maintenance * 0.5)`
- **Basal Rate**: `body_maintenance + neural_maintenance`

- **Brain Cost**: Sum of module costs + gating cost (x0.25) + preference cost (x0.1)
  - MLP: `weight_count * 0.0006 + bias_count * 0.0003`, scaled by `update_rate_hz / 5.0`
  - NEAT: `edge_count * 0.0008 + recurrent_count * 0.0005`, scaled by `update_rate_hz / 5.0`

- **Trait Latent**: 8-element embedding from body morphology, color, brain params, and module count
  - `[0]`: Normalised primary body size [-1, 1]
  - `[1]`: Normalised secondary body size [-1, 1]
  - `[2]`: Normalised mass density [-1, 1]
  - `[3-5]`: Normalised body color RGB [-1, 1]
  - `[6]`: Brain complexity proxy (tanh of log brain_params)
  - `[7]`: Module count proxy (tanh of module count)

**Public API**:

```cpp
namespace evolution::genetics {

DerivedTraits ComputeDerivedTraits(const evolution::genome::Genome& genome) noexcept;
DerivedTraits ComputeDerivedTraits(const evolution::genome::GenomeT& genome) noexcept;

}
```

## Data Contracts

### PhenotypeBuilder ↔ ECS Registry

**Contract**: Builder mutates registry to create components.

**Data Flow**:
- Input: Genome ID, entity handle, optional SimulationWorld
- Output: 22+ components attached to entity

**Guarantees**:
- All required components created (or error returned)
- Component values deterministic (same genome → same components)
- Existing components overridden via `emplace_or_replace` (no partial updates)

### PhenotypeBuilder ↔ GenomeStorage

**Contract**: Builder reads genomes from storage.

**Data Flow**:
- `storage.get(id)` → `const Genome*`
- Builder reads genome fields to populate components
- If genome has `cached` traits, uses cache instead of recomputing

**Guarantees**:
- Genome pointer valid during build
- Storage not mutated during build

### PhenotypeBuilder ↔ SimulationWorld

**Contract**: Optional world parameter provides tuning overrides.

**Data Flow**:
- `world->evolution_tuning()` → basal_rate_scale, max_age_seconds, starting_energy_fraction, heritable_diet
- Builder applies overrides after initial component configuration

**Guarantees**:
- World pointer nullable (null = no overrides applied)
- Tuning values applied deterministically

## Usage Pattern

```cpp
GenomeStorage storage;
GenomeId genome_id = storage.create_random(12345);

entt::entity entity = registry.create();
auto result = genetics::PhenotypeBuilder::build(
    genome_id, registry, entity, storage, &world);

if (!result.ok) {
    spdlog::error("Build failed: {}", result.msg);
    registry.destroy(entity);
} else {
    auto& transform = registry.get<sim::TransformComponent>(entity);
    transform.position = {10.0, 5.0, 0.0};

    spdlog::info("Built phenotype: mass={}, basal_rate={}",
                 result.traits.mass, result.traits.basal_rate);
}
```

## Performance Considerations

- **Component Creation**: O(C) where C = component count (~20 components)
- **Trait Computation**: O(1) for body, O(W) for brain (W = weight/connection count), O(M) for modules
- **Memory**: Minimal (stateless builder, temporary trait structs)

## Extension Points

### Adding New Components

1. Read genome field in `PhenotypeBuilder::build()`
2. Create component via `registry.emplace_or_replace<NewComponent>(entity, ...)`
3. Update `PhenotypeBuildResult` if trait needed

### Custom Trait Formulas

1. Modify `ComputeDerivedTraits()` in `derived_traits.cpp`
2. Update `DerivedTraits` struct in `genome_types.h` if new fields needed
3. Ensure determinism (no random values in trait computation)

## Related Documentation

- [Genome Module](./genome.md) - Genome storage and operations
- [Components Module](./components.md) - ECS component definitions
- [Data Contracts](../data-contracts/genetics.md) - Inter-module data flow
