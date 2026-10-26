# Evolution Sim Mechanism Map

Status: updated on 2026-07-21 from branch `work/sim` after the autonomous
ecosystem stock-flow redesign. The current workspace behavior is the source of
truth; validation evidence remains provisional until the held-out closure matrix
is complete.

This file maps the mechanisms that are currently implemented in the simulation. It is intentionally about working mechanisms, not the future product vision. "Working" here means the mechanism exists in the code path and is wired into scenarios, tests, telemetry, or recent validation. It does not mean the project has already achieved robust open-ended evolution.

## Read This First

| Area | Honest status |
|---|---|
| Deterministic staged sim core | Strong. Fixed tick, ordered phases, deferred command barriers, deterministic replay checks. |
| Terrain, soil, plants, feeding, metabolism | Audited EU/NU stock-flow loop. Light creates plant EU; soil N and water constrain it; feeding is plant → gut → reserve. |
| Patch ecology and food-gradient sensing | Derived from actual plant energy. Patch histories are cues; there is no second edible biomass or live seed-bank authority. |
| Brains and behavior | MLP, NEAT, and EvoRnn are wired. The default closure path is `input_only`, with no hidden foraging steering. |
| Hunger/eat brain contract | Recently fixed in the dirty worktree: raw neural eat now rises with hunger in focused tests and live telemetry. |
| Reproduction and mutation | Atomic parent-funded reproduction at a viable encounter, realized-child affordability reconciliation, deterministic mutation/lineage telemetry. Density and asexual controls are default-off. |
| Species dynamics | Implemented as genome clustering, but not yet proof of deep speciation ecology. |
| Ecological selection | Implemented and telemetry-visible; default Shadow mode is observational and cannot shape closure. |
| Product viewer | Out of scope for this worktree. The sim API boundary exists, but this file mainly covers the C++ sim. |
| Open-ended evolution | Not proven. The parts are there; the hard evidence is still short-run and mechanism-level. |

## System Boundary

```mermaid
flowchart TD
    Godot[Godot frontend and product shell] --> GDExt[GDExtension bridge]
    GDExt --> API[sim_api facade]
    API --> App[SimulationApp]
    App --> Scheduler[13-phase Scheduler]
    App --> World[SimulationWorld service facade]
    App --> Registry[EnTT registry]
    Scheduler --> Systems[Simulation systems]
    World --> Services[Terrain, soil, biome, water, patch grid, memory, telemetry, population state]
    Registry --> Components[ECS components]
    Systems --> Registry
    Systems --> World
    Systems --> Commands[FrameCommandBuffer]
    Commands --> Registry
```

Rules that matter:

- Product/frontends use `sim_api`, snapshots, stable IDs, and commands.
- Simulation systems use `SimulationContext` and `SimulationWorld`.
- EnTT mutations that create/destroy entities are deferred through `FrameCommandBuffer`.
- Telemetry and rendering are not supposed to affect scientific simulation outcomes.

Key files:

- `sim/src/simulation_app.cpp`
- `sim/src/scheduler.cpp`
- `sim/include/evolution/sim/simulation_context.h`
- `sim/include/evolution/sim/simulation_world.h`
- `sim/include/evolution/sim/frame_command_buffer.h`
- `sim/src/sim_api/*`

## Tick Pipeline

Current scenario setup registers systems into a fixed 13-phase pipeline.

```mermaid
flowchart LR
    A[Bootstrap] --> B[WorldUpdate]
    B --> C[ResolveWorld]
    C --> D[CommitWorld]
    D --> E[RefreshDerivedState]
    E --> F[Decide]
    F --> G[ResolveEcology]
    G --> H[CommitEcology]
    H --> I[Physics]
    I --> J[RefreshPopulationState]
    J --> K[ResolvePopulationControl]
    K --> L[CommitPopulationControl]
    L --> M[Accounting]
```

```mermaid
flowchart TD
    WorldUpdate[WorldUpdate<br/>Soil, ecological memory, soil water, patch resources, plant growth]
    ResolveWorld[ResolveWorld<br/>Plant seeding, plant cleanup]
    Refresh[RefreshDerivedState<br/>Spatial indexes, hot frame tables, vision]
    Decide[Decide<br/>Lifecycle, brain inference]
    ResolveEco[ResolveEcology<br/>Motor, feeding, hydration, metabolism, reproduction]
    CommitEco[CommitEcology<br/>Patch impact resolve]
    Physics[Physics<br/>Deterministic CPU backend]
    PopSnap[RefreshPopulationState<br/>Population snapshot]
    PopControl[ResolvePopulationControl<br/>Rescue and cull]
    Accounting[Accounting<br/>Derived state, species, fitness, selection, stats, adaptive control, telemetry]

    WorldUpdate --> ResolveWorld
    ResolveWorld -->|CommitWorld flush| Refresh
    Refresh --> Decide
    Decide --> ResolveEco
    ResolveEco -->|CommitEcology flush| CommitEco
    CommitEco --> Physics
    Physics --> PopSnap
    PopSnap --> PopControl
    PopControl -->|CommitPopulationControl flush| Accounting
    Accounting -->|final command flush| WorldUpdate
```

Current registered systems from `sim/src/scenario.cpp`:

| Phase | Systems |
|---|---|
| `Bootstrap` | opening `EnergyAccountingSystem` pass |
| `WorldUpdate` | `SoilSystem`, optional `EcologicalMemorySystem`, optional `SoilWaterSystem`, optional `PatchResourceSystem`, `PlantGrowthSystem` |
| `ResolveWorld` | `PlantSeedingSystem`, `PlantCleanupSystem` |
| `RefreshDerivedState` | `DerivedStateRefreshSystem`, `VisionSystem` |
| `Decide` | `LifecycleUpdateSystem`, `BrainInferenceSystem` |
| `ResolveEcology` | `MotorSystem`, `FeedingSystem`, `DigestionSystem`, optional `HydrationSystem`, `MetabolismSystem`, `ReproductionSystem` |
| `CommitEcology` | optional `PatchImpactResolveSystem` |
| `Physics` | `PhysicsSystem` with `SimplePhysicsBackend` |
| `RefreshPopulationState` | optional `PopulationSystem` in snapshot mode |
| `ResolvePopulationControl` | optional `PopulationSystem` in control mode |
| `Accounting` | closing `EnergyAccountingSystem` pass, `DerivedStateRefreshSystem`, optional `SpeciesIndexSystem`, `FitnessUpdateSystem`, `EvolutionPressureSystem`, `StatsSystem`, optional default-disabled `AdaptiveControlSystem`, optional `TelemetrySystem` |

## Core Runtime Mechanisms

### Deterministic execution

- Fixed `dt` advances simulation time.
- Systems execute by phase, then registration order.
- Most structural mutation goes through `FrameCommandBuffer`.
- RNG is seed-derived for genomes, reproduction, plant seeding, and population rescue paths.
- Patch impacts are sorted before application to avoid queue-order dependence.

### ECS state

The active creature phenotype is not just a transform and brain. `PhenotypeBuilder` materializes many components from a genome:

- physical state: `TransformComponent`, `KinematicsComponent`, `ColliderComponent`, `RigidbodyComponent`
- survival state: `MetabolismComponent`, `HealthComponent`, `HydrationComponent` when enabled
- behavior state: `BrainComponent`, `VisionComponent`, `ActuationComponent`, `DecisionSnapshot`, `MemoryComponent`
- ecology state: `DietComponent`, `EcologicalTraitComponent`, `EcologySignatureComponent`, `EcologicalFitnessLedgerComponent`, `FeedingExperienceComponent`
- evolution state: `GenomeHandleComponent`, `LifecycleComponent`, `ReproductionComponent`, lineage and parentage components
- patch state: `PatchMemoryComponent`, patch life history, option state, prediction memory

## Creature Lifecycle Loop

```mermaid
flowchart TD
    Genome[GenomeStorage<br/>MLP, NEAT, EvoRnn, body, life stages] --> Phenotype[PhenotypeBuilder]
    Phenotype --> Creature[ECS creature components]
    Creature --> Perception[Vision and derived perception]
    Perception --> Brain[BrainInferenceSystem]
    Brain --> Decision[DecisionBuffer and ActuationComponent]
    Decision --> Motor[MotorSystem]
    Decision --> Feeding[FeedingSystem]
    Motor --> Physics[PhysicsSystem]
    Feeding --> Energy[Metabolism energy, health, memory, ledgers]
    Energy --> Metabolism[MetabolismSystem]
    Metabolism --> Death[Starvation, old age, predation, dehydration]
    Energy --> Reproduction[ReproductionSystem]
    Reproduction --> Offspring[Offspring genome and phenotype]
    Offspring --> Creature
    Feeding --> Telemetry[Telemetry and patch events]
    Reproduction --> Telemetry
    Death --> Telemetry
```

The loop is real: creatures perceive, decide, move, eat or attack, spend energy, reproduce, die, and emit telemetry. The weak point is not wiring. The weak point is proving that selection reliably produces deeper strategies over long runs without scaffolds dominating.

## Environment And Resource Mechanisms

### Terrain, biome, water, soil

```mermaid
flowchart TD
    Seed[Scenario seeds] --> Terrain[Terrain heightfield]
    Terrain --> Biome[BiomeMap]
    Terrain --> Water[WaterMap]
    Biome --> Soil[SoilGrid or SoilVolume]
    Water --> SoilWater[Optional soil water]
    Soil --> Plants[Plant growth]
    Water --> Plants
    Biome --> Plants
```

Implemented:

- deterministic terrain heightfield
- deterministic biome map
- water map with water depth, shoreline distance, and water zones
- default root-accessible `SoilVolume` surface layer, plus legacy `SoilGrid`
- soil diffusion/regeneration
- optional soil-water loop

Key files:

- `sim/src/environment/environment_bootstrap.cpp`
- `sim/src/environment/environment.cpp`
- `sim/src/environment/soil_system.cpp`
- `sim/src/environment/soil_volume.cpp`
- `sim/src/environment/water_ecology_system.cpp`

### Plant lifecycle

```mermaid
flowchart LR
    Light[External light/climate EU] --> Growth[PlantGrowthSystem]
    Soil[Soil mineral N and water limits] --> Growth
    Growth --> PlantEnergy[Plant chemical energy + plant N]
    PlantEnergy --> Seeding[PlantSeedingSystem]
    Seeding -->|funded EU + N transfer| NewPlant[New plant entity]
    PlantEnergy -->|plant debit| Herbivory[FeedingSystem grazing]
    Herbivory --> Depleted[Plant depleted]
    Depleted --> Regrowth[Regrowth if energy returns]
    Depleted --> Cleanup[PlantCleanupSystem]
```

Working plant mechanisms:

- external light creates plant chemical energy; soil mineral N, water, biome,
  phenotype, and local space co-limit capture
- mineral N transfers from `SoilVolume` into `PlantComponent.nitrogen`; it is not
  converted into calories
- plant species define growth rate, energy, radius, seed interval, water affinity, digestibility, hardness, toxicity, thorns, and regrowth efficiency
- seeding transfers parent EU and N and checks timer, terrain, biome, water, local
  space, and explicit capacity
- cleanup settles plant N once and exports/dissipates residual energy
- unfunded patch colonization and live seed-bank spawning have been removed

Key files:

- `sim/src/environment/plant_systems.cpp`
- `sim/include/evolution/sim/environment/environment.h`

## Feeding And Energy Flow

```mermaid
flowchart TD
    Decision[Decision eat or attack] --> Feeding[FeedingSystem]
    Feeding --> Herbivore[Herbivore plant feeding]
    Feeding --> Carnivore[Carnivore pursuit and predation]
    Herbivore --> PlantEnergy[Plant energy decreases]
    Herbivore --> Gut[Species-indexed gut EU and N]
    Gut --> Digestion[Power-limited digestion]
    Digestion --> CreatureEnergy[Creature reserve increases]
    Digestion --> Dissipation[Energy dissipates]
    Digestion --> SoilReturn[Accepted N returns to soil; rejected N is exported]
    Herbivore --> PlantDamage[Toxin/thorn damage]
    Carnivore --> PreyHealth[Prey health decreases]
    Carnivore --> PredatorEnergy[Predator harvests prey energy]
    PreyHealth --> PredationDeath[Predation death]
    CreatureEnergy --> Metabolism[Basal drain and aging]
    Metabolism --> Starvation[Starvation or old age death]
```

Herbivore feeding:

- requires hunger/capacity and `eat` unless no brain decision exists yet
- queries `PlantSpatialIndex`
- sorts plant feeding candidates deterministically
- applies trait-mediated access and plant defenses
- applies same-niche competition pressure
- debits authoritative plant EU/N and credits exactly that raw material to the gut
- digestion separately applies capacity and conversion efficiency before reserve
  credit; released N returns to soil or is declared boundary export
- writes feeding experience, patch memory, ecological evidence, stats, impacts, and telemetry

Carnivore feeding:

- uses `CreatureSpatialIndex` to pick prey
- maintains pursuit target and timeout
- writes `ThreatComponent` on prey
- requires attack intent, range, and cooldown to apply damage
- transfers prey energy on kill
- emits danger/corpse memory and patch impacts

Key files:

- `sim/src/environment/feeding_system.cpp`
- `sim/include/evolution/sim/environment/ecology.h`
- `sim/include/evolution/sim/hot/feeding_claims.h`

## Patch Ecology

Patch ecology is a derived spatial cache plus decaying ecological history. It makes
local history observable without becoming a second food or nutrient authority.

```mermaid
flowchart TD
    Graze[Grazing] --> GrazingShort[Short grazing pressure]
    Graze --> GrazingLong[Long grazing pressure]
    Plants[Live PlantComponent energy] --> DerivedBiomass[Derived guild biomass]
    Graze --> BiomassDown[Plant entities lose energy]
    CreatureDeath[Death or corpse pulse] --> Corpse[Corpse activity cue]
    Predation[Predation danger] --> Danger[Danger trace]
    Birth[Birth] --> BirthCounter[Recent births]
    Movement[Traffic or visits] --> Traffic[Traffic trace]
    GrazingShort --> Stage[Succession stage]
    GrazingLong --> Stage
    Corpse --> Stage
    BiomassDown --> Stage

    Stage --> GrowthMult[Plant growth multiplier]
    Danger --> BrainSensors[Brain patch sensors]
    GrazingShort --> BrainSensors
    Corpse --> BrainSensors
    DerivedBiomass --> BrainSensors
```

Patch state per cell includes:

- short and long grazing pressure
- traffic
- danger
- corpse activity
- per-guild biomass derived from live plants
- recent food gain, births, deaths
- succession stage: bare, pioneer, grass/forb, shrub-defended, mature mixed, degraded overgrazed, corpse bloom

Legacy patch nutrient, moisture, and seed-bank telemetry fields remain for schema
compatibility and emit zero. They cannot affect feeding or create plants.

Patch impact events include visit, graze, plant depleted, death, corpse activity,
birth, reproduction attempt, predation danger, traffic, and funded seed dispersal.

Determinism detail:

- impacts queue during systems
- `PatchImpactResolveSystem` sorts them by tick, patch, kind, stable IDs, species, and sequence
- patch state updates after sorting

Validation evidence:

- focused patch tests passed in the 43-test suite
- latest autonomous control matrix passed at the aggregate mode level
- individual active reports still include some `patch_gradient_movement_unaligned` critical diagnostics, especially in full-override style runs

Key files:

- `sim/include/evolution/sim/environment/patch_ecology.h`
- `sim/src/environment/patch_ecology.cpp`
- `analysis/telemetry/evolution_telemetry/patch_ecology.py`

## Ecological Memory

Ecological memory is a separate grid of soft traces used by perception, behavior, plant growth, telemetry, and learning-like patch memory.

```mermaid
flowchart LR
    Feeding[Feeding] --> GrazingTrace[Grazing trace]
    Predation[Predation] --> DangerTrace[Danger trace]
    Death[Deaths] --> CorpseTrace[Corpse nutrient trace]
    Movement[Movement] --> TrafficTrace[Traffic trace]
    GrazingTrace --> DecayDiffuse[Decay and diffusion]
    DangerTrace --> DecayDiffuse
    CorpseTrace --> DecayDiffuse
    TrafficTrace --> DecayDiffuse
    DecayDiffuse --> PerceptionInputs[Brain memory inputs]
    DecayDiffuse --> PlantGrowth[Plant growth multiplier]
    DecayDiffuse --> BehaviorBias[Optional behavior steering]
```

Trace fields:

- traffic
- grazing
- danger
- corpse nutrients

Brain receives local values, contrasts, nearest-trace bearings, distance norms, and gradient magnitudes. Optional behavior influence can steer creatures away from danger/depleted grazing and toward corpse bloom resources.

Key files:

- `sim/include/evolution/sim/environment/ecological_memory.h`
- `sim/src/environment/ecological_memory.cpp`

## Brain, Sensors, And Actions

```mermaid
flowchart TD
    Derived[DerivedStateRefreshSystem] --> Spatial[Plant and creature spatial indexes]
    Derived --> HotTables[Hot creature and plant frame tables]
    Vision[VisionSystem] --> PerceptionCache[PerceptionCache]
    Spatial --> Vision
    PerceptionCache --> Inputs[Brain input vector]
    Memory[Memory, patch memory, ecological memory, water, patch grid] --> Inputs
    Inputs --> BrainCore[MLP, NEAT, modular, or EvoRnn inference]
    BrainCore --> RawOutputs[Raw outputs]
    RawOutputs --> Options[Forage, leave, travel, avoid, explore options]
    RawOutputs --> Scaffolds[Foraging and water scaffolds]
    Options --> FinalDecision[DecisionSnapshot]
    Scaffolds --> FinalDecision
    FinalDecision --> Motor[MotorSystem]
    FinalDecision --> Feeding[FeedingSystem]
```

Sensor groups currently include:

- energy fraction, hunger, age, speed, terrain slope, soil factor, density, on-ground
- contact count, contact normal, contact force
- threat and pursuit signals
- ray vision
- nearest plant/prey and food affordances
- positive/reachable food payoff signals
- ecological memory traces and gradients
- personal patch memory
- patch ecology state and food-gradient direction
- intrinsic/homeostatic proxies: empowerment, information gain, novelty, depletion cost, health, fatigue, reproduction readiness
- boundary return signals
- water and shoreline signals
- compact memory: last feed bearing, ticks since feed, last threat bearing

Outputs:

- movement impulse or locomotion commands
- jump
- raw eat
- raw attack
- options: forage here, leave patch, travel to memory, avoid danger, explore
- prediction heads for delayed telemetry: future food gain, hazard, energy, patch value, local plant density, alive

Important current distinction:

- `raw_eat` is the neural brain's eat intent.
- final `eat` can be changed by option logic, reachable-food reflexes, or scaffold/helper paths.
- the latest telemetry gates treat raw hunger/eat modulation as the critical brain contract, and food-available final modulation as a warning-level behavior signal.

Scaffold modes:

| Mode | Meaning |
|---|---|
| `Off` | no foraging scaffold |
| `InputOnly` | expose food/patch signals without forcing steering/eat |
| `SoftHint` | blend a weaker steering hint |
| `FullOverride` | stronger helper steering and forced eat when food is found |

Key files:

- `sim/src/brain_inference_system.cpp`
- `sim/include/evolution/sim/brain_inference_system.h`
- `sim/include/evolution/sim/frame_ai_state.h`
- `sim/src/perception/vision_system.cpp`
- `sim/src/derived_state_refresh_system.cpp`

## Movement And Physics

```mermaid
flowchart TD
    Decision[DecisionSnapshot] --> Motor[MotorSystem]
    Motor --> Forces[Accumulated forces and locomotion state]
    Motor --> EatIntent[FeedingIntent request_eat]
    Motor --> AttackIntent[Attack request]
    Forces --> Physics[SimplePhysicsBackend]
    Physics --> Broad[Broad phase spatial hash]
    Broad --> Narrow[Analytic narrow phase]
    Narrow --> Solver[Sequential impulse solver]
    Solver --> Transform[Updated transforms and velocities]
```

Movement models:

- `LegacyImpulse`: world-space impulse outputs, with optional helper blending toward food/prey
- `LocomotionV1`: turn, throttle, brake, strafe, desired speed with heading-relative movement

`LocomotionV1` owns actuator-energy settlement. Drive/strafe cost follows commanded effort;
braking cost is proportional to current planar speed because the applied braking force is
velocity-dependent. A brake command at rest applies no force and consumes no energy.

Physics:

- deterministic CPU backend
- uniform-grid broad phase
- sphere, AABB, and upright capsule narrow phase
- terrain heightfield ground collision
- friction/restitution material mixing
- sequential impulse solver and Baumgarte correction
- contact events

Key files:

- `sim/src/motor_system.cpp`
- `sim/src/physics_system.cpp`
- `sim/src/physics/simple_backend.cpp`
- `documentation/modules/physics_system.md`

## Genetics, Phenotype, Reproduction, And Lineage

```mermaid
flowchart TD
    Parents[Eligible parent or mate pair] --> Gates[Lifecycle, energy, cooldown, density, feeding-experience gates]
    Gates --> MateSearch[Spatial mate search]
    MateSearch --> Preference[Preference network or trait similarity]
    Preference --> Repro[Reproduction attempt]
    Repro --> Crossover[Crossover]
    Repro --> Mutation[Mutation]
    Crossover --> ChildGenome[Child genome]
    Mutation --> ChildGenome
    ChildGenome --> Funding[Atomic parent-reserve funding]
    Funding --> Storage[GenomeStorage insert]
    Storage --> Phenotype[PhenotypeBuilder]
    Phenotype --> Spawn[Deferred creature spawn]
    Spawn --> Lineage[Lineage and parentage]
    Lineage --> SelectionCredit[Offspring survival credit]
```

Working reproduction mechanisms:

- parent eligibility checks lifecycle, usable metabolic energy above its needs-based survival reserve, timer, local density, global capacity, and feeding experience
- mate search uses `CreatureSpatialIndex`
- candidate acceptance uses genome preference if available, distance, energy, fitness, ecological selection, offspring credit, and founder diversity pressure
- asexual fallback can clone with mutation when no mate is found
- child genome is inserted into `GenomeStorage`
- phenotype builder materializes a new creature
- after crossover/mutation fixes the realized child target, a successful pair atomically debits available parent reserve while retaining the energy needed for one feeding-recency/cooldown horizon
- child starting reserve cannot exceed the realized target or the exact combined parent debit; underfunded mutants receive no subsidy, and a birth resets parent cooldowns
- reproduction randomness derives from stable parent identity and a successful-birth sequence that advances only after spawn materialization
- lineage, parentage, patch birth context, offspring investment, and telemetry are recorded

Genome mechanisms:

- FlatBuffers genome schema
- content-hash `GenomeId`
- MLP, NEAT, and EvoRnn brain families
- body morphology and cached traits
- mutation and crossover with deterministic seeds
- compatibility distance for species clustering

Key files:

- `sim/src/genetics/genome_storage.cpp`
- `sim/src/genetics/genome_ops.cpp`
- `sim/src/genetics/phenotype_builder.cpp`
- `sim/src/reproduction_system.cpp`
- `sim/src/lineage_registry.cpp`

## Species, Fitness, And Ecological Selection

```mermaid
flowchart TD
    GenomeSet[GenomeStorage IDs] --> Species[SpeciesIndexSystem]
    Species --> SpeciesEvents[Species telemetry]
    FeedingLedgers[Ecological fitness ledgers] --> EvolutionPressure[EvolutionPressureSystem]
    Lineage[Lineage registry] --> EvolutionPressure
    Fitness[FitnessUpdateSystem] --> Culling[Population culling priority]
    EvolutionPressure --> Multipliers[Selection multiplier]
    Multipliers --> MateAcceptance[Mate acceptance bias]
```

Species index:

- greedy threshold clustering by compatibility distance
- periodic execution to control cost
- threshold feedback to target species count
- species created/extinct telemetry

Fitness:

- accumulates age and energy integral
- includes offspring count
- feeds population culling priority

Ecological selection:

- can run `Off`, `Shadow`, or `Active`
- defaults to `Shadow` so scientific runs observe scores without silently injecting rarity, founder, alignment, or niche shaping into reproduction
- scores mature, feeding-experienced creatures by competition-adjusted return, efficiency, trait-resource alignment, rarity, damage burden, and offspring survival credit
- writes an ecological score and bounded selection multiplier
- in active mode, ecological score can bias mate acceptance and crossover contribution, but cannot change the physical energy cost of offspring

Honest caveat: this is selection pressure infrastructure. It is not proof yet that long-run populations reliably produce robust species or strategies.

Key files:

- `sim/src/species_index_system.cpp`
- `sim/src/fitness_update_system.cpp`
- `sim/src/evolution_pressure_system.cpp`
- `sim/include/evolution/sim/components.h`

## Population Control And Safety Nets

```mermaid
flowchart TD
    Snapshot[Population snapshot] --> Monitor[PopulationMonitor]
    Monitor --> Adaptive[AdaptiveControlSystem]
    Adaptive --> SeedOverride[Plant seeding multiplier]
    Adaptive --> RescueBias[Rescue bias]
    Adaptive --> CullBias[Cull bias]
    Adaptive --> ReproBias[Reproduction density bias]
    Monitor --> Rescue[Rescue spawning if below viable threshold]
    Monitor --> Cull[Cull low-fitness excess population]
    Rescue --> Commands[Deferred creature spawn]
    Cull --> Commands[Deferred destroy]
```

Working mechanisms:

- counts creatures, herbivores, carnivores, plants
- computes density and herbivore/plant ratios
- EMA-based population stability estimate
- rescue spawning after grace period below viable population
- culling above hard cap, prioritized by low fitness
- adaptive control nudges plant seeding, rescue, cull, and reproduction density pressure

Key files:

- `sim/src/population_monitor.cpp`
- `sim/src/adaptive_control_system.cpp`

## Water Ecology

Water ecology is optional but wired.

```mermaid
flowchart LR
    WaterMap[WaterMap] --> SoilWater[SoilWaterSystem]
    SoilWater --> SoilVolume[SoilVolume water]
    SoilVolume --> PlantWater[Plant water availability]
    PlantWater --> PlantGrowth[Plant growth multiplier]
    WaterMap --> Drinkable[Drinkable shoreline/aquatic zones]
    Drinkable --> Hydration[HydrationSystem]
    Hydration --> CreatureEnergy[Energy drain when dehydrated]
    Hydration --> Health[Health damage and dehydration death]
```

Working mechanisms:

- soil water recharge near shore/water plus rain and evaporation
- plant growth multiplier based on water availability and plant species water affinity
- creature hydration drain from basal thirst and movement
- drinking near water or shoreline
- dehydration energy drain, health damage, and death
- drink and dehydration telemetry

Key files:

- `sim/src/environment/water_ecology_system.cpp`
- `sim/include/evolution/sim/scenario.h`

## Telemetry And Validation

```mermaid
flowchart TD
    Systems[Simulation systems] --> Telemetry[TelemetrySystem]
    Telemetry --> SQLite[SQLite run database]
    SQLite --> PatchReport[patch_ecology.py]
    PatchReport --> Matrix[autonomous_control_matrix.py]
    SQLite --> Replay[canonical replay hash]
    Matrix --> Summary[summary.json]
    Replay --> Summary
```

Telemetry records:

- run metadata and resolved scenario config
- per-tick metrics
- system timings
- typed events: spawn, death, feeding, drink, brain output, brain option, patch memory, species, lineage, selection summaries, population rescue/cull
- entity snapshots
- brain traces and prediction samples
- patch snapshots and patch events
- reproduction funnel counters

Recent validation artifacts in this worktree:

| Check | Result |
|---|---|
| Focused `ctest` suite | 43/43 passed (`.pi/tasks/session-717-717/b882a3ff0.output`) |
| Autonomous control matrix | aggregate matrix passed (`output/autonomous_control_matrix/autonomous_control_20260619_162821/summary.json`) |
| Deterministic replay | passed; same canonical hash `0bc947ec74172424dc86a55ff1402d53d801a98a1577f77374bfae9c86b48f08` |
| Hunger/eat raw contract | raw high-hunger eat modulation positive in current replay and matrix samples |
| Caveat | replay still reports `offspring_first_feed_collapse` as a critical diagnostic in both deterministic replay runs |
| Caveat | matrix individual active reports still contain some critical patch-gradient movement alarms despite aggregate mode pass |

Key files:

- `sim/src/telemetry/telemetry_system.cpp`
- `analysis/telemetry/evolution_telemetry/patch_ecology.py`
- `analysis/telemetry/evolution_telemetry/autonomous_control_matrix.py`
- `analysis/telemetry/evolution_telemetry/patch_validation_matrix.py`

## Mechanism Inventory

| Mechanism | What it does | Status |
|---|---|---|
| Fixed timestep scheduler | Runs systems in ordered deterministic phases | Working |
| Deferred command buffer | Applies structural entity mutations at barriers | Working |
| SimulationWorld facade | Owns global services and avoids registry context sprawl | Working |
| Terrain | Deterministic heightfield | Working |
| Biomes | Deterministic terrain-derived biome map | Working |
| Water map | Depth, shore distance, water zones | Working |
| Soil volume/grid | Nutrient substrate for plant growth | Working |
| Plant species registry | Eight resource niches with traits | Working |
| Plant growth | Converts soil nutrients into plant energy | Working |
| Plant seeding | Density, soil, biome, water, patch gated reproduction for plants | Working |
| Plant cleanup | Removes dead/depleted plants after delay | Working |
| Herbivore feeding | Trait-mediated grazing with plant defenses and competition | Working |
| Carnivore predation | Pursuit, threat, attack, damage, kill, energy harvest | Working |
| Metabolism | Basal drain, aging, starvation, old-age death | Working |
| Creature death settlement | One deferred, exactly-once path for telemetry, lineage, counters, corpse traces, and recycling disposition | Working |
| Lifecycle | Age stages, energy scaling, reproduction gating, module gate multipliers | Working |
| Vision/perception | Ray and aggregate sensory cache | Working |
| Brain inference | MLP, NEAT, modular, EvoRnn-style recurrent inference | Working |
| Patch memory | Per-creature remembered patch food/risk slots | Working |
| Brain options | Persistent forage/leave/travel/avoid/explore option state | Working |
| Prediction heads | Telemetry-only delayed prediction samples | Working, observational |
| Foraging scaffold | Input-only/soft/full helper modes | Working, but can mask brain weakness |
| Water scaffold | Optional thirst navigation helper | Working, optional |
| Motor system | Converts decisions into forces, locomotion, eat/attack intent | Working |
| Physics backend | Deterministic CPU broad/narrow/solver pipeline | Working |
| Patch grid | Coarse resource, grazing, danger, corpse, succession substrate | Working |
| Ecological memory | Decaying/diffusing traffic, grazing, danger, corpse traces | Working |
| Hydration | Optional thirst, drinking, dehydration pressure | Working, optional |
| Reproduction | Sexual/asexual reproduction with mutation/crossover | Working |
| Density gate | Local/global density reproduction pressure | Working |
| Feeding experience gate | Reproduction can require lifetime/recent successful feeds | Working |
| Lineage registry | Founder, child, death, maturity tracking | Working |
| Species index | Genome compatibility clustering | Working, not proof of deep species |
| Fitness | Age, energy integral, offspring score | Working |
| Ecological selection | Shadow-by-default selection score; explicit active multiplier from ecology ledgers | Working, long-run impact not proven |
| Population rescue/cull | Deterministic safety-net interventions | Working |
| Adaptive control | Nudges seeding/rescue/cull/reproduction pressure | Working |
| Telemetry | SQLite events, snapshots, timings, traces | Working |
| Replay hash | Canonical deterministic comparison for telemetry runs | Working |

## Main Feedback Loops

### Resource loop

```mermaid
flowchart LR
    Soil --> Plants
    Plants --> Herbivores
    Herbivores --> Deaths
    Deaths --> CorpseNutrients
    CorpseNutrients --> Soil
    Herbivores --> GrazingPressure
    GrazingPressure --> Plants
```

### Predator/prey loop

```mermaid
flowchart LR
    Herbivores --> PreyEnergy[Prey energy biomass]
    Carnivores --> Predation
    Predation --> CarnivoreEnergy[Carnivore energy]
    Predation --> DangerMemory[Danger memory]
    Predation --> HerbivoreDeaths[Herbivore deaths]
    DangerMemory --> Avoidance[Brain/memory avoidance]
    HerbivoreDeaths --> CorpseNutrients
```

### Evolution loop

```mermaid
flowchart LR
    Traits[Genome traits] --> Phenotype
    Phenotype --> Behavior
    Behavior --> FeedingSuccess
    FeedingSuccess --> Energy
    Energy --> Reproduction
    Reproduction --> MutationCrossover[Mutation and crossover]
    MutationCrossover --> Traits
    FeedingSuccess --> EcologicalScore
    EcologicalScore --> Reproduction
```

### Validation loop

```mermaid
flowchart LR
    Scenario --> Run[Headless run]
    Run --> TelemetryDB[Telemetry DB]
    TelemetryDB --> Report[Patch/ecology report]
    Report --> Gates[Behavior and ecology gates]
    Gates --> Fix[Code or tuning changes]
    Fix --> Scenario
```

## Known Weaknesses And Risks

| Weakness | Why it matters |
|---|---|
| Scaffolds still help behavior a lot | Full override and helper paths can hide weak evolved policies. Use `InputOnly` and `Off` modes to test real autonomy. |
| Aggregate matrix pass is not full proof | Some individual runs still fail diagnostic gates even when mode-level deltas pass. |
| Offspring first feeding is fragile | Latest deterministic replay still flagged `offspring_first_feed_collapse`. |
| Long-run open-ended evolution is not proven | We have mechanisms and short-run telemetry, not strong evidence of sustained evolutionary complexity. |
| Species index is clustering, not ecological speciation by itself | Species IDs are useful telemetry and selection context, but do not guarantee meaningful niches. |
| Ecological selection needs longer validation | Active selection is wired, but its macro-effect on diversity and strategies needs long-run paired experiments. |
| Viewer/product polish not mapped here | This worktree focuses on sim; Godot/product quality needs separate inspection in graphics worktree. |
| Performance hot spots will grow | Species clustering, feeding, brain inference, telemetry, and physics all need continued profiling as populations scale. |

## Best Next Investigations

1. Run long paired experiments with scaffolds `Off` and `InputOnly`, not just `FullOverride`.
2. Focus on offspring survival and first-feed reliability without cheating via final-eat helper metrics.
3. Promote patch-gradient alignment from aggregate evidence to per-run reliability.
4. Track whether ecological selection increases mature lineage diversity and resource niche spread over long runs.
5. Add clearer telemetry for when a brain policy, helper/reflex, or motor override caused an action.
6. Profile feeding, brain inference, species clustering, and telemetry at larger populations.
7. Keep replay checks mandatory after any mechanism that touches RNG, ordering, physics, reproduction, or telemetry schemas.
