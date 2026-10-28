# Phase 1: measurement and membership correctness

## Problem
Golden samples record failing anatomy/state mappings without blocking later repairs.
Pause settles to the latest snapshot; membership changes upload initialized slots
before exposing them. Stable IDs, never proximity, associate both plant and creature slots.

## Ownership
| State / policy | Owner | Mutation | Authority |
|---|---|---|---|
| Snapshot reference export | EvolutionSimNode | on explicit probe call | WorldSnapshot values only |
| Plant stream/IDs | EvolutionSimNode | snapshot extraction | same immutable WorldSnapshot |
| Plant/creature slot maps | respective renderers | snapshot application | stream stable IDs |
| Pause/interpolation | CreatureRenderer | apply/advance | latest snapshot foot pose/heading |
| Visual input classification | visual_truth_matrix + ambient allowlist | reviewed edits | SIM fields / user-approved AMBIENT rules |
| Numeric evidence | visual_truth_probe + visual_truth_measurements | test run | actual MultiMesh readback and raw snapshot |

## Units
EvolutionSimNode `get_plant_render_state`: packed plants plus lossless IDs;
`get_visual_truth_snapshot`: opt-in raw fields, preserving double position/heading;
`probe_visual_truth_field`: local snapshot mutation through the same pure pack_plants/
pack_creatures functions; truth_reference exports independent expected fields.
CreatureRenderer apply/advance: initialized upload and pause settlement; slot map.
PlantRenderer apply_state: reusable grouped buffers and stable-ID slots.
VisualTuning: named presentation and tolerance constants.
visual_truth_probe: goldens, interpolation and synthetic membership/stream cases;
visual_truth_runtime_probe: actual product commands and realtime interpolation;
visual_truth_snapshot_perturbations: private-snapshot single-field cases.
visual_truth_measurements owns slot decoding, channel comparison, pigment reference,
identity checks and nearest-rank max/p99. Source gate owns pinned ambient reviews.
Main/WorldRenderer/LiveShoreline: consume the plant state contract.

## Common path
Snapshot -> native packed stream + IDs -> renderer buffer upload -> slot map ->
actual MultiMesh readback -> independently computed reference -> JSON evidence.

## Abstractions
Introduced: raw reference export only on demand, no normal-frame cost; one test
measurement owner. Rejected: a second renderer, nearest-position ID matching,
and treating a CPU Track as the rendered instance.

## Scope and next changes
Keep existing anatomy for a measured baseline; health and development remain hidden
until a truthful mapping is implemented. Phase 3 replaces topology; Phase 4 validates
shader-deformed feet; Phase 5 removes misleading channels. Ambient inputs may affect
scenery and secondary foliage sway, never entity state channels or root transforms.

## Risks
Transform readback cannot certify GPU-deformed skin dimensions; report that baseline
separately rather than claiming the shader envelope passed. Exact-golden runs use
serial fixed-seed product_viewer tick_once, plus real-runtime membership smoke.
