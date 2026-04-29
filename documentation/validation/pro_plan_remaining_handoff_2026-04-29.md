# Pro Plan Refactor Handoff - 2026-04-29

You are continuing work in `/home/karolito/evolution`, a deterministic, performance-first evolution sandbox with a Godot product frontend and C++ simulation core.

Read these first:

- `AGENTS.md`
- `documentation/pro_plan.md`
- `documentation/architecture/product_runtime.md`
- `documentation/data-contracts/render_snapshots.md`
- `documentation/data-contracts/sim_commands.md`

The user asked whether the pro-model plan was implemented end to end. The honest answer is: the core product-runtime refactor is implemented and live-validated, but the entire `documentation/pro_plan.md` is not complete line-by-line. Your job is to finish the remaining plan items without regressing performance, determinism, or the cleaned architecture.

## Current Validated State

Implemented and validated:

- Product runtime is decoupled from Godot frame rendering.
- Godot product path no longer calls `tick_steps` from `_process`.
- Old synchronous `build_snapshot` / `WorldSnapshotResource` path was removed from live Godot/GDExtension call sites.
- `ProductRuntime`, `SimulationRunner`, `CommandQueue`, and `SnapshotRingBuffer` exist in `sim_api`.
- Snapshot ring buffer publishes immutable render snapshots and skips publication instead of blocking when all slots are held.
- C++/Godot packed buffer path exists for snapshot consumption and MultiMesh updates.
- Release builds now keep strict floating point by default; `-ffast-math` is gated behind `EVOLUTION_PRODUCT_FAST_MATH`.
- OpenGL client compatibility path and old renderer direction should not be restored. Godot is the product frontend.

Validation already run:

```bash
cmake --build --preset linux-release -j 8
cmake --build --preset linux-release --target sim_tests evolution_sim_gdextension -j 8
ctest --test-dir build/linux-release -R "SimApi|ProductRuntime|SnapshotRingBuffer|Runtime|Snapshot|CommandQueue|Telemetry" --output-on-failure
EVOL_VIEWER_GDEXTENSION_FLAVOR=release EVOL_VIEWER_PERF_SECONDS=10 EVOL_VIEWER_PERF_LOG_INTERVAL=1 tools/measure_godot_wsl_perf.sh
```

Latest successful live log:

```text
output/viewer_perf/godot_wsl_perf_20260429_152025_28986.log
```

Observed live performance in that run:

- snapshot consume p95 mostly `0.336-0.447 ms`
- sim frame p95 around `4.796-4.837 ms`
- viewer FPS mostly around `97-114 FPS` after startup

Important cleanup confirmation:

```bash
rg -n "WorldSnapshotResource|world_snapshot_resource|build_snapshot|latest_render_snapshot|tick_steps|advance_product\\(" \
  game/native/evolution_sim game/scripts CMakeLists.txt sim/include/evolution/sim_api sim/src/sim_api tests/sim/test_sim_api.cpp
```

This should return no live product-path hits. Keep it that way unless you are intentionally adding a headless/test-only API.

## Current Caveat

The repo is very dirty with many pre-existing edits, deletions, moved telemetry files, and untracked product/runtime files. Do not revert unrelated changes. Treat uncommitted work as user/previous-agent work unless you can prove it is your own broken edit.

Before editing, run:

```bash
git status --short
```

When cleaning, delete only code that is clearly obsolete, unreachable, or plan-conflicting. Do not delete telemetry evidence under `output/` or validation artifacts unless explicitly asked.

## Remaining Plan Gaps

These are the main unfinished items from `documentation/pro_plan.md`.

### 1. Full telemetry async writer

Status: not fully implemented.

Telemetry was improved/batched earlier, but `TelemetrySystem` still performs SQLite persistence synchronously inside the sim-side telemetry path. The plan wants telemetry writes asynchronously so sim ticks do not pay SQLite write latency.

Relevant files:

- `sim/src/telemetry/telemetry_system.cpp`
- `sim/include/evolution/sim/telemetry_system.h`
- `tests/sim/test_telemetry.cpp`

Be careful: prepared SQLite statements and the SQLite connection cannot be used concurrently without a clean ownership model. Do not just add a background commit thread while sim methods continue to use the same statements unsafely.

Preferred direction:

- Introduce a single writer owner for SQLite connection and prepared statements.
- Sim thread emits compact telemetry records into bounded queues or per-tick batches.
- Writer thread drains records and writes/commits.
- `flush()` and destructor must drain deterministically before returning.
- Dropped telemetry should be explicit and counted; telemetry drops must not affect simulation state.
- Add a test proving async telemetry does not change simulation snapshot hash/final summary for same seed versus telemetry disabled or synchronous mode.

Acceptance:

```bash
ctest --test-dir build/linux-release -R "Telemetry|SimApi|Runtime" --output-on-failure
```

Also run a live sim/profile with telemetry enabled and inspect `system_timings` for telemetry sim-thread p99.

### 2. Feeding claim buffer fully wired

Status: `sim/include/evolution/sim/hot/feeding_claims.h` exists, but herbivore feeding still mutates plant energy during candidate iteration.

Relevant files:

- `sim/include/evolution/sim/hot/feeding_claims.h`
- `sim/src/environment/feeding_system.cpp`
- `tests/sim/test_scenario_bootstrap_feeding.cpp`
- `tests/sim/test_integration_system_ordering.cpp`

Preferred direction:

- Gather deterministic feeding claims from hungry actors.
- Sort claims by target stable id, then source stable id.
- Resolve claims in a deterministic serial commit phase.
- Preserve existing ecological outputs: telemetry, ecological memory, patch memory, ledgers, plant depletion, fitness stats, health/toxin/thorn effects.
- Avoid allocations in the tick hot path by reusing buffers owned by the system/world where appropriate.

Do not simplify the ecology away. The current feeding path has substantial behavior attached to each feed event. Preserve it unless you have telemetry proof and tests.

Acceptance:

```bash
ctest --test-dir build/linux-release -R "Feeding|Scenario|Integration|Runtime" --output-on-failure
```

Then run a live scenario and verify feeding rates and population health are not broken.

### 3. Soil/water dirty active regions and tile cadence

Status: soil/water are optimized enough for current live p95, but the plan's dirty active-region model is not complete.

Relevant files:

- `sim/src/environment/soil_system.cpp`
- `sim/src/environment/soil_volume.cpp`
- `sim/src/environment/water_ecology_system.cpp`
- `sim/include/evolution/sim/environment/soil_volume.h`
- `tests/sim/test_runtime_contracts.cpp`
- `tests/sim/test_water_ecology.cpp`

Preferred direction:

- Track dirty/active tiles from plant growth, feeding/depletion, water changes, and ecology interactions.
- Update inactive regions on cadence rather than every tick.
- Preserve deterministic results for strict modes.
- Add tests comparing serial/full update to cadence/dirty update where exact equality is expected, or bounded equivalence where cadence intentionally changes update timing.

Acceptance:

```bash
ctest --test-dir build/linux-release -R "Soil|Water|Runtime|Determinism" --output-on-failure
```

Run a release live profile and confirm soil/water p95 remains within the pro-plan target.

### 4. True incremental render snapshot diffs

Status: diff contract exists, but dirty ranges are currently coarse full ranges every snapshot. Spawn/remove lists exist, but partial dirty ranges are not real yet.

Relevant files:

- `sim/include/evolution/sim_api/render_snapshot.h`
- `sim/include/evolution/sim_api/snapshot_ring_buffer.h`
- `sim/src/sim_api/snapshot_ring_buffer.cpp`
- `sim/src/sim_api/simulation_runner.cpp`
- `game/native/evolution_sim/src/evolution_sim_node.cpp`
- `game/scripts/CreatureRenderer.gd`
- `game/scripts/PlantRenderer.gd`
- `game/scripts/WorldRenderer.gd`
- `tests/sim/test_sim_api.cpp`

Preferred direction:

- Track stable-id to previous snapshot index.
- Mark changed creature/plant ranges based on movement, visual state, spawn/remove, and LOD/archetype changes.
- Apply dirty ranges in Godot instead of replacing all buffers when possible.
- Keep full refresh fallback for first snapshot, terrain/water version changes, or large churn.

Acceptance:

```bash
ctest --test-dir build/linux-release -R "SnapshotRingBuffer|ProductRuntime|SimApi" --output-on-failure
EVOL_VIEWER_GDEXTENSION_FLAVOR=release EVOL_VIEWER_PERF_SECONDS=10 EVOL_VIEWER_PERF_LOG_INTERVAL=1 tools/measure_godot_wsl_perf.sh
```

Snapshot consume p95 should remain below `1.5 ms`.

### 5. Determinism/replay gates

Status: some deterministic tests exist, but not the full command-log/snapshot-hash replay gate described in the plan.

Relevant files:

- `sim/include/evolution/sim_api/command_queue.h`
- `sim/src/sim_api/command_queue.cpp`
- `sim/src/sim_api/simulation_runner.cpp`
- `tests/sim/test_sim_api.cpp`
- `tests/sim/test_reproduction_determinism.cpp`
- `tests/sim/test_integration_system_ordering.cpp`

Preferred direction:

- Add snapshot hash helpers excluding wall-time fields.
- Run same seed, same scenario, same runtime policy, same command log twice.
- Assert equal final population, stable IDs where expected, and snapshot hashes every N ticks.
- Include telemetry enabled/disabled mode if telemetry writer is changed.

Acceptance:

```bash
ctest --test-dir build/linux-release -R "Determinism|SimApi|ProductRuntime|Command" --output-on-failure
```

## Highest-Leverage Next Move

Start with the telemetry async writer only if you can implement the ownership boundary cleanly. Otherwise start with deterministic replay/hash tests first, because they protect the next risky changes.

Recommended first implementation order:

1. Add snapshot hash / command replay tests.
2. Implement telemetry writer ownership split behind the existing telemetry API.
3. Prove telemetry enabled does not alter snapshot hashes.
4. Wire feeding claims with focused tests.
5. Add soil/water dirty active regions.
6. Make snapshot dirty ranges truly incremental and apply them in Godot.

## Required Final Verification

Before claiming completion, run:

```bash
cmake --build --preset linux-release -j 8
ctest --test-dir build/linux-release --output-on-failure
EVOL_VIEWER_GDEXTENSION_FLAVOR=release EVOL_VIEWER_PERF_SECONDS=10 EVOL_VIEWER_PERF_LOG_INTERVAL=1 tools/measure_godot_wsl_perf.sh
```

If full `ctest` is too slow or flaky, run the targeted subset and state exactly what was skipped:

```bash
ctest --test-dir build/linux-release -R "SimApi|ProductRuntime|SnapshotRingBuffer|Runtime|Snapshot|CommandQueue|Telemetry|Feeding|Soil|Water|Determinism" --output-on-failure
```

Do not call the whole pro plan complete unless all remaining gaps above are implemented and validated.

## Prompt For The Next Agent

Continue in `/home/karolito/evolution`. The user wants the remaining `documentation/pro_plan.md` refactor completed, with dead code removed and no architecture mess left behind.

Treat the current state as follows:

- The core async product runtime and Godot snapshot path are already live and validated.
- Do not restore `WorldSnapshotResource`, `build_snapshot`, product-frame `tick_steps`, or the old OpenGL client.
- Do not revert unrelated dirty work.
- Finish the remaining plan gaps: async telemetry writer, deterministic feeding claim resolution, soil/water dirty active regions, true incremental snapshot dirty ranges, and replay/hash determinism gates.
- Keep performance first and determinism first.
- Validate with both unit tests and live Godot WSL Release smoke.

Start by running:

```bash
git status --short
rg -n "WorldSnapshotResource|world_snapshot_resource|build_snapshot|latest_render_snapshot|tick_steps|advance_product\\(" game/native/evolution_sim game/scripts CMakeLists.txt sim/include/evolution/sim_api sim/src/sim_api tests/sim/test_sim_api.cpp || true
cmake --build --preset linux-release --target sim_tests evolution_sim_gdextension -j 8
ctest --test-dir build/linux-release -R "SimApi|ProductRuntime|SnapshotRingBuffer|Runtime|Snapshot|CommandQueue|Telemetry" --output-on-failure
```

Then implement the missing pieces in the order above. Report exact files changed, exact tests run, live perf log path, and any plan items still not truly complete.
