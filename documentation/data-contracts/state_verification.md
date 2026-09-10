# Deterministic state verification

The performance track requires equality across serial/1/2/4/8 workers and disabled/sampled telemetry. Ecological tick totals and the energy ledger remain useful regression signals, but they cannot detect every entity-state difference.

## Entity checkpoint v3

`EVOL_ENTITY_CHECKPOINT_PATH=/path/to/checkpoint` asks `sim_app` to emit a checkpoint after its requested ticks finish. This is opt-in, read-only, independent of telemetry, and outside measured tick timings. Export failure or an unknown populated ECS component pool causes a nonzero process exit. Ordinary execution does not compute a checkpoint.

The file begins with its version and an explicit coverage declaration. Each subsequent line contains a section name and a 128-bit noncryptographic regression fingerprint. It is not a save-game format or a cryptographic content identifier. Compare only matching schemas from compatible builds.

Covered state:

- Tick count, fixed timestep and simulation time.
- Live ECS entity handles, stable identities, allocator handle generations and recycling order.
- Component presence, pool iteration order, and every non-static field of every structure declared in `components.h`, including inactive plant records, nested memories, arrays and vectors.
- Perception and decision snapshots belonging to live entities, including cadence metadata and stale-but-live cached decisions.
- All serialized genomes and their insertion order.
- Lineage allocator, founder mapping, and complete lineage histories, in sorted key order.
- Terrain, 2D/3D soil, biome and water fields, plant species traits, ecological-memory traces, and patch-ecology state that can affect a later tick. Pending soil-water columns and queued patch impacts are included.

Fields are appended individually. Object padding, addresses, reserved vector capacity and hash-table bucket order are never read. Integers use explicit low-byte-first encoding; floating point retains exact IEEE bits, including signed zero and NaN payloads. Length prefixes distinguish sequence boundaries. Structured bindings make component field additions/removals fail compilation until their schema is updated. Unknown populated pools fail at runtime rather than disappearing from comparison.

Environmental owner methods bind all stored members before choosing the scientific fields. Valid biome lookup caches are included because regeneration consumes them without recomputation. Overwritten diffusion/food-field scratch, lazy mean-query caches, telemetry sampling intervals, and patch reporting counters are excluded. Clearing interval reports must leave the scientific checkpoint unchanged.

Pool order is included because it can affect tie-breaking and floating-point reductions. AI entries for destroyed handles are excluded: access checks the complete handle and resets an entry on reuse. Frame-local feeding buffers and rebuildable spatial/frame tables are not checkpointed.

Run the entity determinism matrix with:

```sh
python3 tools/perf/check_entity_parity.py --binary build/linux-release/bin/sim_app
python3 tools/perf/check_entity_parity.py --binary build/linux-release/bin/sim_app --evolution-enabled
```

Both commands use 1,000 creatures, 150 ticks, patch memory on, and serial/1/2/4/8 workers with disabled and sampled telemetry. Disabled runs must produce no telemetry database. The tool preserves manifests, checkpoints and results, identifies differing sections, and removes sampled SQLite files after extraction. These are correctness checks, not performance measurements or A/B optimization comparisons.

## Remaining full-state coverage

Entity checkpoint v3 does not yet satisfy the full simulation-state equality gate. The remaining integration is at the state owners:

- Population/adaptive-control state, energy economy, species registries, stable-ID allocation state and relevant world configuration.
- System-private state that affects future ticks, especially recurrent NEAT runtime values and any persistent RNG or cadence state.
- Completed-tick command invariants and explicit accounting for registry context state.

Owner-local append functions expose covered environment state without mutable accessors or raw-byte hashing. Derived indexes, performance counters, telemetry queues and renderer data remain outside the scientific digest. Full-state equality remains unproven until the remaining owners are covered and the complete worker/profile matrix passes.
