# Deterministic state verification

The performance track requires equality across serial/1/2/4/8 workers and disabled/sampled telemetry. Ecological tick totals and the energy ledger remain useful regression signals, but they cannot detect every entity-state difference.

## Entity checkpoint v6

`EVOL_ENTITY_CHECKPOINT_PATH=/path/to/checkpoint` asks `sim_app` to emit a checkpoint after its requested ticks finish. This is opt-in, read-only, independent of telemetry, and outside measured tick timings. Export failure or an unknown populated ECS component pool causes a nonzero process exit. Ordinary execution does not compute a checkpoint.

The file begins with its version and an explicit coverage declaration. Each subsequent line contains a section name and a 128-bit noncryptographic regression fingerprint. It is not a save-game format or a cryptographic content identifier. Compare only matching schemas from compatible builds.

Covered state:

- Tick count, fixed timestep and simulation time.
- Live ECS entity handles, stable identities, allocator handle generations and recycling order.
- Component presence, pool iteration order, and every non-static field of every structure declared in `components.h`, including inactive plant records, nested memories, arrays and vectors.
- Perception and decision snapshots belonging to live entities, including cadence metadata and stale-but-live cached decisions.
- All serialized genomes and their insertion order.
- Lineage allocator, founder mapping, and complete lineage histories, in sorted key order.
- Population monitor/configuration/event counters, adaptive-control configuration and integrals, evolution tuning, ecological selection settings, stable-ID allocator presence and next ID, forage radius and water-map revision.
- Scheduler stage/order, timing policy, last-run tick and run status for non-observer systems.
- Brain inference configuration and all keyed NEAT runtime graphs and recurrent values; plant-seeding configuration/RNG/pressure cadence; soil configuration/accumulated dt; population-system configuration/seed/private tick.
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

## Completed-tick coverage boundary

The installed simulation owners now explicitly cover their persistent scientific state and behavior configuration. The parity tool rejects uncovered installed systems and requires the energy-history section. ECS pools not registered in the checkpoint schema also fail closed. This establishes a concrete regression contract for the tested workloads; it is not a proof about arbitrary scenarios or future state owners.

The production `registry.ctx()` call sites in `sim/src` and `sim/include` only create/read `SimulationWorld::StableIdAllocatorState`, which is covered. EnTT's context API exposes no iteration, so this is source accounting, not runtime rejection of unknown context entries. New context owners must extend this inventory.

Frame commands are local to each tick. After the final apply, `SimulationApp::tick` requires an empty buffer before advancing the clock; a nonempty buffer throws in release builds too. The local ordering counter dies with the buffer. Command functions and captured pointers are never hashed. The regression test creates commands that keep scheduling a later apply and verifies the tick is rejected.

Derived frame tables, feeding work buffers and spatial indexes are rebuilt from authoritative state before their scheduled consumers; they are excluded. FeedingStatistics and EnvironmentStats have reporting consumers only. Performance counters, telemetry queues and renderer data are also excluded. Genome, lineage, ECS, environment, world-control and system-owner state remain explicitly encoded.

The checkpoint definitions depend on the current ecology worktree. The digestion and energy owner headers are retained with their diagnostic declarations; their pre-existing implementation work is not bundled into this checkpoint commit. Clean integration of the entire ecology lane remains unverified.

Scheduler diagnostics call each installed owner after ticks finish. The default reports `Uncovered`; only an explicitly implemented owner returns `Covered`. Telemetry returns `Observer` and is omitted from both scientific schedule and owner digests, allowing a comparison with the telemetry system absent. No name-based observer exclusion is used. These virtual calls do not run in the simulation tick path.

Plant RNG state uses the standard complete `std::mt19937` stream representation with the classic locale; comparisons remain same-build checks. Brain runtime map entries are sorted by entity/genome/module key, including retained entries for destroyed entities. NEAT scratch values and brain working buffers are overwritten before use; recurrent values and graph topology are retained.

The v6 checkpoint adds soil-water cache contents, cache geometry/revision and cadence, plus hydration, plant growth, patch resources, derived-frame refresh, motor, fitness, metabolism, adaptive-control and evolution-pressure configuration. Water-map addresses are represented by presence only: every world replacement advances its separately checkpointed revision, which is also retained in the cache key.

Vision now retains its interval, bucket salt and maximum snapshot age. Its parallel dispatch threshold and grain size are execution settings and are excluded. Feeding retains its mode, predation damage/conversion scales, pursuit timeout scale and attack cooldown scale. Debug flags and reporting clocks are observer state and are excluded. Both diagnostic definitions live outside their kernel translation units. Their covered sections replace the previous uncovered markers.

Plant cleanup and patch-impact resolution have no private state; their persistent effects live in the already covered ECS/patch-grid owners. Lifecycle retains only its separately checkpointed genome-store reference. Metabolism death scratch is cleared before each scan and consumed in that pass. Stats reporting is an explicit observer: its cadence/counters and the EnvironmentStats report cache have no scientific consumers. These classifications apply at completed tick boundaries.

### Diagnostic compilation isolation

GCC 13 changed the implicit fused multiply-add operand order in the unchanged motor squared-speed expression when an inline diagnostic method instantiated hashing templates in the same translation unit. In the default 1,000-creature, 150-tick frozen run, 76 speed fractions and nine last movement-cost values differed by at most two ULPs. The other 76 previously covered sections matched.

The motor diagnostic definition now lives in `sim/src/system_state_digest.cpp`, keeping those template instantiations out of the motor kernel translation unit. The motor tick expressions are unchanged. A golden bit-pattern regression test exercises a velocity pair sensitive to contraction order; full checkpoint comparisons remain necessary to catch differences outside that pair. Do not relax exact field hashing to hide small floating-point differences.

### Reproduction and species continuation

Reproduction retains all nine mutation/compatibility configuration values, global seed, asexual/freeze/density gates, successful-feed thresholds/window and brain-attribution requirement. The genome-store reference points to the separately checkpointed owner. The unused candidate member and preference input/output scratch are excluded; preference evaluation resets both buffers before use.

Species retains its configuration, threshold, cadence, per-tick processing budget, published assignments and complete incremental clustering continuation. Both maps are encoded in sorted genome-ID order; the genome list and representatives retain sequence order. Logging verbosity is excluded. Keeping this state also verifies species-label continuity even though current consumers are telemetry and presentation. Tests exercise partially completed passes before labels are published.

### Physics continuation

Physics delegates completed-tick diagnostics to its backend. The backend default returns false, so an uninstrumented implementation remains explicitly uncovered. SimplePhysicsBackend retains all configuration values, the live gravity vector and both previous-contact records and their lookup keys in stored order. Contact records retain entity handles, begin/stay/end flags and all geometric/impulse values.

The body records, spatial hash, candidate pairs and manifolds are rebuilt by sync/step before reuse. Terrain is rebound from the separately covered world. Current contact events have already been consumed into ECS contact sense; statistics and the job-system pointer are excluded. The separate physics diagnostic translation unit avoids adding hashing template instantiations to solver kernels. Tests exercise persistent begin/stay/end history and confirm rebuilding scratch alone does not alter the digest.

### Energy history and digestion

EnergyEconomyState retains every accounting-frame field and all private history: mode, previous energy/nitrogen closing totals and presence flags, cumulative assimilation/reproductive investment, and resource-recovery reference/cadence/history. Structured bindings enforce field-count updates. Energy-accounting systems retain their begin/finalize pass. Digestion has no private state; persistent effects live in ECS and environment owners. All three installed entries explicitly return Covered.

The ten-run TSan regression now also requires complete-owner checkpoints with no uncovered installed systems. It compares exact checkpoint text across independent processes alongside the existing ecological/conservation digests. Optional checkpoint export is enabled only for correctness probes, outside tick timing; ordinary performance runs keep it disabled.
