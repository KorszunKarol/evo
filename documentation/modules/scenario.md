# Module: Scenario

## Overview

The scenario module resolves experiment configuration and registers the deterministic simulation pipeline. `SimulationScenario` is the run-level source of truth for environment seeds, population conditions, ecology modes, behavior controls, reproduction policy, telemetry, and optional interventions. Scenario values are fixed after setup; environment variables are applied by `scenario_resolution.cpp` before systems are constructed.

## Files

- `sim/include/evolution/sim/scenario.h` — scenario configuration and preset declarations
- `sim/src/scenario.cpp` — environment/population bootstrap and system registration
- `sim/src/scenario_resolution.cpp` — environment override parsing and resolved provenance JSON

## Default Product Scenario

`make_default_scenario()` is the closure target. Important defaults are:

| Area | Default | Meaning |
|---|---:|---|
| Terrain | `512 x 512`, `2 m` cells | Large deterministic product world |
| Initial plants | `1500` | Discrete authoritative plant entities |
| Initial creatures | `300` | Founder-load experimental condition |
| Energy economy | `v2_active` | Light-driven plant production, staged digestion, and audited energy/nitrogen flows |
| Ecological selection | `shadow` | Observation only; no selection multiplier affects reproduction |
| Foraging scaffold | `input_only` | Food signals are exposed to the brain without forced steering or eating |
| Motor blend | `1.0` | Brain-controlled locomotion |
| Population monitoring | enabled | Observational snapshots remain available |
| Population control | disabled | No rescue or culling system is registered |
| Adaptive control | disabled | No closed-loop seeding, reproduction, rescue, or cull adjustment |
| Asexual fallback | disabled | Default reproduction requires a mate |
| Reproduction density gate | disabled | No hidden local/global density suppression in the closure path |
| Telemetry | `Lean` | Per-tick closure and lifecycle evidence without profiling/snapshot volume |
| Plant-water ecology | enabled | Finite water forcing constrains primary production |
| Patch ecology | enabled | Derived plant aggregates and spatial history are available to growth and perception |

Population caps and adaptive-control tuning values remain in the configuration for explicit diagnostic scenarios and provenance, but disabled control paths do not act on the default run.

## Bootstrap And Authority

`setup_scenario()` performs the following deterministic setup:

1. Select the energy-economy mode before any ecological state is created.
2. Initialize terrain, the independently seeded biome map, terrain-derived water, soil, plant species, and spatial indexes.
3. Seed discrete plant entities and founder creatures. Founders receive explicit bootstrap stocks; bootstrap is not renewable ecology.
4. Create optional patch and ecological-memory services.
5. Register systems in fixed phase and insertion order.
6. Publish scheduler-owned telemetry/species-system pointers through `SimulationWorld`.

`seed_initial_population()` either creates `initial_population` deterministic random genomes or imports an explicit founder cohort. Founder positions are sampled near actual plants. Every founder receives stable identity and lineage state. `mature_initial_founders` is an initial-condition choice, not a continuing population correction.

## System Registration

The registered systems depend on scenario toggles. The default V2 path is:

| Frame phase | System order | Contract |
|---|---|---|
| `Bootstrap` | `EnergyAccountingSystem(BeginTick)` | Capture opening energy and nitrogen stocks before mutation |
| `WorldUpdate` | `SoilSystem`, `SoilWaterSystem`, `PlantGrowthSystem`, `PatchResourceSystem` | Apply external soil/water forcing, capture light energy into plants, then rebuild patch aggregates from plants |
| `ResolveWorld` | `PlantSeedingSystem`, `PlantCleanupSystem` | Fund plant offspring and settle depleted plants before deferred mutation |
| `RefreshDerivedState` | spatial `DerivedStateRefreshSystem`, `VisionSystem` | Refresh deterministic spatial/perception caches |
| `Decide` | `LifecycleUpdateSystem`, `BrainInferenceSystem` | Update life stages, then produce brain decisions |
| `ResolveEcology` | `MotorSystem`, `FeedingSystem`, `DigestionSystem`, optional `HydrationSystem`, `MetabolismSystem`, `ReproductionSystem` | Spend energy, harvest into gut, assimilate, apply physiology, and fund reproduction |
| `CommitEcology` | `PatchImpactResolveSystem` | Sort and apply patch-history observations |
| `Physics` | `PhysicsSystem` | Integrate deterministic physical state |
| `RefreshPopulationState` | `PopulationSystem(SnapshotOnly)` | Refresh observational population state |
| `ResolvePopulationControl` | `PopulationSystem(ControlOnly)` only when explicitly enabled | Rescue/cull diagnostics; absent from the default |
| `Accounting` | population derived refresh, species, fitness, ecological pressure, stats, adaptive control, `EnergyAccountingSystem(FinalizeTick)`, telemetry | Close ledgers before telemetry persists the frame |

Deferred entity mutation is applied at the explicit commit phases and once after accounting. Systems within one resolve phase therefore see a stable registry.

## Energy And Matter Configuration

`PrimaryProductionConfig` defines net primary production:

- `solar_day_length_s` and `minimum_light_fraction` define external light availability;
- `nitrogen_per_energy` is the mineral-N quota required per unit of captured chemical energy;
- `nitrogen_half_saturation` controls mineral limitation.

`plant_growth_scale` scales potential solar capture. It is not a conversion from soil nitrogen into calories. Nitrogen, water, light/space, species traits, and remaining plant capacity constrain capture.

Plant-water `rain_regen_rate` and `evaporation_rate` are fractional rates in `1/s`. Recharge relaxes water toward a finite field capacity determined by shoreline access; evaporation is proportional to stored water.

## Reproduction Configuration

Offspring energy fractions specify the funded child-reserve target. Parent survival reserve is derived from the feeding-recency/cooldown horizon and bounded phenotype expenditure; it is not a tunable capacity fraction. `reproduction_energy_threshold_scale` is retained for compatibility but does not price offspring on the funded V2 path.

Feeding-experience gates can require lifetime, recent, or brain-attributed successful ingestion. The default requires real feeding experience but does not require the telemetry attribution flag, because `input_only` already prevents forced feeding behavior.

## Population And Intervention Boundary

`enable_population_system` controls population observation. `enable_population_control` separately controls rescue/cull commands. This separation permits telemetry and viability-floor analysis without allowing the monitor to alter ecology.

`AdaptiveControlSystem` may still be registered with a disabled configuration. A disabled adaptive state has no effect. Closure evidence must additionally verify zero rescue/cull events and zero population-control energy adjustment.

## Telemetry And Provenance

Resolved scenario JSON records the effective seeds, default/override values, energy mode, scaffold mode, selection mode, control toggles, patch settings, water settings, and telemetry profile. Long-run closure evidence uses Lean telemetry so every tick retains energy/nitrogen accounting and lifecycle events while avoiding high-volume snapshots.

## Related Documentation

- [Environment Systems](environment.md)
- [Reproduction System](reproduction.md)
- [Telemetry](telemetry.md)
- [Ecosystem Calibration](../architecture/ecosystem_calibration.md)
- [Inter-Module Contracts](../data-contracts/inter_module_contracts.md)
