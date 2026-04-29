# Godot Frontend

The Godot frontend is the product shell. It should own camera behavior, product UI, visual grammar, input, overlays, and god tools. The C++ simulation remains the source of scientific state.

## First Milestone

- Godot launches from `game/`.
- The native extension loads.
- A native `EvolutionSim` instance can reset, tick, pause, and step.
- A snapshot can be fetched.
- Terrain is visible.
- Plants and creatures render through batched/instanced paths.
- Camera movement works.
- Pause, step, and speed controls work.

## Performance Rules

- Do not create one Godot Node per plant or creature at scale.
- Prefer `MultiMeshInstance3D`, packed arrays, and coarse bridge calls.
- Do not call into C++ once per entity every frame.
- Avoid string-heavy per-frame APIs.
- Pull inspection details on demand for selected entities.

## Bridge Direction

Early bridge methods can expose coarse arrays and simple controls. Later bridge work should move large render data into packed arrays or binary buffers:

- positions,
- scales,
- colors,
- stable IDs,
- species/diet visual buckets.
