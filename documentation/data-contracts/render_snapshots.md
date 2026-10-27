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


Creature visual traits copy genome shape (`body_family`: sphere=0, capsule=1,
box=2), clamped heritable RGB, normalized density from cached latent slot 2,
brain complexity from cached latent slot 6, and genome generation metadata.
Both render-state hashes include these fields. `pattern_seed` is packed from
5-bit colour channels rather than genome ID. Snapshot extraction performs one
average-O(1) immutable genome lookup per emitted creature, with no genome unpack,
trait recomputation, retained pointer or allocation for this copy. It runs at
the synchronized snapshot boundary, outside concurrent genome mutation.

`body_length/height/width` are full collider dimensions; the horizontal axes are
sorted into length/width. `size` remains the separate lifecycle scale. The
[creature morphology contract](../graphics/creature_morphology.md) defines the
renderer mapping and the mutation invariant that keeps leg topology stable.
Changing this C++ payload requires rebuilding the API and native extension
together; the GDExtension packed stream must explicitly forward fields to scripts.
