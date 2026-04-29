# Render Snapshots

`WorldSnapshot` is the product/render contract between the deterministic simulation and engine frontends.

## Rules

- Snapshot data is immutable after construction.
- Snapshot data owns compact values, not registry pointers.
- Snapshot extraction must not mutate simulation behavior.
- Snapshot consumers may run later or on another thread.
- Full snapshots are the initial contract; diff snapshots can be added later.

## Current Payload

- simulation time and tick count,
- terrain height samples,
- water depth samples,
- biome IDs,
- plant render instances,
- creature render instances,
- overlay metrics,
- telemetry HUD summary.

## Visual Traits

Snapshots expose visual traits rather than raw ECS components. The renderer maps these traits into readable art direction while keeping the underlying behavior emergent.
