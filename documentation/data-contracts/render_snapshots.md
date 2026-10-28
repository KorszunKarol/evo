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


Creature visual traits copy the legacy genome shape (`body_family`: sphere=0, capsule=1,
box=2), clamped heritable RGB, normalized density from cached latent slot 2,
brain complexity from cached latent slot 6, and genome generation metadata.
Both render-state hashes include these fields. `pattern_seed` is packed from
5-bit colour channels rather than genome ID. Snapshot extraction performs one
average-O(1) immutable genome lookup per emitted creature, with no genome unpack,
trait recomputation, retained pointer or allocation for this copy; the body plan
is copied into a fixed-size array and its summary values come from the cached
`MorphologyComponent`. It runs at
the synchronized snapshot boundary, outside concurrent genome mutation.

Creatures carry an evolvable body plan ([body_plan.md](../simulation/body_plan.md)).
The snapshot copies it:
- **Counts:** `segment_count` and `leg_pairs`. `limb_count_hint` is `2 * leg_pairs`.
- **Body parts:** `hip_height`, `neck_length`, `tail_length`, `armour` and `mouth`.
- **Segments:** a fixed array of 8 `segments`, front to rear. Each has `length`,
  `girth`, `leg_length`, `leg_thickness` and `legs`. Only the first
  `segment_count` entries are meaningful. Leg genes are carried even when
  `legs` is 0, as cryptic variation.

The plan is immutable per `genome_id`, so a renderer can build one mesh per
genome and cache it. `body_length`, `body_height` and `body_width` give the
developed envelope in metres. Length runs along the heading and includes the
head, neck and tail; height is measured from the foot plane. These are not
collider dimensions: the collider is a heading-invariant box around the trunk.
`size` remains the separate lifecycle scale. Both render-state hashes include
every body-plan field.

Body topology now evolves. Segments and leg pairs duplicate, drop out and
toggle under mutation, so the six-archetype classifier in the
[creature morphology contract](../graphics/creature_morphology.md) is
superseded: renderers should draw the plan directly. Changing this C++ payload
requires rebuilding the API and the native extension together, and the
GDExtension packed stream must explicitly forward fields to scripts.
