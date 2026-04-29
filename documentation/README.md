# Documentation Index

## Architecture Documentation

- [Architecture Overview](./architecture/overview.md) - High-level system design
- [Product Runtime](./architecture/product_runtime.md) - Godot product shell, C++ sim core, bridge, and migration gates
- [Simulation/Engine Boundary](./architecture/sim_engine_boundary.md) - `sim_api`, stable IDs, snapshots, commands, and determinism rules
- [Godot Frontend](./architecture/godot_frontend.md) - Minimal Godot project and GDExtension integration plan
- [Recovery Baseline (2026-02-16)](./architecture/recovery_baseline.md) - Stabilization checkpoint and resolved failures
- [Module Ownership](./architecture/module_ownership.md) - Ownership boundaries and review escalation
- [Branching Playbook](./architecture/branching_playbook.md) - Lightweight protected-branch workflow without CI gates

## Module Documentation

- [Core Simulation Module](./modules/core_simulation.md) - SimulationApp, Scheduler, SimulationContext, FrameCommandBuffer, FramePhase pipeline
- [Physics System Module](./modules/physics_system.md) - PhysicsSystem, IPhysicsBackend, SimplePhysicsBackend
- [Components Module](./modules/components.md) - All ECS component definitions (25+ components)
- [Genome Module](./modules/genome.md) - Genome storage, operations, and RNG utilities
- [Phenotype Module](./modules/phenotype.md) - Building ECS entities from genomes (20+ components)
- [Brain Module](./modules/brain.md) - MLP/NEAT inference, modular brain, gating, 34+ inputs, 5 outputs
- [Environment Module](./modules/environment.md) - Terrain, soil, plants, feeding, spatial indexes
- [Telemetry Module](./modules/telemetry.md) - SQLite metrics, events, snapshots, timings, and typed emit API
- [Reproduction Module](./modules/reproduction.md) - Mating, crossover, mutation, density-dependent reproduction
- [Species Index Module](./modules/species_index.md) - Species clustering with periodic execution
- [Scenario Module](./modules/scenario.md) - 13-stage system registration, 30+ config fields, presets
- [Math Types](./modules/math_types.md) - Vec3 type and arithmetic operations
- [Physics V1 Milestone](./modules/physics_v1.md) - Physics milestone scope and acceptance criteria

## API Reference

- [Function Reference](./api/function_reference.md) - Complete API documentation

## Data Contracts

- [Inter-Module Contracts](./data-contracts/inter_module_contracts.md) - Data flow and guarantees
- [Genetics Contracts](./data-contracts/genetics.md) - Genome, phenotype, and brain data flows
- [Render Snapshots](./data-contracts/render_snapshots.md) - Immutable product/render snapshot contract
- [Simulation Commands](./data-contracts/sim_commands.md) - Deterministic product command contract

## Validation

- [Niche Ecology v1 Baseline](./validation/niche_ecology_v1_baseline.md) - Ecological mechanic validation baseline
- [Ecology Pressure Debug (2026-04-24)](./validation/ecology_pressure_debug_2026-04-24.md) - Adaptive rescue and ecological memory debug session

## Tooling References

- [Tooling README](../tools/README.md) - Maintained repository tooling structure and ownership rules
- [Project Health Template](./tools/project_health.md) - Standardized health checkpoint format
- [Windows Native Runtime Workflow](./tools/windows_native_workflow.md) - Windows build/run path with WSL as secondary tooling environment
- [Headless Quality Loop](./tools/headless_quality_loop.md) - No-GUI run→telemetry→proxy-gate workflow with artifact bundles
- [Tracy Profiler Integration](./tools/tracy_profiler.md) - Tracy instrumentation and CSV export pipeline

## Runtime Contracts

- Runtime interfaces and health/run metadata types live in `sim/include/evolution/sim/runtime_contracts.h`.
- Environment interface adapters live in `sim/include/evolution/sim/environment/service_adapters.h`.

## Quick References

### Finding Documentation

**By Component**:
- TransformComponent → [Components Module](./modules/components.md#transformcomponent)
- KinematicsComponent → [Components Module](./modules/components.md#kinematicscomponent)
- MetabolismComponent → [Components Module](./modules/components.md#metabolismcomponent)
- BrainComponent → [Components Module](./modules/components.md#braincomponent)
- LifecycleComponent → [Components Module](./modules/components.md#lifecyclecomponent)
- VisionComponent → [Components Module](./modules/components.md#visioncomponent)
- HealthComponent → [Components Module](./modules/components.md#healthcomponent)

**By Class**:
- SimulationApp → [Core Simulation Module](./modules/core_simulation.md#simulationapp)
- Scheduler → [Core Simulation Module](./modules/core_simulation.md#scheduler)
- SimulationContext → [Core Simulation Module](./modules/core_simulation.md#simulationcontext)
- SimulationWorld → [Architecture Overview](./architecture/overview.md#simulationworld)
- FrameCommandBuffer → [Core Simulation Module](./modules/core_simulation.md#framecommandbuffer)
- PhysicsSystem → [Physics System Module](./modules/physics_system.md#physicssystem)
- GenomeStorage → [Genome Module](./modules/genome.md#genomestorage)
- PhenotypeBuilder → [Phenotype Module](./modules/phenotype.md#phenotypebuilder)
- BrainInferenceSystem → [Brain Module](./modules/brain.md#braininferencesystem)
- MotorSystem → [API Reference](./api/function_reference.md#motorsystem)
- FeedingSystem → [Environment Module](./modules/environment.md#feedingsystem)
- ReproductionSystem → [Reproduction Module](./modules/reproduction.md#reproductionsystem)
- SpeciesIndexSystem → [Species Index Module](./modules/species_index.md#speciesindexsystem)
- TelemetrySystem → [Telemetry Module](./modules/telemetry.md#telemetrysystem)
- SimulationScenario → [Scenario Module](./modules/scenario.md#simulationscenario)

**By Function**:
- `SimulationApp::tick()` → [API Reference](./api/function_reference.md#tick)
- `Scheduler::add_system()` → [API Reference](./api/function_reference.md#add_system)
- `PhysicsSystem::tick()` → [API Reference](./api/function_reference.md#tick-1)
- `setup_scenario()` → [Scenario Module](./modules/scenario.md#setup_scenario)
- `seed_initial_population()` → [Scenario Module](./modules/scenario.md#seed_initial_population)

**By Data Flow**:
- Component access → [Data Contracts](./data-contracts/inter_module_contracts.md#component-access-contracts)
- System execution → [Data Contracts](./data-contracts/inter_module_contracts.md#system-execution-contracts)
- Force accumulation → [Data Contracts](./data-contracts/inter_module_contracts.md#force-accumulation-flow)
- Genome storage → [Genetics Contracts](./data-contracts/genetics.md#genome-storage-contracts)
- Phenotype building → [Genetics Contracts](./data-contracts/genetics.md#phenotype-building-contracts)
- Brain inference → [Genetics Contracts](./data-contracts/genetics.md#brain-inference-contracts)
- Reproduction → [Genetics Contracts](./data-contracts/genetics.md#reproduction-contracts)
- Species indexing → [Genetics Contracts](./data-contracts/genetics.md#species-indexing-contracts)
