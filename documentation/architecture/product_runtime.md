# Product Runtime

Evolution is now treated as an interactive evolution sandbox product with a deterministic C++ simulation core. Headless mode remains important for validation, telemetry, performance sweeps, and long-run experiments, but it is not the product shell.

## Target Shape

```text
interactive evolution sandbox product
  = Godot frontend
  + C++ deterministic sim core
  + explicit native bridge API
  + snapshot/command boundary
  + optional headless validation runner
```

## Repository Roles

- `sim/`: deterministic C++ simulation core and `sim_api` facade.
- `game/`: Godot project, product UI, camera, interaction, rendering, and Godot-native extension code.
- `game/native/evolution_sim/`: Godot-specific GDExtension implementation that translates between Godot and `sim_api`.
- `analysis/telemetry/`: maintained telemetry analysis package.
- `tools/`: maintained repo, QA, health, Windows workflow, and documentation tools.

## Migration Order

1. Keep the deterministic C++ simulation core engine-agnostic.
2. Add and harden `sim_api` around `SimulationApp`.
3. Use stable product IDs for external entity references.
4. Render from immutable `WorldSnapshot` data.
5. Submit Godot/god-tool interactions as `SimCommand` values.
6. Build the minimal Godot project and GDExtension.
7. Verify Godot-hosted and headless same-seed behavior.

The old OpenGL renderer has been removed from the product path. It should not be reintroduced as a compatibility layer.

## Acceptance Gates

- `sim_core` and `sim_api` build on WSL and Windows.
- Tests pass, including deterministic same-seed checks.
- Godot loads the extension and can reset, tick, step, and fetch snapshots.
- Terrain, water, plants, and creatures are visible.
- Pause, step, speed, select, and inspect work.
- Snapshot extraction and render frame time are measured.
- Godot-hosted telemetry matches headless expectations for the same scenario.
