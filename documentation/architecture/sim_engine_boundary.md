# Simulation / Engine Boundary

The engine frontend communicates with the simulation through `evolution::sim_api`.

## Public Surface

- `EvolutionSim`: owns the native simulation instance and scenario lifetime.
- `SimConfig`: product-facing runtime and preset configuration.
- `WorldSnapshot`: immutable render/product state.
- `EntityInspection`: on-demand inspector payload for one stable entity.
- `SimCommand`: deterministic product interaction request.

The API must not expose:

- `entt::registry&`,
- `SimulationContext&`,
- raw component mutation,
- `FrameCommandBuffer` internals,
- `SimulationWorld` internals.

## Stable IDs

External product code uses `EntityStableIdComponent`, not EnTT entity handles. Stable IDs are assigned by the API layer to all entities that need product visibility. Godot UI panels, camera follow, command logs, and replay tools should store stable IDs only.

## Command Boundary

Commands are queued through `EvolutionSim::submit_command()` and applied before the next fixed simulation tick. This gives the product frontend an explicit deterministic barrier without letting engine code mutate the ECS directly.

Current foundation commands:

- `SpawnPlant`
- `KillEntity`
- `AddEnergy`
- `RemoveEnergy`
- `SetTimeScale`
- `SelectEntity`
- `TagEntity`

Reserved commands such as creature spawning, terrain editing, soil editing, and climate modifiers are present in the enum but intentionally return `Unsupported` until their deterministic materializers are designed.

## Snapshot Boundary

`WorldSnapshot` owns compact render data and contains no registry pointers. It starts as a full snapshot contract and can later grow diff/delta support once the Godot bridge is proven.
